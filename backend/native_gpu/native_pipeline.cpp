// SPDX-License-Identifier: GPL-3.0-or-later
#include "native_pipeline.hpp"
#include "native_vertex_source.hpp"
#include "../driver/src/shaders.h" // Frozen MainPS only; no old VS execution.
#include <d3dcompiler.h>
#include <windows.h>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>
#include <string>

namespace vr_dx11::native {
Matrix4 Matrix4::identity() { Matrix4 r{};r.m[0]=r.m[5]=r.m[10]=r.m[15]=1;return r; }
Matrix4 multiply(const Matrix4&a,const Matrix4&b) {
    Matrix4 r{};
    for(unsigned i=0;i<4;++i)for(unsigned j=0;j<4;++j)
        for(unsigned k=0;k<4;++k)r.m[i*4+j]+=a.m[i*4+k]*b.m[k*4+j];
    return r;
}
HRESULT projectionPositiveZ(float l,float r,float d,float u,float n,float f,Matrix4&out) {
    const float values[]{l,r,d,u,n,f};for(float v:values)if(!std::isfinite(v)||v<=0)return E_INVALIDARG;
    if(f<=n)return E_INVALIDARG;
    Matrix4 p{};p.m[0]=2/(l+r);p.m[2]=(l-r)/(l+r);p.m[5]=2/(u+d);p.m[6]=(d-u)/(d+u);
    p.m[10]=f/(f-n);p.m[11]=-n*f/(f-n);p.m[14]=1;
    for(float v:p.m)if(!std::isfinite(v))return E_INVALIDARG;
    out=p;return S_OK;
}
namespace {
bool sameDevice(ID3D11DeviceChild*child,ID3D11Device*device) {
    if(!child)return true;ComPtr<ID3D11Device> d;child->GetDevice(d.put());return d.get()==device;
}
bool finiteMatrix(const Matrix4&m){for(float f:m.m)if(!std::isfinite(f))return false;return true;}
double magnitudeBound(float f){
    // Native callers may use DAZ/FTZ. Bit-check subnormals before conversion;
    // round their magnitude up to min-normal rather than accidentally to zero.
    const auto bits=std::bit_cast<std::uint32_t>(f)&0x7fffffffu;
    if(bits&&bits<0x00800000u)return static_cast<double>((std::numeric_limits<float>::min)());
    return std::abs(static_cast<double>(f));
}
bool safeTransform(const NativeVertex&v,const Transforms&t){
    double bound[]{magnitudeBound(v.position[0]),magnitudeBound(v.position[1]),magnitudeBound(v.position[2]),1};
    constexpr double margin=16*std::numeric_limits<float>::epsilon();
    constexpr double maximum=static_cast<double>((std::numeric_limits<float>::max)())/(1+margin);
    constexpr double underflow=16*static_cast<double>(std::numeric_limits<float>::denorm_min());
    const Matrix4*stages[]{&t.worldFromLocal,&t.eyeFromWorld,&t.clipFromEye};
    for(const Matrix4*m:stages){
        double next[4]{};
        for(unsigned row=0;row<4;++row){
            double sum=0;for(unsigned k=0;k<4;++k)sum+=magnitudeBound(m->m[row*4+k])*bound[k];
            // Absolute-dot bounds cover every multiply and partial sum, even
            // cancellation/FMA reassociation. A deliberately generous float
            // rounding pad also covers double's far smaller evaluation error.
            if(!(sum<=maximum))return false;
            next[row]=sum*(1+margin)+underflow;
        }
        std::memcpy(bound,next,sizeof(bound));
    }
    // Additional post-projection z += bias*w must remain finite, as do the
    // independent source near/far subtraction distances.
    if(bound[2]+magnitudeBound(t.sourceClipStage[2])*bound[3]>maximum)return false;
    return true;
}
bool finiteConstants(const SceneConstants&c) {
    for(float f:c.target)if(!std::isfinite(f))return false;
    for(float f:c.factor)if(!std::isfinite(f))return false;
    for(float f:c.fogColor)if(!std::isfinite(f))return false;
    for(float f:c.fogParams)if(!std::isfinite(f))return false;
    for(float f:c.alphaRef)if(!std::isfinite(f))return false;
    return true;
}
struct Compiler {
    HMODULE module=nullptr;
    decltype(&D3DCompile) compile=nullptr;
    ~Compiler(){if(module)FreeLibrary(module);}
    HRESULT load(){
        module=LoadLibraryExW(L"d3dcompiler_47.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!module)return HRESULT_FROM_WIN32(GetLastError());
        FARPROC p=GetProcAddress(module,"D3DCompile");static_assert(sizeof(p)==sizeof(compile));
        std::memcpy(&compile,&p,sizeof(p));return compile?S_OK:E_NOINTERFACE;
    }
    HRESULT shader(const char*code,const char*entry,const char*profile,ID3DBlob**blob){
        ComPtr<ID3DBlob> errors;
        return compile(code,std::strlen(code),"native_gpu",nullptr,nullptr,entry,profile,
                       D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_WARNINGS_ARE_ERRORS|D3DCOMPILE_OPTIMIZATION_LEVEL3,
                       0,blob,errors.put());
    }
};
HRESULT buffer(ID3D11Device*d,UINT bytes,UINT bind,ID3D11Buffer**out){
    D3D11_BUFFER_DESC desc{};desc.ByteWidth=bytes;desc.Usage=D3D11_USAGE_DYNAMIC;
    desc.BindFlags=bind;desc.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;return d->CreateBuffer(&desc,nullptr,out);
}
HRESULT upload(ID3D11DeviceContext*c,ID3D11Buffer*b,const void*p,std::size_t bytes){
    D3D11_MAPPED_SUBRESOURCE mapped{};HRESULT hr=c->Map(b,0,D3D11_MAP_WRITE_DISCARD,0,&mapped);
    if(FAILED(hr))return hr;std::memcpy(mapped.pData,p,bytes);c->Unmap(b,0);return S_OK;
}
std::uint32_t indexAt(const DrawInput&in,std::size_t n){
    if(in.indexFormat==IndexFormat::None)return static_cast<std::uint32_t>(n);
    if(in.indexFormat==IndexFormat::U16){std::uint16_t v;std::memcpy(&v,static_cast<const unsigned char*>(in.indices)+n*2,2);return v;}
    std::uint32_t v;std::memcpy(&v,static_cast<const unsigned char*>(in.indices)+n*4,4);return v;
}
}
struct NativePipeline::Impl {
    ComPtr<ID3D11Device> device;ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11VertexShader> vs;ComPtr<ID3D11PixelShader> ps;ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11Buffer> vertices,indices,constants,transforms,legacyDepth;
    ComPtr<ID3D11RasterizerState> raster;ComPtr<ID3D11DepthStencilState> depth;
    ComPtr<ID3D11BlendState> blend;ComPtr<ID3D11SamplerState> sampler;
    HRESULT validateMaterial(const Material&m,std::uint64_t frame)const{
        if(!finiteConstants(m.constants)||!sameDevice(m.rasterizer,device.get())||!sameDevice(m.depth,device.get())||
           !sameDevice(m.blend,device.get()))return E_INVALIDARG;
        for(float v:m.blendFactor)if(!std::isfinite(v))return E_INVALIDARG;
        std::array<ComPtr<ID3D11RenderTargetView>,8> rt;ID3D11RenderTargetView*raw[8]{};
        ComPtr<ID3D11DepthStencilView> dsv;context->OMGetRenderTargets(8,raw,dsv.put());
        bool any=false;for(unsigned i=0;i<8;++i){*rt[i].put()=raw[i];any|=raw[i]!=nullptr;}
        if(!any)return E_UNEXPECTED;
        for(unsigned stage=0;stage<2;++stage){
            const auto&t=m.textures[stage];if(!sameDevice(m.samplers[stage],device.get()))return E_INVALIDARG;
            if(!t.view)continue;
            if(t.packetFrame!=frame||!t.revision||!sameDevice(t.view,device.get()))return E_INVALIDARG;
            D3D11_SHADER_RESOURCE_VIEW_DESC sd{};t.view->GetDesc(&sd);
            if(sd.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D)return E_INVALIDARG;
            ComPtr<ID3D11Resource> resource;t.view->GetResource(resource.put());
            for(const auto&v:rt)if(v){ComPtr<ID3D11Resource> output;v->GetResource(output.put());if(output.get()==resource.get())return E_INVALIDARG;}
            if(dsv){ComPtr<ID3D11Resource> output;dsv->GetResource(output.put());if(output.get()==resource.get())return E_INVALIDARG;}
        }
        return S_OK;
    }
};
NativePipeline::NativePipeline()=default;
NativePipeline::~NativePipeline()=default;
bool NativePipeline::initialized()const{return impl_!=nullptr;}
void NativePipeline::shutdown(){impl_.reset();}
HRESULT NativePipeline::initialize(ID3D11Device*d,ID3D11DeviceContext*c){
    if(!d||!c||c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE||!sameDevice(c,d)||d->GetFeatureLevel()<D3D_FEATURE_LEVEL_10_0)return E_INVALIDARG;
    std::unique_ptr<Impl> p(new(std::nothrow)Impl);if(!p)return E_OUTOFMEMORY;
    p->device.retain(d);p->context.retain(c);
    Compiler compiler;HRESULT hr=compiler.load();if(FAILED(hr))return hr;
    ComPtr<ID3DBlob> vs,ps;
    if(FAILED(hr=compiler.shader(NATIVE_VERTEX_SOURCE,"NativeVS","vs_4_0",vs.put())))return hr;
    std::string pixelCode;
    try{
        // Reuse every frozen legacy stage operation. Fog has its original DC/E0
        // depth reference, independently checked against CPU-projected TL.
        // The hardware fixture proves E0/pixelW for this shader linkage.
        pixelCode="#define MainPS LegacyMainPS\n";
        pixelCode+=dx11z::shaders::SCENE;
        pixelCode+="\n#undef MainPS\ncbuffer LegacyNativeDepth : register(b2) { float4 legacyDepth; };\nfloat4 NativePS(PixelIn input) : SV_Target { input.m_Depth=legacyDepth.x+legacyDepth.y/input.m_Position.w+legacyDepth.z+legacyDepth.w; return LegacyMainPS(input); }\n";
    }catch(const std::bad_alloc&){return E_OUTOFMEMORY;}
    if(FAILED(hr=compiler.shader(pixelCode.c_str(),"NativePS","ps_4_0",ps.put())))return hr;
    if(FAILED(hr=d->CreateVertexShader(vs->GetBufferPointer(),vs->GetBufferSize(),nullptr,p->vs.put())))return hr;
    if(FAILED(hr=d->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,p->ps.put())))return hr;
    const D3D11_INPUT_ELEMENT_DESC input[]{
        {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,12,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"COLOR",1,DXGI_FORMAT_R8G8B8A8_UNORM,0,16,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,20,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"TEXCOORD",1,DXGI_FORMAT_R32G32_FLOAT,0,28,D3D11_INPUT_PER_VERTEX_DATA,0}};
    if(FAILED(hr=d->CreateInputLayout(input,5,vs->GetBufferPointer(),vs->GetBufferSize(),p->layout.put())))return hr;
    if(FAILED(hr=buffer(d,static_cast<UINT>(MaxVertices*sizeof(NativeVertex)),D3D11_BIND_VERTEX_BUFFER,p->vertices.put())))return hr;
    if(FAILED(hr=buffer(d,static_cast<UINT>(MaxIndices*4),D3D11_BIND_INDEX_BUFFER,p->indices.put())))return hr;
    if(FAILED(hr=buffer(d,sizeof(SceneConstants),D3D11_BIND_CONSTANT_BUFFER,p->constants.put())))return hr;
    static_assert(sizeof(Transforms)==240);
    if(FAILED(hr=buffer(d,sizeof(Transforms),D3D11_BIND_CONSTANT_BUFFER,p->transforms.put())))return hr;
    if(FAILED(hr=buffer(d,16,D3D11_BIND_CONSTANT_BUFFER,p->legacyDepth.put())))return hr;
    D3D11_RASTERIZER_DESC raster{};raster.FillMode=D3D11_FILL_SOLID;raster.CullMode=D3D11_CULL_NONE;
    raster.DepthClipEnable=TRUE;raster.ScissorEnable=TRUE;raster.MultisampleEnable=TRUE;
    if(FAILED(hr=d->CreateRasterizerState(&raster,p->raster.put())))return hr;
    D3D11_DEPTH_STENCIL_DESC depth{};depth.DepthEnable=TRUE;depth.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;depth.DepthFunc=D3D11_COMPARISON_LESS_EQUAL;
    if(FAILED(hr=d->CreateDepthStencilState(&depth,p->depth.put())))return hr;
    D3D11_BLEND_DESC blend{};blend.RenderTarget[0].RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
    if(FAILED(hr=d->CreateBlendState(&blend,p->blend.put())))return hr;
    D3D11_SAMPLER_DESC sampler{};sampler.Filter=D3D11_FILTER_ANISOTROPIC;
    sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler.MaxAnisotropy=16;sampler.ComparisonFunc=D3D11_COMPARISON_NEVER;sampler.MinLOD=0;sampler.MaxLOD=D3D11_FLOAT32_MAX;
    if(FAILED(hr=d->CreateSamplerState(&sampler,p->sampler.put())))return hr;
    impl_=std::move(p);return S_OK;
}
HRESULT NativePipeline::draw(const DrawInput&in,const Transforms&t,const Material&m){
    if(!impl_)return E_UNEXPECTED;auto&p=*impl_;
    if(!in.frame||!in.vertices||!in.vertexCount||in.vertexCount>MaxVertices||
       (in.primitiveSize!=1&&in.primitiveSize!=2&&in.primitiveSize!=3)||
       !finiteMatrix(t.worldFromLocal)||!finiteMatrix(t.eyeFromWorld)||!finiteMatrix(t.clipFromEye)||
       !std::isfinite(t.sourceClipStage[0])||!std::isfinite(t.sourceClipStage[1])||!std::isfinite(t.sourceClipStage[2])||
       !(t.sourceClipStage[0]>0)||!(t.sourceClipStage[1]>t.sourceClipStage[0])||
       t.sourceClipStage[1]>1e20f||std::abs(t.sourceClipStage[2])>.25f||(t.sourceClipStage[3]!=0&&t.sourceClipStage[3]!=1))return E_INVALIDARG;
    std::size_t count=in.vertexCount, indexBytes=0;
    if(in.indexFormat==IndexFormat::None){if(in.indices||in.indexCount)return E_INVALIDARG;}
    else if(in.indexFormat==IndexFormat::U16||in.indexFormat==IndexFormat::U32){
        if(!in.indices||!in.indexCount||in.indexCount>MaxIndices)return E_INVALIDARG;
        count=in.indexCount;indexBytes=count*(in.indexFormat==IndexFormat::U16?2:4);
    }else return E_INVALIDARG;
    if(count%in.primitiveSize)return E_INVALIDARG;
    HRESULT hr=p.validateMaterial(m,in.frame);if(FAILED(hr))return hr;
    // Shared indexed corners need admission only once per draw (bounded 8KiB,
    // no heap allocation and no cache surviving a producer mutation).
    std::array<std::uint64_t,MaxVertices/64> admitted{};
    for(std::size_t n=0;n<count;++n){
        const auto i=indexAt(in,n);if(i>=in.vertexCount)return E_INVALIDARG;
        const auto bit=std::uint64_t{1}<<(i%64);if(admitted[i/64]&bit)continue;
        NativeVertex v;std::memcpy(&v,reinterpret_cast<const unsigned char*>(in.vertices)+i*sizeof(v),sizeof(v));
        for(float f:v.position)if(!std::isfinite(f))return E_INVALIDARG;
        if(!safeTransform(v,t))return E_INVALIDARG;
        if(m.textures[0].view)for(float f:v.uv0)if(!std::isfinite(f))return E_INVALIDARG;
        if(m.textures[1].view)for(float f:v.uv1)if(!std::isfinite(f))return E_INVALIDARG;
        admitted[i/64]|=bit;
    }
    if(FAILED(hr=upload(p.context.get(),p.vertices.get(),in.vertices,in.vertexCount*sizeof(NativeVertex))))return hr;
    if(indexBytes&&FAILED(hr=upload(p.context.get(),p.indices.get(),in.indices,indexBytes)))return hr;
    for(float v:t.legacyDepth)if(!std::isfinite(v))return E_INVALIDARG;
    for(float v:t.vertexTreatment)if(!std::isfinite(v))return E_INVALIDARG;
    if(t.clipFromEye.m[12]!=0||t.clipFromEye.m[13]!=0||t.clipFromEye.m[14]!=1||t.clipFromEye.m[15]!=0)return E_INVALIDARG;
    SceneConstants constants=m.constants;constants.flags[3]=(m.textures[0].view?1:0)|(m.textures[1].view?2:0);
    if(FAILED(hr=upload(p.context.get(),p.constants.get(),&constants,sizeof(constants))))return hr;
    if(FAILED(hr=upload(p.context.get(),p.transforms.get(),&t,sizeof(t))))return hr;
    if(FAILED(hr=upload(p.context.get(),p.legacyDepth.get(),t.legacyDepth,16)))return hr;
    auto*c=p.context.get();ID3D11Buffer*vb=p.vertices.get();UINT stride=sizeof(NativeVertex),offset=0;
    c->IASetInputLayout(p.layout.get());c->IASetVertexBuffers(0,1,&vb,&stride,&offset);
    c->IASetIndexBuffer(indexBytes?p.indices.get():nullptr,in.indexFormat==IndexFormat::U16?DXGI_FORMAT_R16_UINT:DXGI_FORMAT_R32_UINT,0);
    c->IASetPrimitiveTopology(in.primitiveSize==3?D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST:in.primitiveSize==2?D3D11_PRIMITIVE_TOPOLOGY_LINELIST:D3D11_PRIMITIVE_TOPOLOGY_POINTLIST);
    c->VSSetShader(p.vs.get(),nullptr,0);c->PSSetShader(p.ps.get(),nullptr,0);c->GSSetShader(nullptr,nullptr,0);
    if(p.device->GetFeatureLevel()>=D3D_FEATURE_LEVEL_11_0){c->HSSetShader(nullptr,nullptr,0);c->DSSetShader(nullptr,nullptr,0);}
    c->SOSetTargets(0,nullptr,nullptr);c->SetPredication(nullptr,FALSE);
    ID3D11Buffer*cb=p.constants.get(),*tb=p.transforms.get();c->PSSetConstantBuffers(0,1,&cb);c->VSSetConstantBuffers(1,1,&tb);
    ID3D11Buffer*legacy=p.legacyDepth.get();c->PSSetConstantBuffers(2,1,&legacy);
    ID3D11ShaderResourceView*views[]{m.textures[0].view,m.textures[1].view};c->PSSetShaderResources(0,2,views);
    ID3D11SamplerState*samplers[]{m.samplers[0]?m.samplers[0]:p.sampler.get(),m.samplers[1]?m.samplers[1]:p.sampler.get()};c->PSSetSamplers(0,2,samplers);
    c->RSSetState(m.rasterizer?m.rasterizer:p.raster.get());
    c->OMSetDepthStencilState(m.depth?m.depth:p.depth.get(),m.stencilRef);
    c->OMSetBlendState(m.blend?m.blend:p.blend.get(),m.blendFactor,m.sampleMask);
    if(indexBytes)c->DrawIndexed(static_cast<UINT>(count),0,0);else c->Draw(static_cast<UINT>(count),0);
    return p.device->GetDeviceRemovedReason();
}
} // namespace vr_dx11::native
