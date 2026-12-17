from pathlib import Path
import re
H=Path(__file__).resolve().parent
old=(H/'vendor/candidate_v2/capture/capture_source/observer.cpp').read_text()
install=old[old.index('static bool install(){'):old.index('static bool openOutput(){')]
start=install.index(' buffer=')
end=install.index(' for(unsigned i=0;i<HookCount;i++)')
install=install[:start]+''' thunks=static_cast<unsigned char*>(VirtualAlloc(nullptr,HookCount*256,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
 gateEvents=static_cast<nfs5_gate::Event*>(VirtualAlloc(nullptr,sizeof(nfs5_gate::Event)*8192,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
 if(!thunks||!gateEvents)return false;
'''+install[end:]
install=install.replace('for(unsigned i=0;i<3;i++){aliases[i]={hooks[i+1].vtable,hooks[i+1].method,static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(thunks+(i+1)*256))};depthAliases[i]={aliases[i].vtable,aliases[i].originalMethod,aliases[i].activeMethod};commandAliases[i]={aliases[i].vtable,aliases[i].originalMethod,aliases[i].activeMethod};}', 'for(unsigned i=0;i<3;i++)commandAliases[i]={hooks[i+1].vtable,hooks[i+1].method,static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(thunks+(i+1)*256))};')
start=install.index(' FILETIME ft;')
end=install.index(' if(!codeTransaction(false))')
install=install[:start]+''' FILETIME ft;GetSystemTimeAsFileTime(&ft);captureId=(std::uint64_t(ft.dwHighDateTime)<<32)|ft.dwLowDateTime;
 if(!lifecycle.configure(captureId,ownerThread)||!unionRecorder.configure(GetCurrentProcessId(),ownerThread,captureId))return false;
 if(!configureBackend())return false;
'''+install[end:]
# Zero and producer emitter declarations are supplied directly, with no old collectors.
(H/'install.inc').write_text(install)

