#pragma once
/* Opt-in diagnostic capture only: no hooks, camera/scene calls or world writes.
 * beginDraw: once on empty -> nonempty batch. recordBatch: once at its Flush.
 * A fresh Flush snapshot is mandatory; mismatches are marked, never reused as
 * a trustworthy eye transform. Two snapshots cannot rule out A->B->A changes.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#include <cwchar>
#include <cstdio>
#include "capture_policy.hpp"
#ifdef NFS5_FAST_READ
#include "fast_read.hpp"
#endif
namespace vrdiag {
inline constexpr char EXE_SHA[]="c318af393d4c2b7071a820ca3d69e956bbd94769b6e5c2e3e49f498ecbc94906";
// The game folder is the running nfs5.exe's folder (root ends in a backslash), so the copy can live anywhere.
struct GamePaths {wchar_t exe[MAX_PATH]{},root[MAX_PATH]{},ini[MAX_PATH]{};};
inline const GamePaths &gamePaths(){
    static const GamePaths paths=[]{GamePaths p;const DWORD n=GetModuleFileNameW(nullptr,p.exe,MAX_PATH);if(!n||n>=MAX_PATH){p.exe[0]=0;return p;}
        std::wcscpy(p.root,p.exe);if(wchar_t *slash=std::wcsrchr(p.root,L'\\'))slash[1]=0;
        std::swprintf(p.ini,MAX_PATH,L"%lsnfs5_enhanced.ini",p.root);return p;}();
    return paths;
}
inline const wchar_t *gameFile(wchar_t (&to)[MAX_PATH],const wchar_t *name){std::swprintf(to,MAX_PATH,L"%ls%ls",gamePaths().root,name);return to;}
struct KeepLastError {DWORD value=GetLastError();~KeepLastError(){SetLastError(value);}};
inline bool labPathAllowed(const wchar_t *path){const wchar_t *slash=path?std::wcsrchr(path,L'\\'):nullptr;return slash&&_wcsicmp(slash+1,L"nfs5.exe")==0&&_wcsicmp(path,gamePaths().exe)==0;}
inline int readCurrent(void*,std::uint32_t address,void *to,std::size_t n){
#ifdef NFS5_FAST_READ
    ++fast_read::calls;fast_read::bytes+=n;
    if(fast_read::enabled)return fast_read::copy(to,address,n);
#endif
    SIZE_T got=0;return address&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(static_cast<uintptr_t>(address)),to,n,&got)&&got==n;
}
inline bool imageAllowed(){
    if(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))!=0x400000)return false;
    IMAGE_DOS_HEADER dos{};if(!readCurrent(nullptr,0x400000,&dos,sizeof(dos))||dos.e_magic!=IMAGE_DOS_SIGNATURE||dos.e_lfanew<0x40||dos.e_lfanew>0x1000)return false;
    IMAGE_NT_HEADERS32 pe{};if(!readCurrent(nullptr,0x400000+dos.e_lfanew,&pe,sizeof(pe)))return false;
    return pe.Signature==IMAGE_NT_SIGNATURE&&pe.FileHeader.Machine==IMAGE_FILE_MACHINE_I386&&
      pe.FileHeader.TimeDateStamp==0x5d0d3dc7&&pe.OptionalHeader.Magic==IMAGE_NT_OPTIONAL_HDR32_MAGIC&&
      pe.OptionalHeader.ImageBase==0x400000&&pe.OptionalHeader.SizeOfImage==0x2c4000;
}
template<class T>inline T getFunction(HMODULE module,const char *name){FARPROC raw=GetProcAddress(module,name);T result=nullptr;static_assert(sizeof(result)==sizeof(raw));std::memcpy(&result,&raw,sizeof(result));return result;}
inline bool imageHashAllowed(const wchar_t *path){
    HMODULE bcrypt=LoadLibraryExW(L"bcrypt.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);if(!bcrypt)return false;
    auto open=getFunction<decltype(&BCryptOpenAlgorithmProvider)>(bcrypt,"BCryptOpenAlgorithmProvider");
    auto create=getFunction<decltype(&BCryptCreateHash)>(bcrypt,"BCryptCreateHash");
    auto update=getFunction<decltype(&BCryptHashData)>(bcrypt,"BCryptHashData");
    auto finish=getFunction<decltype(&BCryptFinishHash)>(bcrypt,"BCryptFinishHash");
    auto destroy=getFunction<decltype(&BCryptDestroyHash)>(bcrypt,"BCryptDestroyHash");
    auto close=getFunction<decltype(&BCryptCloseAlgorithmProvider)>(bcrypt,"BCryptCloseAlgorithmProvider");
    HANDLE file=INVALID_HANDLE_VALUE;BCRYPT_ALG_HANDLE alg=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;bool good=false;
    if(open&&create&&update&&finish&&destroy&&close){
      file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
      if(file!=INVALID_HANDLE_VALUE&&open(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)==0&&create(alg,&hash,nullptr,0,nullptr,0,0)==0){
        unsigned char bytes[8192],digest[32];DWORD got=0;good=true;
        for(;;){if(!ReadFile(file,bytes,sizeof(bytes),&got,nullptr)){good=false;break;}if(!got)break;if(update(hash,bytes,got,0)!=0){good=false;break;}}
        if(good&&finish(hash,digest,sizeof(digest),0)==0){char text[65]{};for(unsigned i=0;i<32;i++)std::snprintf(text+2*i,3,"%02x",digest[i]);good=std::strcmp(text,EXE_SHA)==0;}else good=false;
      }
    }
    if(hash)destroy(hash);if(alg)close(alg,0);if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);FreeLibrary(bcrypt);return good;
}
struct Stats {unsigned records=0,sceneFrames=0,readFailures=0,sourceChanged=0,misuse=0;LONG wrongThread=0;bool stopped=false,enabled=false;};
class Capture {
    volatile LONG thread_=0;volatile LONG wrongThread_=0;
    bool guarded_=false,allowed_=false,enabled_=false,stopped_=false,pending_=false,vertices_=true;
    DWORD iniTick_=0;HANDLE file_=INVALID_HANDLE_VALUE;Budget budget_{};Record pendingRecord_{};Stats stats_{};
    wchar_t logPath_[MAX_PATH]{};
    bool owner(){DWORD id=GetCurrentThreadId();LONG old=InterlockedCompareExchange(&thread_,static_cast<LONG>(id),0);if(old&&static_cast<DWORD>(old)!=id){InterlockedIncrement(&wrongThread_);return false;}return true;}
    void closeFile(){if(file_!=INVALID_HANDLE_VALUE){CloseHandle(file_);file_=INVALID_HANDLE_VALUE;}}
    void stop(){stopped_=true;pending_=false;closeFile();}
    bool configured(){
      if(stopped_)return false;
      if(!guarded_){guarded_=true;wchar_t path[MAX_PATH]{};DWORD n=GetModuleFileNameW(nullptr,path,MAX_PATH);allowed_=n&&n<MAX_PATH&&labPathAllowed(path)&&imageAllowed();}
      if(!allowed_)return false;
      DWORD now=GetTickCount();if(!iniTick_||now-iniTick_>=500){iniTick_=now?now:1;
        bool requested=GetPrivateProfileIntW(L"VRDiagnostics",L"Capture",0,gamePaths().ini)==1;
        if(requested&&!enabled_){if(!imageHashAllowed(gamePaths().exe)){stop();return false;}enabled_=true;vertices_=GetPrivateProfileIntW(L"VRDiagnostics",L"CaptureVertices",1,gamePaths().ini)!=0;}
        else if(!requested&&enabled_){enabled_=false;stop();return false;}}
      return enabled_;
    }
    bool openUnique(){
      if(file_!=INVALID_HANDLE_VALUE)return true;FILETIME ft{};GetSystemTimeAsFileTime(&ft);
      const unsigned long long clock=(static_cast<unsigned long long>(ft.dwHighDateTime)<<32)|ft.dwLowDateTime;
      for(unsigned suffix=0;suffix<16;suffix++){
        int n=std::swprintf(logPath_,MAX_PATH,L"%lsvr_diagnostics_%lu_%llu_%u.bin",gamePaths().root,GetCurrentProcessId(),clock,suffix);
        if(n<=0||n>=MAX_PATH)return false;
        file_=CreateFileW(logPath_,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file_!=INVALID_HANDLE_VALUE)break;if(GetLastError()!=ERROR_FILE_EXISTS&&GetLastError()!=ERROR_ALREADY_EXISTS)return false;
      }
      if(file_==INVALID_HANDLE_VALUE)return false;
      FileHeader header;header.recordSize=sizeof(Record);header.pid=GetCurrentProcessId();header.thread=static_cast<DWORD>(thread_);
      std::memcpy(header.exeSha,EXE_SHA,sizeof(EXE_SHA));std::strcpy(header.scope,"read-only batch snapshots; source_changed invalidates source identity; no scene replay");
      DWORD written=0;if(!WriteFile(file_,&header,sizeof(header),&written,nullptr)||written!=sizeof(header)){closeFile();return false;}
      budget_.bytes=sizeof(header);return true;
    }
  public:
    Capture()=default;Capture(const Capture&)=delete;Capture&operator=(const Capture&)=delete;
    ~Capture(){closeFile();}
    // Call once while no pending GPU batch exists, before source vertices enter it.
    bool beginDraw(std::uint64_t frameNumber,int selectedWindow,const float clip[4]){
      KeepLastError keep;if(!owner()||!configured())return false;
      if(pending_){stats_.misuse++;return false;}
      Record r;r.frame=frameNumber;r.window=static_cast<std::uint32_t>(selectedWindow);r.tick=GetTickCount();
      if(clip)std::memcpy(r.clip,clip,sizeof(r.clip));
      if(!sceneSnapshotRead(readCurrent,nullptr,0,SCENE_PRE_QUEUE_DRAIN,&r.before)||!r.before.coherent){stats_.readFailures++;return false;}
      if(!budget_.acceptFrame(frameNumber)){stop();return false;}
      if(!budget_.room(sizeof(Record))){stop();return false;}
      pendingRecord_=r;pending_=true;return true;
    }
    bool recordBatch(std::uint32_t primitive,const void *vertices,std::uint32_t count,std::size_t stride,const std::uint16_t *indices=nullptr,std::uint32_t indexCount=0){
      KeepLastError keep;if(!owner()||!configured())return false;if(!pending_)return false;
      Record r=pendingRecord_;pending_=false;r.primitive=primitive;r.vertexCount=count;r.indexCount=indexCount;r.vertexStride=static_cast<std::uint32_t>(stride);
      bool fresh=sceneSnapshotRead(readCurrent,nullptr,0,SCENE_POST_QUEUE_DRAIN,&r.after)!=0;
      if(!fresh){r.readFailures++;stats_.readFailures++;}
      r.sourceChanged=!fresh||!sameSource(r.before,r.after);if(r.sourceChanged)stats_.sourceChanged++;
      if(vertices_&&vertices&&stride>=16&&stride<=64){
        std::size_t n=count<4?count:4;
        for(std::size_t i=0;i<n;i++){
          uintptr_t start=reinterpret_cast<uintptr_t>(vertices);
          if(start>UINT32_MAX-i*stride||!readCurrent(nullptr,static_cast<std::uint32_t>(start+i*stride),r.vertices[i],stride)){r.readFailures++;stats_.readFailures++;break;}r.sampleCount++;}
      }
      if(vertices_&&indices){std::uint32_t n=indexCount<12?indexCount:12;
        uintptr_t start=reinterpret_cast<uintptr_t>(indices);
        if(start<=UINT32_MAX&&readCurrent(nullptr,static_cast<std::uint32_t>(start),r.indices,n*sizeof(std::uint16_t)))r.indexSamples=n;
        else {r.readFailures++;stats_.readFailures++;}}
      if(!budget_.room(sizeof(r))||!openUnique()){stop();return false;}
      r.sequence=budget_.records;DWORD written=0;if(!WriteFile(file_,&r,sizeof(r),&written,nullptr)||written!=sizeof(r)){stop();return false;}
      budget_.committed(sizeof(r));stats_.records=budget_.records;stats_.sceneFrames=budget_.frameCount;
      if(budget_.records>=MAX_RECORDS)stop();return true;
    }
    void cancelBatch(){KeepLastError keep;if(owner())pending_=false;}
    Stats stats(){Stats out=stats_;out.wrongThread=wrongThread_;out.stopped=stopped_;out.enabled=enabled_;return out;}
    const wchar_t *logPath()const{return logPath_;}
};
}
