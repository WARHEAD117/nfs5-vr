/* DesktopHUD: independent height-based race HUD, GPL-3.0-or-later.
 * HUD address/layout approach adapted from iArtorias/NFS5 Enhanced (GPL-3.0).
 * No camera, simulation, compatibility, DirectInput, or timing patches.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "hud_sites.h"

#define EXE_SHA "c318af393d4c2b7071a820ca3d69e956bbd94769b6e5c2e3e49f498ecbc94906"
#define VEROK_SHA "f24b5c82404f403645e5bc3e52d47e4dd6d19bd92613c243ac31bea285fce758"
#define ARRAY_COUNT(a) (sizeof(a)/sizeof((a)[0]))
typedef uintptr_t (__stdcall *FlipFn)(void);
typedef void (__attribute__((thiscall)) *FontScaleFn)(void*,float,float);
typedef int (__attribute__((thiscall)) *ResolutionFn)(void*);
typedef int (__cdecl *LayoutFn)(const char*,int,int,int);
typedef uintptr_t (__attribute__((thiscall)) *NavigationFn)(void*,const char*,int,int);
typedef struct {int left,top,right,bottom;} PreviewClip;
typedef void (__cdecl *PreviewBackgroundFn)(void*,float,float,uint32_t,int,int);
typedef void (__cdecl *PreviewDrawFn)(void*,float,float,float,float,PreviewClip,uint32_t,int,int);
typedef struct {uint32_t edi,esi,ebp,esp,ebx,edx,ecx,eax,flags,ret,arg;} SavedFrame;
typedef struct {uintptr_t site;unsigned size;unsigned char before[16],after[16];DWORD protection;} Patch;
typedef struct {uintptr_t site;unsigned size;unsigned char bytes[16];} Signature;

static const Signature required[]={
 {0x44e324,7,{0xa3,0x8c,0x97,0x61,0,0x75,0x0a}},
 {0x44ec58,8,{0xa3,0x8c,0x97,0x61,0,0x5b,0x75,0x0a}},
 {0x41a495,13,{0x8b,0x4e,0xfc,0x8b,0x56,0x08,0x8b,0x46,0x04,0x51,0x8b,0x4f,0x04}},
 {0x41a4ae,5,{0xa1,0xec,0xc7,0x60,0}},
 {0x41e170,12,{0x8b,0x44,0x24,0x0c,0x8b,0x4c,0x24,0x10,0x8b,0x54,0x24,0x08}},
 {0x4cbbd9,9,{0xe8,0x12,0xef,0xfe,0xff,0x89,0x44,0x24,0x48}},
 {0x4cbbf4,9,{0xe8,0x47,0x0c,0xff,0xff,0x89,0x44,0x24,0x48}},
 {0x536ce0,10,{0x8b,0x44,0x24,0x04,0x56,0x8b,0xf1,0x50,0x6a,0x02}},
 {0x53e8bf,12,{0xd9,0x45,0x10,0x8b,0x4d,0x08,0xd9,0x99,0xb4,0,0,0}},
 {0x53e8cd,12,{0xd9,0x45,0x10,0x8b,0x55,0x08,0xd9,0x9a,0xb8,0,0,0}},
 {0x4baaf0,8,{0x56,0x8b,0xf1,0x8b,0x06,0xff,0x50,0x28}},
 {0x4bc840,8,{0x56,0x8b,0xf1,0x8b,0x06,0xff,0x50,0x28}},
 {0x4d2100,12,{0xa1,0x70,0x8c,0x62,0,0x83,0xec,0x50,0x53,0x33,0xdb,0x55}},
 {0x4d23e6,3,{0xc2,0x0c,0}},
 {0x4cbb9d,9,{0xe8,0x4e,0xdf,0,0,0xdb,0x44,0x24,0x40}},
 {0x4cbd80,8,{0xe8,0xeb,0xe0,0,0,0x83,0xc4,0x30}},
 {0x4cbe77,8,{0xe8,0xf4,0xdf,0,0,0x83,0xc4,0x30}},
 {0x4cbf22,8,{0xe8,0x49,0xdf,0,0,0x83,0xc4,0x30}},
 {0x4cbfcd,8,{0xe8,0x9e,0xde,0,0,0x83,0xc4,0x30}},
 {0x4cc078,8,{0xe8,0xf3,0xdd,0,0,0x83,0xc4,0x30}},
 {0x4cc123,8,{0xe8,0x48,0xdd,0,0,0x83,0xc4,0x30}},
 {0x4cc233,8,{0xe8,0x38,0xdc,0,0,0x83,0xc4,0x30}},
 {0x4cc30d,8,{0xe8,0x5e,0xdb,0,0,0x83,0xc4,0x30}},
 {0x5b2a88,8,{0,0,0xf0,0x43,0,0,0x20,0x44}},
 {0x5b6030,8,{0,0,0x70,0x43,0,0,0x34,0x43}},
 // The race UI's calls for the mouse device (pause menu, replay bar, HUD): raceMouse.
 {0x41b376,5,{0xe8,0x25,0xbf,0x11,0x00}},
 {0x425288,5,{0xe8,0x13,0x20,0x11,0x00}},
 {0x425873,5,{0xe8,0x28,0x1a,0x11,0x00}},
 {0x425f10,5,{0xe8,0x8b,0x13,0x11,0x00}},
 {0x42607d,5,{0xe8,0x1e,0x12,0x11,0x00}},
 {0x42d4f3,5,{0xe8,0xa8,0x9d,0x10,0x00}},
 {0x42f2f0,5,{0xe8,0xab,0x7f,0x10,0x00}},
 {0x430e35,5,{0xe8,0x66,0x64,0x10,0x00}},
 // The race UI's click event (button down, up) stores its window coordinates, packed as a mouse message's: clickScale.
 {0x4351b3,12,{0x89,0x0d,0x70,0x0a,0x61,0x00,0x89,0x15,0x74,0x0a,0x61,0x00}},
 {0x435233,12,{0x89,0x0d,0x70,0x0a,0x61,0x00,0x89,0x15,0x74,0x0a,0x61,0x00}}
};
static const uintptr_t previewDrawCalls[]={0x4cbd80,0x4cbe77,0x4cbf22,0x4cbfcd,0x4cc078,0x4cc123,0x4cc233,0x4cc30d};
static const uintptr_t raceMouseCalls[]={0x41b376,0x425288,0x425873,0x425f10,0x42607d,0x42d4f3,0x42f2f0,0x430e35};
static const uintptr_t raceClickStores[]={0x4351b3,0x435233};
static Patch patches[88];
_Static_assert(ARRAY_COUNT(patches)==ARRAY_COUNT(hudSizeSites)+9+ARRAY_COUNT(previewDrawCalls)+ARRAY_COUNT(raceMouseCalls)+ARRAY_COUNT(raceClickStores),"HUD transaction capacity must cover every patch");
static unsigned patchCount,installed,disabled;
static unsigned char *code;
static FlipFn originalFlip;
static LayoutFn originalLayout;
static NavigationFn originalNavigation;
static DWORD renderThread;
static int32_t virtualWidth=640,virtualHeight=480,realWidth,realHeight;
static float hudScale=1,referenceHeight=480,factorX=1,factorY=1;
static uintptr_t scaledFont;
static float savedScaleX,savedScaleY;
static unsigned modeUpdates,textScaled,layoutCalls,previewCalls,fontRejected;
static unsigned chronicleBlocked;
static char chronicleIssue[96];
typedef struct {float originX,originY,scaleX,scaleY,padX,padY;int selectedWidth,selectedHeight,ready;} PreviewState;
static PreviewState previewState;
static PreviewBackgroundFn nativePreviewBackground=(PreviewBackgroundFn)0x4d9af0;
static PreviewDrawFn nativePreviewDraw=(PreviewDrawFn)0x4d9e70;
static unsigned previewFitDraws;
static const char *reason="waiting for D3D11 render thread";
static char releaseRoot[MAX_PATH];

static int filePath(char*out,const char*name){
 size_t a=strlen(releaseRoot),b=strlen(name);if(!a||a+b>=MAX_PATH)return 0;
 memcpy(out,releaseRoot,a);memcpy(out+a,name,b+1);return 1;
}

static int readBytes(void *out,uintptr_t source,size_t size){SIZE_T n=0;return source&&ReadProcessMemory(GetCurrentProcess(),(void*)source,out,size,&n)&&n==size;}
static uint32_t read32(uintptr_t p){uint32_t v=0;readBytes(&v,p,4);return v;}
static int pathAllowed(const char *file){const char*name=strrchr(file,'\\');return name&&!_stricmp(name+1,"nfs5.exe");}
static int peAllowed(const unsigned char*image){
 if((uintptr_t)image!=0x400000u)return 0;
 const IMAGE_DOS_HEADER*dos=(const IMAGE_DOS_HEADER*)image;
 if(dos->e_magic!=IMAGE_DOS_SIGNATURE||dos->e_lfanew<0x40||dos->e_lfanew>0x1000)return 0;
 const IMAGE_NT_HEADERS32*pe=(const IMAGE_NT_HEADERS32*)(image+dos->e_lfanew);
 return pe->Signature==IMAGE_NT_SIGNATURE&&pe->FileHeader.Machine==IMAGE_FILE_MACHINE_I386&&
  pe->FileHeader.TimeDateStamp==0x5d0d3dc7&&pe->OptionalHeader.ImageBase==0x400000&&
  pe->OptionalHeader.SizeOfImage==0x2c4000&&pe->OptionalHeader.Magic==IMAGE_NT_OPTIONAL_HDR32_MAGIC;
}
static int hashMatches(const char *path,const char *expected){
 BCRYPT_ALG_HANDLE alg=0;BCRYPT_HASH_HANDLE hash=0;unsigned char data[8192],digest[32];char hex[65];int ok=0;
 FILE*f=fopen(path,"rb");if(!f)return 0;
 if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,0,0)!=0)goto done;
 if(BCryptCreateHash(alg,&hash,0,0,0,0,0)!=0)goto done;
 size_t n;while((n=fread(data,1,sizeof(data),f))>0)if(BCryptHashData(hash,data,(ULONG)n,0)!=0)goto done;
 if(ferror(f)||BCryptFinishHash(hash,digest,32,0)!=0)goto done;
 for(unsigned i=0;i<32;i++)sprintf(hex+2*i,"%02x",digest[i]);ok=!strcmp(hex,expected);
done:if(hash)BCryptDestroyHash(hash);if(alg)BCryptCloseAlgorithmProvider(alg,0);fclose(f);return ok;
}
static void status(void){
 char path[MAX_PATH];if(!filePath(path,"DesktopHUD.status.json"))return;FILE*f=fopen(path,"w");if(!f)return;
 fprintf(f,"{\"version\":3,\"pid\":%lu,\"thread\":%lu,\"installed\":%s,\"reason\":\"%s\",\"scale\":%.6g,\"reference_height\":%.6g,\"real\":[%d,%d],\"virtual\":[%d,%d],\"factor\":[%.9g,%.9g],\"patches\":%u,\"mode_updates\":%u,\"text_scaled\":%u,\"layout_calls\":%u,\"preview_calls\":%u,\"font_rejected\":%u,\"chronicle_blocked\":%u,\"chronicle_issue\":\"%s\",\"preview_selected\":[%d,%d],\"preview_fit\":[%.9g,%.9g,%.9g,%.9g],\"preview_fit_draws\":%u}\n",
 GetCurrentProcessId(),renderThread,installed?"true":"false",reason,hudScale,referenceHeight,
 realWidth,realHeight,virtualWidth,virtualHeight,factorX,factorY,patchCount,modeUpdates,textScaled,layoutCalls,previewCalls,fontRejected,chronicleBlocked,chronicleIssue,
 previewState.selectedWidth,previewState.selectedHeight,previewState.scaleX,previewState.scaleY,previewState.padX,previewState.padY,previewFitDraws);fclose(f);
}
static int validFshHeader(FILE*f){
 unsigned char header[24],shape[16];
 if(fseek(f,0,SEEK_END))return 0;long length=ftell(f);if(length<40||fseek(f,0,SEEK_SET))return 0;
 if(fread(header,1,sizeof(header),f)!=sizeof(header)||memcmp(header,"SHPI",4))return 0;
 uint32_t declared,count,first;memcpy(&declared,header+4,4);memcpy(&count,header+8,4);memcpy(&first,header+20,4);
 if(declared<40||declared>(uint32_t)length||!count||count>4096||16u+count*8u>declared||
    first<16u+count*8u||first>declared-16u||fseek(f,(long)first,SEEK_SET))return 0;
 if(fread(shape,1,sizeof(shape),f)!=sizeof(shape))return 0;
 uint16_t width,height;memcpy(&width,shape+4,2);memcpy(&height,shape+6,2);
 return width>0&&height>0;
}
static int chronicleAssetsAvailable(void){
 static const char*names[]={"iconsrace.fsh","icons911.fsh","icons356.fsh","icons924.fsh","icons914.fsh"};
 for(unsigned i=0;i<ARRAY_COUNT(names);i++){
  char relative[80],path[MAX_PATH];snprintf(relative,sizeof(relative),"FEData/Chron/%s",names[i]);
  if(!filePath(path,relative)){strcpy(chronicleIssue,"resource path exceeds MAX_PATH");return 0;}
  FILE*f=fopen(path,"rb");if(!f){snprintf(chronicleIssue,sizeof(chronicleIssue),"missing:%s",relative);return 0;}
  int valid=validFshHeader(f);fclose(f);if(!valid){snprintf(chronicleIssue,sizeof(chronicleIssue),"invalid_header:%s",relative);return 0;}
 }
 chronicleIssue[0]=0;return 1;
}
static int (*assetAvailability)(void)=chronicleAssetsAvailable;
static int (WINAPI *showMessage)(HWND,LPCWSTR,LPCWSTR,UINT)=MessageBoxW;
static uintptr_t __cdecl navigationImpl(void*self,const char*name,int a,int b) __asm__("desktopNavigationImpl") __attribute__((used));
static uintptr_t __cdecl navigationImpl(void*self,const char*name,int a,int b){
 DWORD error=GetLastError();char destination[64];unsigned i;int terminated=0;
 for(i=0;i<sizeof(destination);i++)if(!readBytes(destination+i,(uintptr_t)name+i,1))break;else if(!destination[i]){terminated=1;break;}
 int chronicle=terminated&&!strcmp(destination,"chronicle");
 if(chronicle&&!assetAvailability()){
  chronicleBlocked++;status();
  showMessage((HWND)(uintptr_t)read32(0x6b7bf8),
   L"此安装缺少或损坏了 Chronicle（保时捷历史）原始素材。\n\n"
   L"请从完整游戏介质恢复 FEData\\Chron 文件夹。当前会保留在菜单，其他游戏模式可以继续使用。",
   L"NFS5 - Chronicle 素材缺失",MB_OK|MB_ICONINFORMATION);
  SetLastError(error);return 0;
 }
 SetLastError(error);return originalNavigation(self,name,a,b);
}
// Preserve ECX explicitly in addition to the ordinary callee-save registers.
// Stack args remain owned by the original thiscall contract: ret 12.
__attribute__((naked)) static uintptr_t navigationEntry(void){
 __asm__ volatile("pushl %ebp\n\tmovl %esp,%ebp\n\tpushl %ecx\n\tpushl 16(%ebp)\n\tpushl 12(%ebp)\n\tpushl 8(%ebp)\n\tpushl %ecx\n\tcall desktopNavigationImpl\n\taddl $16,%esp\n\tpopl %ecx\n\tpopl %ebp\n\tret $12");
}
// The race UI (pause menu, replay bar) is laid out in virtual pixels, but it read the mouse device in the window's real
// ones (0..640 x 0..480): at Scale 0.8 the cursor stopped at 80% across and down, the replay bar out of reach. Its calls
// for the mouse device get a copy of the device with x and y in virtual pixels (the main menus keep the device).
typedef unsigned char*(__cdecl*DeviceFn)(int);
static unsigned char raceMouseCopy[64] __attribute__((aligned(4)));
static unsigned char*__cdecl raceMouse(int device){
 unsigned char*d=((DeviceFn)0x5372a0)(device);
 if(device!=6||!d||realWidth<=0||realHeight<=0)return d;
 memcpy(raceMouseCopy,d,sizeof(raceMouseCopy));
 int32_t x,y;memcpy(&x,d+4,4);memcpy(&y,d+8,4);
 x=(int32_t)((int64_t)x*virtualWidth/realWidth);y=(int32_t)((int64_t)y*virtualHeight/realHeight);
 memcpy(raceMouseCopy+4,&x,4);memcpy(raceMouseCopy+8,&y,4);
 return raceMouseCopy;
}
// Its click events (0x610a70/74: the replay bar's buttons act on them) carry the window message's real coordinates too:
// stored scaled by {virtual width, real width, virtual height, real height} (clickScale), every register kept.
static int32_t clickScale[4] __asm__("desktopClickScale") __attribute__((used))={1,1,1,1};
__attribute__((naked)) static void raceClick(void){
 __asm__ volatile("pushl %eax\n\tpushl %edx\n\tmovl %ecx,%eax\n\timull desktopClickScale\n\tidivl desktopClickScale+4\n\tmovl %eax,0x610a70\n\t"
  "movl (%esp),%eax\n\timull desktopClickScale+8\n\tidivl desktopClickScale+12\n\tmovl %eax,0x610a74\n\tpopl %edx\n\tpopl %eax\n\tret");
}
static void virtualize(int w,int h,int*outW,int*outH){
 if(w<=0||h<=0){*outW=w;*outH=h;return;}
 float scale=(float)h/referenceHeight*hudScale;
 *outW=(int)lroundf((float)w/scale);*outH=(int)lroundf((float)h/scale);
 if(*outW<1)*outW=1;if(*outH<1)*outH=1;
}
static void previewResolution(int w,int h,int vw,int vh){
 int changed=w!=previewState.selectedWidth||h!=previewState.selectedHeight;
 previewState.ready=0;
 if(w<1||h<1||w>16384||h>16384||vw<1||vh<1||!isfinite(previewState.originX)||!isfinite(previewState.originY))return;
 previewState.selectedWidth=w;previewState.selectedHeight=h;
 previewState.scaleX=previewState.scaleY=1;
 // Exact native 4:3 modes retain every original coordinate and clip value.
 if((int64_t)w*3!=(int64_t)h*4){
  float x=640.f/vw,y=480.f/vh;
  if(x<y)previewState.scaleY=x/y;else previewState.scaleX=y/x;
 }
 previewState.padX=120.f*(1-previewState.scaleX);previewState.padY=90.f*(1-previewState.scaleY);
 previewState.ready=1;if(changed&&installed)status();
}
static void __cdecl previewBackground(void*shape,float x,float y,uint32_t color,int a,int b){
 // This exact call precedes both selected-resolution reads on every preview draw.
 previewState.ready=0;previewState.originX=x;previewState.originY=y;
 nativePreviewBackground(shape,x,y,color,a,b);
}
static float previewX(float x){return previewState.originX+previewState.padX+(x-previewState.originX)*previewState.scaleX;}
static float previewY(float y){return previewState.originY+previewState.padY+(y-previewState.originY)*previewState.scaleY;}
static void __cdecl previewDraw(void*shape,float x,float y,float w,float h,PreviewClip clip,uint32_t color,int a,int b){
 DWORD error=GetLastError();
 if(GetCurrentThreadId()==renderThread&&previewState.ready&&
    (previewState.scaleX!=1||previewState.scaleY!=1)){
  x=previewX(x);y=previewY(y);w*=previewState.scaleX;h*=previewState.scaleY;
  clip.left=(int)floorf(previewX((float)clip.left));clip.right=(int)ceilf(previewX((float)clip.right));
  clip.top=(int)floorf(previewY((float)clip.top));clip.bottom=(int)ceilf(previewY((float)clip.bottom));
  previewFitDraws++;
 }
 SetLastError(error);nativePreviewDraw(shape,x,y,w,h,clip,color,a,b);
}
static void updateSize(void){
 int w=(int)read32(0x619784),h=(int)read32(0x619788);
 if(w<=0||h<=0||w>16384||h>16384)return;
 int changed=w!=realWidth||h!=realHeight;
 realWidth=w;realHeight=h;virtualize(w,h,&virtualWidth,&virtualHeight);
 factorX=(float)w/virtualWidth;factorY=(float)h/virtualHeight;
 if(virtualWidth>0&&virtualHeight>0){clickScale[0]=virtualWidth;clickScale[1]=w;clickScale[2]=virtualHeight;clickScale[3]=h;}
 if(changed){modeUpdates++;if(installed)status();}
}
static void __cdecl midImpl(unsigned tag,const SavedFrame*f){
 if(GetCurrentThreadId()!=renderThread||disabled)return;
 if(tag==0){updateSize();return;}
 if(tag==2){
  if(scaledFont){((FontScaleFn)0x536ce0)((void*)scaledFont,savedScaleX,savedScaleY);scaledFont=0;}
  return;
 }
 if(tag!=1||scaledFont)return;
 uintptr_t font=read32((uintptr_t)f->edi+4),state=read32(font+4);
 float values[2];
 if(!state||!readBytes(values,state+0xb4,sizeof(values))||!isfinite(values[0])||!isfinite(values[1])||
    fabsf(values[0])>64||fabsf(values[1])>64){fontRejected++;return;}
 savedScaleX=values[0];savedScaleY=values[1];scaledFont=font;
 ((FontScaleFn)0x536ce0)((void*)font,savedScaleX*factorX,savedScaleY*factorY);textScaled++;
}
static void __cdecl mid(unsigned tag,const SavedFrame*f){DWORD e=GetLastError();midImpl(tag,f);SetLastError(e);}

/* General pre-instruction callback. FXSR state, GPRs and all flags survive.
 * Copied instructions are straight-line, no relative operands. The mode A3
 * executes before updateSize; text instructions execute after font adjustment.
 */
