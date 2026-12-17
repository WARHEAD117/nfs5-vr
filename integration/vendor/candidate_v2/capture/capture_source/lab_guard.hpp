// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <cstring>
#include "vr_diagnostics.hpp"

namespace indexed_lab {
inline constexpr std::uintptr_t FlipSlot=0x6bd948, NodeSlot=0x5b3900, NodeMethod=0x449390;
inline bool exists(const wchar_t*path){return GetFileAttributesW(path)!=INVALID_FILE_ATTRIBUTES;}
inline bool read(void*,std::uint32_t address,void*out,std::size_t bytes){
    return vrdiag::readCurrent(nullptr,address,out,bytes)!=0;
}
inline std::uint32_t word(std::uintptr_t address){std::uint32_t v=0;read(nullptr,static_cast<std::uint32_t>(address),&v,4);return v;}
inline bool swapSlot(std::uintptr_t address,void*from,void*to){
    DWORD old=0,ignored=0;
    if(!VirtualProtect(reinterpret_cast<void*>(address),4,PAGE_READWRITE,&old))return false;
    void*actual=InterlockedCompareExchangePointer(reinterpret_cast<void*volatile*>(address),to,from);
    if(!VirtualProtect(reinterpret_cast<void*>(address),4,old,&ignored)){
        if(actual==from)InterlockedCompareExchangePointer(reinterpret_cast<void*volatile*>(address),from,to);
        VirtualProtect(reinterpret_cast<void*>(address),4,old,&ignored);return false;
    }
    return actual==from;
}
inline bool rendererMatches(const wchar_t*path){
    BCRYPT_ALG_HANDLE alg=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;
    HANDLE input=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(input==INVALID_HANDLE_VALUE)return false;bool ok=false;
    if(!BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)&&
       !BCryptCreateHash(alg,&hash,nullptr,0,nullptr,0,0)){
        unsigned char bytes[8192],digest[32];DWORD got=0;ok=true;
        for(;;){if(!ReadFile(input,bytes,sizeof(bytes),&got,nullptr)){ok=false;break;}if(!got)break;
            if(BCryptHashData(hash,bytes,got,0)){ok=false;break;}}
        if(ok&&!BCryptFinishHash(hash,digest,32,0)){
            char hex[65]{};for(unsigned i=0;i<32;i++)std::snprintf(hex+2*i,3,"%02x",digest[i]);
            ok=std::strcmp(hex,"f88a245c72199860f86a35a23bae6d09eda2cbda356acb4a0d6d76fdb719d959")==0;
        }else ok=false;
    }
    if(hash)BCryptDestroyHash(hash);if(alg)BCryptCloseAlgorithmProvider(alg,0);CloseHandle(input);return ok;
}
inline bool imageMatches(){
    wchar_t path[MAX_PATH]{},enable[MAX_PATH],geometry[MAX_PATH];DWORD n=GetModuleFileNameW(nullptr,path,MAX_PATH);
    return n&&n<MAX_PATH&&vrdiag::labPathAllowed(path)&&vrdiag::imageAllowed()&&
        vrdiag::imageHashAllowed(path)&&exists(vrdiag::gameFile(enable,L"preview.enabled"))&&!exists(vrdiag::gameFile(geometry,L"native_geometry.enabled"));
}
}

#define MATERIAL_DRIVER_SHA "f88a245c72199860f86a35a23bae6d09eda2cbda356acb4a0d6d76fdb719d959"
inline bool materialRendererMatches(const wchar_t*p){return indexed_lab::rendererMatches(p);}
