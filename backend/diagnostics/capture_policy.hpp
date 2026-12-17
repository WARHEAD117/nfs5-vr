#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
#include "../scene_audit/scene_snapshot.h"
namespace vrdiag {
inline constexpr std::uint32_t MAX_RECORDS=4096;
inline constexpr std::uint64_t MAX_BYTES=8u*1024u*1024u;
inline constexpr wchar_t LAB_ROOT[]=L"E:\\NFS5-DX11-VR-Lab\\NFS5-DX11-Desktop\\";
struct Budget {
    std::uint64_t frames[3]{};unsigned frameCount=0,records=0;std::uint64_t bytes=0;
    bool acceptFrame(std::uint64_t frame){
        for(unsigned i=0;i<frameCount;i++)if(frames[i]==frame)return true;
        if(frameCount>=3)return false;frames[frameCount++]=frame;return true;
    }
    bool room(std::size_t n)const{return records<MAX_RECORDS&&n<=MAX_BYTES&&bytes<=MAX_BYTES-n;}
    void committed(std::size_t n){records++;bytes+=n;}
};
inline bool sameSource(const SceneSnapshot&a,const SceneSnapshot&b){
    return a.complete&&a.coherent&&b.complete&&b.coherent&&a.frame_before==b.frame_before&&
      a.owner==b.owner&&a.view==b.view&&a.eagl==b.eagl&&a.matrix==b.matrix&&
      a.owner_view==b.owner_view&&a.active_eagl==b.active_eagl&&a.transform_stamp==b.transform_stamp&&
      a.view_mode==b.view_mode&&a.mirror_flag==b.mirror_flag&&
      !std::memcmp(a.matrix_bits,b.matrix_bits,sizeof(a.matrix_bits))&&
      !std::memcmp(a.projection_bits,b.projection_bits,sizeof(a.projection_bits))&&
      !std::memcmp(a.viewport_bits,b.viewport_bits,sizeof(a.viewport_bits))&&
      !std::memcmp(a.view_transform_bits,b.view_transform_bits,sizeof(a.view_transform_bits));
}
struct FileHeader {
    std::uint32_t magic=0x44465256,version=1,size=sizeof(FileHeader),recordSize=0;
    std::uint32_t pid=0,thread=0,snapshotSize=sizeof(SceneSnapshot),sampleStride=64;
    char exeSha[65]{};char scope[95]{};
};
struct Record {
    std::uint32_t magic=0x42465256,version=1,size=sizeof(Record),sequence=0;
    std::uint64_t frame=0;
    std::uint32_t tick=0,window=0,primitive=0,vertexCount=0,indexCount=0,vertexStride=0;
    std::uint32_t sourceChanged=0,sampleCount=0,indexSamples=0,readFailures=0;
    float clip[4]{};SceneSnapshot before{},after{};
    unsigned char vertices[4][64]{};std::uint16_t indices[12]{};
};
static_assert(sizeof(Record)*MAX_RECORDS+sizeof(FileHeader)<=MAX_BYTES,"bounded capture file");
}
