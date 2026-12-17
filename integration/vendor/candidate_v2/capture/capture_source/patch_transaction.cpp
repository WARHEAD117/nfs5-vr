// SPDX-License-Identifier: GPL-3.0-or-later
#include "patch_transaction.hpp"
#include <cstring>
static_assert(sizeof(void*)==4,"Live patch transaction is x86-only");
namespace visibility_patch {
namespace {
struct Pin {DWORD id=0;HANDLE handle=nullptr;bool suspended=false;};
using NtNext=LONG(NTAPI*)(HANDLE,HANDLE,ACCESS_MASK,ULONG,ULONG,PHANDLE);
using NtInfo=LONG(NTAPI*)(HANDLE,ULONG,PVOID,ULONG,PULONG);
using NtClose=LONG(NTAPI*)(HANDLE);
struct Native {NtNext next=nullptr;NtInfo info=nullptr;NtClose close=nullptr;};
struct ThreadBasic {LONG status;void*teb;HANDLE process,thread;ULONG affinity;LONG priority,basePriority;};
static_assert(sizeof(ThreadBasic)==28&&offsetof(ThreadBasic,thread)==12);
bool resolve(Native&nt){
 HMODULE module=GetModuleHandleW(L"ntdll.dll");if(!module)return false;
 auto a=GetProcAddress(module,"NtGetNextThread"),b=GetProcAddress(module,"NtQueryInformationThread"),c=GetProcAddress(module,"NtClose");
 static_assert(sizeof(a)==sizeof(nt.next)&&sizeof(b)==sizeof(nt.info)&&sizeof(c)==sizeof(nt.close));std::memcpy(&nt.next,&a,sizeof(a));std::memcpy(&nt.info,&b,sizeof(b));std::memcpy(&nt.close,&c,sizeof(c));return nt.next&&nt.info&&nt.close;
}
bool inventory(const Native&nt,DWORD owner,DWORD*ids,unsigned&count){
 // Only resolved ntdll syscalls and stack storage are used while suspended.
 count=0;HANDLE previous=nullptr;
 for(;;){HANDLE next=nullptr;const LONG status=nt.next(reinterpret_cast<HANDLE>(-1),previous,THREAD_QUERY_INFORMATION,0,0,&next);
  if(previous)nt.close(previous);previous=nullptr;
  if(static_cast<ULONG>(status)==0x8000001au)return true;
  if(status!=0||!next)return false;
  ThreadBasic basic{};ULONG bytes=0;if(nt.info(next,0,&basic,sizeof(basic),&bytes)!=0||bytes!=sizeof(basic)){nt.close(next);return false;}
  const DWORD id=static_cast<DWORD>(reinterpret_cast<std::uintptr_t>(basic.thread));
  if(id!=owner){if(count==MaxThreads){nt.close(next);return false;}ids[count++]=id;}
  previous=next;
 }
}
bool contains(const Range&r,std::uintptr_t ip){return r.bytes&&ip>=r.begin&&ip-r.begin<r.bytes;}
bool release(Pin*p,unsigned count,const Api&api,Result&r){
 bool good=true;r.unresumedCount=0;for(unsigned i=count;i;i--){auto&x=p[i-1];if(x.suspended){bool resumed=false;for(unsigned retry=0;retry<3;retry++)if(api.resume(x.handle)!=DWORD(-1)){resumed=true;break;}good&=resumed;x.suspended=!resumed;if(!resumed)r.unresumedIDs[r.unresumedCount++]=x.id;}
  if(x.handle&&!x.suspended){CloseHandle(x.handle);x.handle=nullptr;}}
 return good;
}
}
Result apply(Patch*p,unsigned n,const Range*ranges,unsigned rangeCount,const Api&api){
 Result result;Pin pins[MaxThreads]{};DWORD ids[MaxThreads]{},again[MaxThreads]{};unsigned threads=0,againCount=0;Native nt;
 if(!p||!n||n>MaxPatches||rangeCount>32||(rangeCount&&!ranges)||!api.protect||!api.flush||!api.resume)return result;
 SYSTEM_INFO system{};GetSystemInfo(&system);if(system.dwPageSize<5)return result;
 for(unsigned i=0;i<n;i++){
  if(!p[i].address||p[i].address>UINT32_MAX-5||p[i].address%system.dwPageSize>system.dwPageSize-5)return result;
  for(unsigned j=0;j<i;j++)if(p[i].address<p[j].address+5&&p[j].address<p[i].address+5)return result;
  p[i].changed=p[i].protectedPage=false;
 }
 const DWORD owner=GetCurrentThreadId();if(!resolve(nt)||!inventory(nt,owner,ids,threads)){result.status=Status::ThreadEnumeration;return result;}
 const auto cleanup=[&](){result.threadsResumed=release(pins,threads,api,result);if(!result.threadsResumed)result.status=Status::ResumeFailed;return result;};
 for(unsigned i=0;i<threads;i++){pins[i].id=ids[i];pins[i].handle=OpenThread(THREAD_SUSPEND_RESUME|THREAD_GET_CONTEXT|THREAD_QUERY_INFORMATION,FALSE,ids[i]);if(!pins[i].handle){result.status=Status::ThreadOpen;return cleanup();}}
 for(unsigned i=0;i<threads;i++){
  if(SuspendThread(pins[i].handle)==DWORD(-1)){result.status=Status::ThreadSuspend;return cleanup();}
  pins[i].suspended=true;result.suspended++;
  CONTEXT context{};context.ContextFlags=CONTEXT_CONTROL;
  if(!GetThreadContext(pins[i].handle,&context)){result.status=Status::ThreadContext;return cleanup();}
  bool busy=false;for(unsigned j=0;j<n;j++)busy|=contains({p[j].address,5},context.Eip);
  for(unsigned j=0;j<rangeCount;j++)busy|=contains(ranges[j],context.Eip);
  if(busy){result.status=Status::BusyInstruction;return cleanup();}
 }
 if(!inventory(nt,owner,again,againCount)){result.status=Status::ThreadEnumeration;return cleanup();}
 bool same=againCount==threads;
 for(unsigned i=0;i<againCount;i++){bool found=false;for(unsigned j=0;j<threads;j++)found|=again[i]==ids[j];same&=found;}
 if(!same){result.status=Status::ThreadSetChanged;return cleanup();}
 result.status=Status::Ok;
 for(unsigned i=0;i<n;i++){
  SIZE_T got=0;unsigned char current[5]{};
  if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(p[i].address),current,5,&got)||got!=5||std::memcmp(current,p[i].from,5)){result.status=Status::BytesMismatch;break;}
 }
 if(result.status==Status::Ok)for(unsigned i=0;i<n;i++){
  if(!api.protect(reinterpret_cast<void*>(p[i].address),5,PAGE_EXECUTE_READWRITE,&p[i].oldProtect)){result.status=Status::ProtectFailed;break;}
  p[i].protectedPage=true;std::memcpy(reinterpret_cast<void*>(p[i].address),p[i].to,5);p[i].changed=true;result.patched++;
 }
 if(result.status==Status::Ok)for(unsigned i=0;i<n;i++)if(!api.flush(GetCurrentProcess(),reinterpret_cast<void*>(p[i].address),5)){result.status=Status::FlushFailed;break;}
 // If restoring a page fails, roll the entire transaction back while it is
 // still writable, then restore original protections with bounded retries.
 if(result.status==Status::Ok)for(unsigned i=n;i;i--){auto&x=p[i-1];if(x.protectedPage){DWORD ignored=0;if(!api.protect(reinterpret_cast<void*>(x.address),5,x.oldProtect,&ignored)){result.status=Status::ProtectFailed;break;}x.protectedPage=false;}}
 if(result.status!=Status::Ok){
  bool rolled=true;
  for(unsigned i=n;i;i--){auto&x=p[i-1];if(!x.changed)continue;DWORD old=0;
   if(!x.protectedPage){if(!api.protect(reinterpret_cast<void*>(x.address),5,PAGE_EXECUTE_READWRITE,&old)){rolled=false;continue;}x.protectedPage=true;}
   std::memcpy(reinterpret_cast<void*>(x.address),x.from,5);rolled&=api.flush(GetCurrentProcess(),reinterpret_cast<void*>(x.address),5)!=0;x.changed=false;
  }
  for(unsigned i=n;i;i--){auto&x=p[i-1];if(x.protectedPage){bool restored=false;DWORD ignored=0;for(unsigned retry=0;retry<3;retry++)if(api.protect(reinterpret_cast<void*>(x.address),5,x.oldProtect,&ignored)){restored=true;break;}rolled&=restored;x.protectedPage=!restored;}}
  result.rolledBack=rolled;if(!rolled)result.status=Status::RollbackFailed;
 }
 bool unknown=false;unsigned originalCount=0;result.desiredRemain=0;
 for(unsigned i=0;i<n;i++){unsigned char bytes[5]{};SIZE_T got=0;
  if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(p[i].address),bytes,5,&got)||got!=5){unknown=true;continue;}
  if(!std::memcmp(bytes,p[i].from,5))originalCount++;else if(!std::memcmp(bytes,p[i].to,5))result.desiredRemain++;else unknown=true;
 }
 result.byteState=unknown?ByteState::Unknown:originalCount==n?ByteState::Original:result.desiredRemain==n?ByteState::Desired:ByteState::MixedKnown;
 // Original code bytes remain executable even if OS protection restoration
 // fails persistently. Never install/arm after any failed transaction.
 result.threadsResumed=release(pins,threads,api,result);if(!result.threadsResumed)result.status=Status::ResumeFailed;
 return result;
}
} // namespace visibility_patch
