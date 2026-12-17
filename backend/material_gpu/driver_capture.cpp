// SPDX-License-Identifier: GPL-3.0-or-later
#include "driver_capture.hpp"
#include <windows.h>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <sstream>
#include <iomanip>
namespace {
thread_local nfmcollector::SourceTag sourceTag;
volatile LONG requested=0,statusBits=0;
alignas(8) volatile LONG64 generation=0;
struct KeepError {DWORD value=GetLastError();~KeepError(){SetLastError(value);}};
bool request(){return InterlockedCompareExchange(&requested,0,0)!=0;}
void status(unsigned bits){InterlockedExchange(&statusBits,static_cast<LONG>(bits));}
bool write(const std::filesystem::path&p,const void*data,std::size_t bytes){std::ofstream f(p,std::ios::binary);f.write(static_cast<const char*>(data),bytes);return static_cast<bool>(f);}
HRESULT reference(ID3D11DeviceContext*c,ID3D11Texture2D*source,const std::filesystem::path&file,UINT&w,UINT&h,UINT&format){
    if(!source)return E_INVALIDARG;vr_dx11::ComPtr<ID3D11Device>d;c->GetDevice(d.put());D3D11_TEXTURE2D_DESC desc{};source->GetDesc(&desc);
    if(!desc.Width||!desc.Height||desc.Width>8192||desc.Height>8192||desc.ArraySize!=1||desc.MipLevels!=1||
       (desc.Format!=DXGI_FORMAT_B8G8R8A8_UNORM&&desc.Format!=DXGI_FORMAT_R8G8B8A8_UNORM))return E_INVALIDARG;
    w=desc.Width;h=desc.Height;format=desc.Format;const UINT samples=desc.SampleDesc.Count;desc.SampleDesc={1,0};desc.BindFlags=0;desc.MiscFlags=0;desc.Usage=D3D11_USAGE_DEFAULT;desc.CPUAccessFlags=0;
    vr_dx11::ComPtr<ID3D11Texture2D> resolved,staging;HRESULT hr=d->CreateTexture2D(&desc,nullptr,resolved.put());if(FAILED(hr))return hr;
    if(samples>1)c->ResolveSubresource(resolved.get(),0,source,0,desc.Format);else c->CopyResource(resolved.get(),source);
    desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;if(FAILED(hr=d->CreateTexture2D(&desc,nullptr,staging.put())))return hr;
    c->CopyResource(staging.get(),resolved.get());D3D11_MAPPED_SUBRESOURCE map{};if(FAILED(hr=c->Map(staging.get(),0,D3D11_MAP_READ,0,&map)))return hr;
    std::ofstream f(file,std::ios::binary);for(UINT row=0;row<h;++row)f.write(static_cast<const char*>(map.pData)+row*map.RowPitch,w*4);c->Unmap(staging.get(),0);return f?S_OK:E_FAIL;
}
#pragma pack(push,1)
struct BatchHeader {char magic[8];std::uint32_t version,headerBytes,stateBytes,vertexStride,vertexCount,indexStride,indexCount,primitiveSize,reserved;
    std::uint64_t frame,flushSerial;std::uint32_t reserved2;};
#pragma pack(pop)
static_assert(sizeof(BatchHeader)==64);
}
extern "C" void __stdcall NFM_SetSource(std::uint64_t program,std::uint32_t attribute){KeepError keep;sourceTag={program,program?attribute:0};}
extern "C" void __stdcall NFI_SetEvidence(std::uint64_t evidence){KeepError keep;sourceTag.evidence=sourceTag.program?evidence:0;}
extern "C" void __stdcall NFM_Capture(std::uint32_t enabled){KeepError keep;InterlockedExchange(&requested,enabled?1:0);}
extern "C" std::uint32_t __stdcall NFM_Status(){KeepError keep;return static_cast<std::uint32_t>(InterlockedCompareExchange(&statusBits,0,0))|(request()?1u:0u);}
namespace nfmcollector {
SourceTag currentSource(){return sourceTag;}
std::uint64_t nextTextureIdentity(){return static_cast<std::uint64_t>(InterlockedIncrement64(&generation));}
void Collector::failure(){failed_=true;status(8u|(active_?2u:0u));}
bool Collector::retainTexture(ID3D11Texture2D*t,nfs5material::TextureKey key){
    if(!active_||failed_||!t||!key.identity||!key.revision)return false;KeepError keep;
    const auto source=currentSource();if(!source.program||!source.evidence)return false;
    try{
        if(observedTextures_.size()>=16384){failure();return false;}
        observedTextures_.reserve(observedTextures_.size()+1);
        std::size_t slot=vr_dx11::packet::NoTexture;
        if(FAILED(packet_.retainTexture({t,key.revision},slot))){failure();return false;}
        for(const auto&o:observedTextures_)
          if(o.source.program==source.program&&o.source.attribute==source.attribute&&o.source.evidence==source.evidence&&o.slot==slot)
            return o.key.identity==key.identity&&o.key.revision==key.revision;
        observedTextures_.push_back({source,slot,key});qualified_=true;return true;
    }catch(...){failure();return false;}
}
void Collector::index(std::uint32_t ordinal,float bias,bool white,bool fog,const std::array<std::uint8_t,256>&table,bool raw){
    if(!active_||failed_)return;KeepError keep;
    try{Span s{};const auto tag=currentSource();s.program=tag.program;s.attribute=tag.attribute;s.drawEvidence=tag.evidence;s.firstIndex=ordinal;s.indexCount=1;s.rawBypass=raw;
        s.projectedDepthBias=raw?0:bias;s.whiteDiffuse=!raw&&white;s.fogTableActive=!raw&&fog;if(s.fogTableActive)s.invertedFogTable=table;
        qualified_|=tag.program!=0;
        if(!pending_.empty()){auto&last=pending_.back();if(last.firstIndex+last.indexCount==ordinal&&last.program==s.program&&last.attribute==s.attribute&&last.drawEvidence==s.drawEvidence&&last.rawBypass==s.rawBypass&&
           std::memcmp(&last.projectedDepthBias,&s.projectedDepthBias,4)==0&&last.whiteDiffuse==s.whiteDiffuse&&last.fogTableActive==s.fogTableActive&&last.invertedFogTable==s.invertedFogTable){++last.indexCount;return;}}
        if(pending_.size()>=262144){failure();return;}pending_.push_back(s);
    }catch(...){failure();}
}
void Collector::record(ID3D11DeviceContext*c,const nfs5material::SceneConstants&constants,
        const void*vertices,std::size_t vc,const std::uint16_t*indices,std::size_t ic,unsigned primitive,
        const std::array<nfs5material::TextureKey,2>&keys){
    if(!active_||failed_){pending_.clear();return;}KeepError keep;
    try{std::size_t count=0;for(const auto&s:pending_){if(s.firstIndex!=count||!s.indexCount){failure();pending_.clear();return;}count+=s.indexCount;}
        if(count!=ic||spans_.size()>=4096){failure();pending_.clear();return;}
        nfs5material::PipelineState state;nfs5material::Bindings bindings;
        HRESULT hr=nfs5material::capturePipelineWithConstants(c,constants,frame_,++flushSerial_,keys,state,bindings);if(FAILED(hr)){failure();pending_.clear();return;}
        vr_dx11::packet::BatchInput b;b.frame=frame_;b.primitiveSize=primitive;b.vertices=vertices;b.vertexCount=vc;b.vertexStride=40;b.indices=indices;b.indexCount=ic;b.state=&state;b.stateSize=sizeof(state);
        for(unsigned stage=0;stage<2;++stage)b.textures[stage]={bindings.textures[stage].get(),keys[stage].revision};
        hr=packet_.append(b);if(FAILED(hr)){failure();pending_.clear();return;}spans_.push_back(std::move(pending_));pending_.clear();
    }catch(...){failure();pending_.clear();}
}
void Collector::clear(const D3D11_RECT&rect,bool full,bool depthOnly,const float color[4],float depth){
    if(!active_||failed_)return;KeepError keep;try{std::ostringstream s;s<<std::setprecision(12)<<"{\"afterBatchCount\":"<<spans_.size()<<",\"full\":"<<(full?"true":"false")<<",\"depthOnly\":"<<(depthOnly?"true":"false")<<",\"rect\":["<<rect.left<<','<<rect.top<<','<<rect.right<<','<<rect.bottom<<"],\"color\":["<<color[0]<<','<<color[1]<<','<<color[2]<<','<<color[3]<<"],\"depth\":"<<depth<<",\"stencil\":0}";
        if(clears_.size()>=4096){failure();return;}clears_.push_back(s.str());}catch(...){failure();}
}
HRESULT Collector::finish(ID3D11DeviceContext*c,ID3D11Texture2D*target){
    if(failed_)return E_FAIL;if(!qualified_){packet_.reset();spans_.clear();clears_.clear();observedTextures_.clear();return S_FALSE;}
    HRESULT hr=packet_.seal();if(FAILED(hr)||packet_.batchCount()!=spans_.size())return E_FAIL;
    const auto directory=session_/ ("frame_"+std::to_string(frame_));if(!std::filesystem::create_directory(directory))return E_FAIL;
    std::ostringstream json;json<<"{\n\"version\":1,\"frame\":"<<frame_<<",\"complete\":true,\"pipelineStateBytes\":"<<sizeof(nfs5material::PipelineState)<<",\"tlIsReferenceOnly\":true,\"sourceJoin\":\"append-time program/node per index span; never flush TLS\",\"batches\":[";
    std::vector<std::uint64_t> identities(packet_.textureCount());
    for(const auto&o:observedTextures_){
        if(o.slot>=identities.size()||(identities[o.slot]&&identities[o.slot]!=o.key.identity))return E_FAIL;
        identities[o.slot]=o.key.identity;
    }
    for(std::size_t n=0;n<packet_.batchCount();++n){const auto*b=packet_.batch(n);nfs5material::PipelineState state;std::memcpy(&state,b->state.data(),sizeof(state));
        BatchHeader h{{'N','F','M','B','A','T','0','1'},1,64,sizeof(state),40,static_cast<UINT>(b->vertexCount),2,static_cast<UINT>(b->indices.size()),b->primitiveSize,0,frame_,state.flushSerial,0};
        const auto filename="batch_"+std::to_string(n)+".nfmb";std::ofstream f(directory/filename,std::ios::binary);f.write(reinterpret_cast<const char*>(&h),64);f.write(reinterpret_cast<const char*>(&state),sizeof(state));f.write(reinterpret_cast<const char*>(b->vertices.data()),b->vertices.size());f.write(reinterpret_cast<const char*>(b->indices.data()),b->indices.size()*2);if(!f)return E_FAIL;
        if(n)json<<',';json<<"{\"file\":\""<<filename<<"\",\"flushSerial\":"<<state.flushSerial<<",\"textureSlots\":[";
        for(unsigned stage=0;stage<2;++stage){if(stage)json<<',';if(b->textures[stage]==vr_dx11::packet::NoTexture)json<<"null";else{json<<b->textures[stage];auto&identity=identities[b->textures[stage]];if(identity&&identity!=state.textures[stage].identity)return E_FAIL;identity=state.textures[stage].identity;}}
        json<<"],\"spans\":[";bool first=true;for(const auto&s:spans_[n]){if(!first)json<<',';first=false;
            json<<"{\"programSerial\":"<<s.program<<",\"attributeNodeSerial\":"<<s.attribute<<",\"drawEvidence\":"<<s.drawEvidence<<",\"firstIndex\":"<<s.firstIndex<<",\"indexCount\":"<<s.indexCount<<",\"rawBypass\":"<<s.rawBypass<<",\"projectedDepthBias\":"<<std::setprecision(12)<<s.projectedDepthBias<<",\"whiteDiffuse\":"<<s.whiteDiffuse<<",\"fogTableActive\":"<<s.fogTableActive;
            if(s.fogTableActive){json<<",\"invertedFogTableHex\":\"";for(auto v:s.invertedFogTable)json<<std::hex<<std::setw(2)<<std::setfill('0')<<static_cast<unsigned>(v);json<<std::dec<<"\"";}json<<'}';}json<<"]}";
    }
    json<<"],\"clears\":[";for(std::size_t n=0;n<clears_.size();++n){if(n)json<<',';json<<clears_[n];}json<<"],\"textures\":[";
    for(std::size_t n=0;n<packet_.textureCount();++n){nfs5material::TextureAsset asset;if(FAILED(hr=nfs5material::readbackTexture(c,packet_,n,identities[n],asset)))return hr;
        const auto file="texture_"+std::to_string(asset.key.identity)+"_r"+std::to_string(asset.key.revision)+".nfmt";if(FAILED(hr=nfs5material::writeTexture(directory/file,asset)))return hr;
        if(n)json<<',';json<<"{\"slot\":"<<n<<",\"identity\":"<<asset.key.identity<<",\"revision\":"<<asset.key.revision<<",\"file\":\""<<file<<"\",\"format\":"<<asset.format<<",\"mips\":"<<asset.mips.size()<<'}';
    }
    json<<"],\"observedTextures\":[";
    for(std::size_t n=0;n<observedTextures_.size();++n){const auto&o=observedTextures_[n];if(n)json<<',';
        json<<"{\"programSerial\":"<<o.source.program<<",\"attributeNodeSerial\":"<<o.source.attribute<<",\"drawEvidence\":"<<o.source.evidence
            <<",\"slot\":"<<o.slot<<",\"identity\":"<<o.key.identity<<",\"revision\":"<<o.key.revision<<'}';}
    UINT w=0,h=0,format=0;if(FAILED(hr=reference(c,target,directory/"desktop_reference.raw",w,h,format)))return hr;
    json<<"],\"desktopReference\":{\"file\":\"desktop_reference.raw\",\"width\":"<<w<<",\"height\":"<<h<<",\"dxgiFormat\":"<<format<<",\"pitch\":"<<w*4<<",\"prePresentBrightness\":true},\"gameplayModified\":false}\n";
    const auto text=json.str();if(!write(directory/"frame_manifest.json",text.data(),text.size()))return E_FAIL;
    packet_.reset();spans_.clear();clears_.clear();observedTextures_.clear();return S_OK;
}
void Collector::boundary(ID3D11Device*d,ID3D11DeviceContext*c,ID3D11Texture2D*target,std::uint64_t flip){
    KeepError keep;try{
        if(active_){const HRESULT hr=finish(c,target);if(hr==S_OK)++capturedFrames_;else if(FAILED(hr))failure();++boundaries_;}
        const bool should=request()&&!finished_&&!failed_&&capturedFrames_<3&&boundaries_<120;
        if(!should){if(active_){active_=false;packet_.shutdown();pending_.clear();spans_.clear();finished_=true;status(failed_?8:4);}return;}
        if(!active_){FILETIME time{};GetSystemTimeAsFileTime(&time);ULARGE_INTEGER stamp{};stamp.LowPart=time.dwLowDateTime;stamp.HighPart=time.dwHighDateTime;
            const auto root=std::filesystem::path(L"D:/NFS5-Eye-Submission-20261021/candidate_v2/capture/capture_actual");std::filesystem::create_directories(root);
            session_=root/("session_"+std::to_string(GetCurrentProcessId())+"_"+std::to_string(stamp.QuadPart));if(!std::filesystem::create_directory(session_)){failure();return;}
            if(FAILED(packet_.initialize(d,c))){failure();return;}active_=true;status(2);
        }
        frame_=flip+1;qualified_=false;pending_.clear();spans_.clear();clears_.clear();observedTextures_.clear();if(FAILED(packet_.begin(frame_)))failure();
    }catch(...){failure();active_=false;packet_.shutdown();}
}
void Collector::abort(){KeepError keep;if(active_){active_=false;failed_=true;finished_=true;status(8);}packet_.shutdown();pending_.clear();spans_.clear();}
} // namespace nfmcollector
