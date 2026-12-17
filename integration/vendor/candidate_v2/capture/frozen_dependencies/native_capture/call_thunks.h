#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
// x86 observer wrappers. Exact direct CALL sites only; no relocated prologue.
#include <stdint.h>
#include <stddef.h>
#include <string.h>
typedef struct {
    uint32_t edi,esi,ebp,esp,ebx,edx,ecx,eax,flags,ret,args[8];
} NativeSavedFrame;
// Observer receives a saved-state pointer and may replace ONLY .ret. It must
// preserve GetLastError and never unwind through generated machine code.
// FXSAVE/FXRSTOR preserve x87/MMX/SSE state; AVX is not part of the game ABI.
static size_t nativeBuildThunk(unsigned char *out,unsigned tag,uintptr_t observer,
                               uintptr_t target,int after){
    size_t n=0;
    // A post-return wrapper has no return address on its stack. Reserve a
    // slot without changing EFLAGS; observer fills it with the original ret.
    if(after){const unsigned char reserve[]={0x8d,0x64,0x24,0xfc};memcpy(out+n,reserve,4);n+=4;}
    const unsigned char prefix[]={0x9c,0x60,0xfc,0x89,0xe0,0x81,0xec,0x10,0x02,0,0,
      0x83,0xe4,0xf0,0x0f,0xae,0x04,0x24,0xdb,0xe3,0x89,0x84,0x24,0,0x02,0,0,0x50,0x68};
    memcpy(out+n,prefix,sizeof(prefix));n+=sizeof(prefix);memcpy(out+n,&tag,4);n+=4;
    out[n++]=0xb8;uint32_t address=(uint32_t)observer;memcpy(out+n,&address,4);n+=4;
    const unsigned char middle[]={0xff,0xd0,0x83,0xc4,0x08,0x0f,0xae,0x0c,0x24,
      0x8b,0xa4,0x24,0,0x02,0,0,0x61,0x9d};
    memcpy(out+n,middle,sizeof(middle));n+=sizeof(middle);
    if(after)out[n++]=0xc3;
    else {out[n++]=0xe9;uint32_t rel=(uint32_t)target-(uint32_t)(uintptr_t)(out+n+4);memcpy(out+n,&rel,4);n+=4;}
    return n;
}