static size_t makeMid(unsigned char*out,unsigned tag,const unsigned char*original,unsigned size,
                      uintptr_t callback,uintptr_t resume,int originalFirst){
 size_t n=0;if(originalFirst){memcpy(out,original,size);n=size;}
 static const unsigned char before[]={0x9c,0x60,0xfc,0x89,0xe0,0x81,0xec,0x10,0x02,0,0,0x83,0xe4,0xf0,
  0x0f,0xae,0x04,0x24,0xdb,0xe3,0x89,0x84,0x24,0,0x02,0,0,0x50,0x68};
 memcpy(out+n,before,sizeof(before));n+=sizeof(before);memcpy(out+n,&tag,4);n+=4;
 out[n++]=0xb8;uint32_t cb=(uint32_t)callback;memcpy(out+n,&cb,4);n+=4;
 static const unsigned char after[]={0xff,0xd0,0x83,0xc4,0x08,0x0f,0xae,0x0c,0x24,0x8b,0xa4,0x24,0,0x02,0,0,0x61,0x9d};
 memcpy(out+n,after,sizeof(after));n+=sizeof(after);
 if(!originalFirst){memcpy(out+n,original,size);n+=size;}
 out[n++]=0xe9;uint32_t rel=(uint32_t)resume-(uint32_t)(uintptr_t)(out+n+4);memcpy(out+n,&rel,4);return n+4;
}
static int __cdecl layoutHook(const char*name,int set,int w,int h){
 int vw,vh;virtualize(w,h,&vw,&vh);layoutCalls++;
 return originalLayout(name,set,vw,vh);
}
static int __fastcall previewWidth(void*accessor,void*unused){
 (void)unused;int w=((ResolutionFn)0x4baaf0)(accessor),h=((ResolutionFn)0x4bc840)(accessor),vw,vh;
 virtualize(w,h,&vw,&vh);previewResolution(w,h,vw,vh);previewCalls++;return vw;
}
static int __fastcall previewHeight(void*accessor,void*unused){
 (void)unused;int w=((ResolutionFn)0x4baaf0)(accessor),h=((ResolutionFn)0x4bc840)(accessor),vw,vh;
 virtualize(w,h,&vw,&vh);previewResolution(w,h,vw,vh);previewCalls++;return vh;
}
static int signaturesMatch(void){
 for(unsigned i=0;i<ARRAY_COUNT(hudSizeSites);i++)if(memcmp((void*)hudSizeSites[i].site,hudSizeSites[i].expected,hudSizeSites[i].size))return 0;
 for(unsigned i=0;i<ARRAY_COUNT(required);i++)if(memcmp((void*)required[i].site,required[i].bytes,required[i].size))return 0;
 return 1;
}
static void addPatch(uintptr_t site,unsigned size,const unsigned char*after){
 if(patchCount>=ARRAY_COUNT(patches)||size>16){disabled=1;reason="HUD patch capacity exceeded";return;}
 Patch*p=&patches[patchCount++];p->site=site;p->size=size;memcpy(p->before,(void*)site,size);memcpy(p->after,after,size);
}
static void branchPatch(uintptr_t site,unsigned size,uintptr_t target,int call){
 unsigned char bytes[16];memset(bytes,0x90,size);bytes[0]=call?0xe8:0xe9;
 uint32_t rel=(uint32_t)target-(uint32_t)site-5;memcpy(bytes+1,&rel,4);addPatch(site,size,bytes);
}
static int ownership(int after){
 for(unsigned i=0;i<patchCount;i++)if(memcmp((void*)patches[i].site,after?patches[i].after:patches[i].before,patches[i].size))return 0;
 return 1;
}
static int applyPatches(void){
 if(!ownership(0))return 0;
 unsigned writable=0;DWORD ignored;
 for(;writable<patchCount;writable++)if(!VirtualProtect((void*)patches[writable].site,patches[writable].size,PAGE_EXECUTE_READWRITE,&patches[writable].protection))break;
 if(writable!=patchCount||!ownership(0)){
  while(writable){--writable;VirtualProtect((void*)patches[writable].site,patches[writable].size,patches[writable].protection,&ignored);}return 0;
 }
 for(unsigned i=0;i<patchCount;i++)memcpy((void*)patches[i].site,patches[i].after,patches[i].size);
 FlushInstructionCache(GetCurrentProcess(),0,0);
 // Reverse order restores pages shared by multiple operands to the first
 // protection that was recorded before any change to that page.
 int ok=1;for(unsigned i=patchCount;i;i--)if(!VirtualProtect((void*)patches[i-1].site,patches[i-1].size,patches[i-1].protection,&ignored))ok=0;
 return ok;
}
static int restorePatches(void){
 if(!ownership(1))return 0;
 DWORD old,ignored;
 for(unsigned i=patchCount;i;i--){Patch*p=&patches[i-1];if(!VirtualProtect((void*)p->site,p->size,PAGE_EXECUTE_READWRITE,&old))return 0;
  memcpy((void*)p->site,p->before,p->size);VirtualProtect((void*)p->site,p->size,old,&ignored);}
 FlushInstructionCache(GetCurrentProcess(),0,0);return 1;
}
static int install(void){
 if(!signaturesMatch()){reason="HUD bytes differ; no HUD patches installed";return 0;}
 // Validate state selector routing in the native font setter too.
 if(*(unsigned char*)0x53e9a1!=1||*(unsigned char*)0x53e9a2!=2||read32(0x53e978)!=0x53e8bf||read32(0x53e97c)!=0x53e8cd){reason="font state dispatch differs; no HUD patches";return 0;}
 code=VirtualAlloc(0,1024,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);if(!code){reason="HUD thunk allocation failed";return 0;}
 patchCount=0;updateSize();
 for(unsigned i=0;i<ARRAY_COUNT(hudSizeSites);i++){
  const HudSizeSite*s=&hudSizeSites[i];unsigned char bytes[6];memcpy(bytes,s->expected,s->size);
  uint32_t address=(uint32_t)(uintptr_t)(s->axis?&virtualHeight:&virtualWidth);memcpy(bytes+s->operand,&address,4);addPatch(s->site,s->size,bytes);
 }
 const uintptr_t sites[4]={0x44e324,0x44ec58,0x41a495,0x41a4ae};
 const unsigned sizes[4]={5,5,6,5},tags[4]={0,0,1,2};
 for(unsigned i=0;i<4;i++){
  makeMid(code+i*128,tags[i],(unsigned char*)sites[i],sizes[i],(uintptr_t)mid,sites[i]+sizes[i],i<2);
  branchPatch(sites[i],sizes[i],(uintptr_t)(code+i*128),0);
 }
 memcpy(code+512,(void*)0x41e170,12);code[524]=0xe9;uint32_t rel=0x41e17c-(uint32_t)(uintptr_t)(code+529);memcpy(code+525,&rel,4);
 originalLayout=(LayoutFn)(code+512);branchPatch(0x41e170,12,(uintptr_t)layoutHook,0);
 branchPatch(0x4cbbd9,5,(uintptr_t)previewWidth,1);branchPatch(0x4cbbf4,5,(uintptr_t)previewHeight,1);
 memcpy(code+640,(void*)0x4d2100,5);code[645]=0xe9;rel=0x4d2105-(uint32_t)(uintptr_t)(code+650);memcpy(code+646,&rel,4);
 originalNavigation=(NavigationFn)(code+640);branchPatch(0x4d2100,5,(uintptr_t)navigationEntry,0);
 branchPatch(0x4cbb9d,5,(uintptr_t)previewBackground,1);
 for(unsigned i=0;i<ARRAY_COUNT(previewDrawCalls);i++)branchPatch(previewDrawCalls[i],5,(uintptr_t)previewDraw,1);
 for(unsigned i=0;i<ARRAY_COUNT(raceMouseCalls);i++)branchPatch(raceMouseCalls[i],5,(uintptr_t)raceMouse,1);
 for(unsigned i=0;i<ARRAY_COUNT(raceClickStores);i++)branchPatch(raceClickStores[i],12,(uintptr_t)raceClick,1);
 if(disabled||patchCount!=ARRAY_COUNT(patches)){reason="HUD patch count differs";return 0;}
 DWORD old;if(!VirtualProtect(code,1024,PAGE_EXECUTE_READ,&old)){reason="HUD thunk protect failed";return 0;}
 FlushInstructionCache(GetCurrentProcess(),code,1024);
 if(!applyPatches()){
  if(ownership(1))restorePatches();reason="HUD transaction failed; no active HUD";return 0;
 }
 installed=1;reason="height-based HUD, fitted preview and Chronicle guard installed";return 1;
}
static uintptr_t __stdcall hookFlip(void){
 DWORD error=GetLastError();
 if(!renderThread){renderThread=GetCurrentThreadId();if(!install())disabled=1;status();}
 // Keep the driver dispatch untouched after this one frame-boundary install.
 InterlockedCompareExchangePointer((void*volatile*)0x6bd948,(void*)originalFlip,(void*)hookFlip);
 SetLastError(error);return originalFlip();
}
static DWORD WINAPI initialize(void*unused){
 char exe[MAX_PATH];DWORD n=GetModuleFileNameA(0,exe,sizeof(exe));
 if(!n||n>=sizeof(exe)||!pathAllowed(exe))return 0;
 char*slash=strrchr(exe,'\\');size_t rootLength=(size_t)(slash-exe)+1;memcpy(releaseRoot,exe,rootLength);releaseRoot[rootLength]=0;
 char path[MAX_PATH],ini[MAX_PATH],expectedDriver[MAX_PATH];
 if(!filePath(path,"DesktopHUD.release"))return 0;
 FILE*marker=fopen(path,"rb");if(!marker)return 0;char markerText[40]={0};size_t markerSize=fread(markerText,1,sizeof(markerText)-1,marker);fclose(marker);
 const char requiredMarker[]="NFS5-DX11-Desktop-v1";
 if(markerSize>=sizeof(markerText)-1)return 0;markerText[strcspn(markerText,"\r\n")]=0;
 if(strcmp(markerText,requiredMarker))return 0;
 if(!peAllowed((unsigned char*)GetModuleHandleA(0))||!filePath(path,"nfs5.dll")||!hashMatches(exe,EXE_SHA)||!hashMatches(path,VEROK_SHA)||
    !IsProcessorFeaturePresent(PF_XMMI64_INSTRUCTIONS_AVAILABLE)){reason="EXE, Verok, or FXSR guard failed";status();return 0;}
 if(GetModuleHandleA("NFS5OpenXR.asi")||GetModuleHandleA("nfs5_enhanced.asi")){reason="another HUD or VR owner loaded; no HUD patches";status();return 0;}
 if(!filePath(ini,"DesktopHUD.ini")||!filePath(expectedDriver,"Drivers\\dx7\\dx7z.dll"))return 0;
 if(!GetPrivateProfileIntA("HUD","Enabled",1,ini)){reason="disabled in config";status();return 0;}
 char value[64];GetPrivateProfileStringA("HUD","Scale","1.0",value,sizeof(value),ini);hudScale=strtof(value,0);
 /* The launcher's "original" start sets NFS5_HUD_SCALE for the game only, leaving DesktopHUD.ini as the player set it. */
 if(GetEnvironmentVariableA("NFS5_HUD_SCALE",value,sizeof(value))&&value[0])hudScale=strtof(value,0);
 if(!isfinite(hudScale)||hudScale<.5f||hudScale>2.f)hudScale=1;
 referenceHeight=(float)GetPrivateProfileIntA("HUD","ReferenceHeight",480,ini);
 if(referenceHeight<240||referenceHeight>1080)referenceHeight=480;
 if(!filePath(path,"DesktopHUD.renderer.sha256"))return 0;
 char sha[66]={0};FILE*f=fopen(path,"r");if(f){fgets(sha,sizeof(sha),f);fclose(f);}
 sha[strcspn(sha,"\r\n ")]=0;if(strlen(sha)!=64||strspn(sha,"0123456789abcdef")!=64){reason="modern driver hash allowlist absent";status();return 0;}
 for(unsigned attempt=0;attempt<1200;attempt++){
  Sleep(100);HMODULE renderer=GetModuleHandleA("dx7z.dll");if(!renderer)continue;
  char path[MAX_PATH];n=GetModuleFileNameA(renderer,path,sizeof(path));
  if(!n||n>=sizeof(path)||_stricmp(path,expectedDriver)||!hashMatches(path,sha)){reason="modern driver identity failed";status();return 0;}
  FlipFn flip=(FlipFn)GetProcAddress(renderer,"_THRASH_pageflip@0");void*tri=(void*)GetProcAddress(renderer,"_THRASH_drawtri@12");
  if(!flip||!tri||read32(0x6bd928)!=(uintptr_t)tri)continue;
  // The flip slot holds the driver's flip, or the VR observer's hook (LiveNative.asi) when it got there first: then this
  // one-frame install goes in front of it and hands the slot back. Waiting for the driver's own flip there instead
  // never ended in those launches, and the HUD stayed unscaled (about every other launch).
  FlipFn current=(FlipFn)read32(0x6bd948);
  if(current!=flip){
   HMODULE owner=0;char ownerPath[MAX_PATH];DWORD m=0;
   if(!current||!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,(const char*)current,&owner)||
      !(m=GetModuleFileNameA(owner,ownerPath,sizeof(ownerPath)))||m>=sizeof(ownerPath))continue;
   const char*name=strrchr(ownerPath,'\\');name=name?name+1:ownerPath;
   if(_stricmp(name,"LiveNative.asi"))continue;
  }
  HMODULE pinned;if(!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,(const char*)unused,&pinned)){reason="cannot pin HUD module";status();return 0;}
  originalFlip=current;if(InterlockedCompareExchangePointer((void*volatile*)0x6bd948,(void*)hookFlip,(void*)current)!=(void*)current)continue;
  reason="waiting for first render-thread flip";status();return 0;
 }
 reason="modern driver dispatch timed out; no HUD patches";status();return 0;
}
#ifndef DESKTOP_HUD_TEST
BOOL WINAPI DllMain(HINSTANCE self,DWORD why,LPVOID reserved){
 (void)reserved;if(why==DLL_PROCESS_ATTACH){DisableThreadLibraryCalls(self);char exe[MAX_PATH];DWORD n=GetModuleFileNameA(0,exe,sizeof(exe));
  if(n&&n<sizeof(exe)&&pathAllowed(exe)){
   HANDLE thread=CreateThread(0,0,initialize,self,0,0);if(thread)CloseHandle(thread);}}
 return TRUE;
}
#endif
