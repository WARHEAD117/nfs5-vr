#define DESKTOP_HUD_TEST
#include "desktop_hud.c"
#include "native_font_fixture.h"
static int checks,failed;
#define CHECK(x) do{checks++;if(!(x)){failed++;printf("FAIL %d: %s\n",__LINE__,#x);}}while(0)
SavedFrame targetFrame __asm__("targetFrame"), observerFrame;
unsigned char beforeFX[512] __asm__("beforeFX") __attribute__((aligned(16)));
unsigned char targetFX[512] __asm__("targetFX") __attribute__((aligned(16)));
unsigned char callerFX[512] __asm__("callerFX") __attribute__((aligned(16)));
unsigned char xmmPattern[16] __asm__("xmmPattern") __attribute__((aligned(16)))={0,17,34,51,68,85,102,119,136,153,170,187,204,221,238,255};
uint32_t defaultMxcsr __asm__("defaultMxcsr")=0x3f80;
uint32_t changedMxcsr __asm__("changedMxcsr")=0x1f80;
uint16_t testControl __asm__("testControl")=0x077f;
void *testThunk __asm__("testThunk");
unsigned targetCalls,observerCalls,observerTag;
unsigned observedModeValue;
void*navThunk __asm__("navThunk");
const char*navName __asm__("navName");
uint32_t navEax __asm__("navEax"),navEcx __asm__("navEcx"),navRegisters[4] __asm__("navRegisters"),navEspBefore __asm__("navEspBefore"),navEspAfter __asm__("navEspAfter");
static unsigned nativeNavCalls,messageCalls,assetsPresent;
static void*seenSelf;static const char*seenName;static int seenA,seenB;
static struct {void*shape;float x,y,w,h;PreviewClip clip;uint32_t color;int a,b;} previewCapture;
static unsigned backgroundCalls,drawCalls;
float previewArgs[4] __asm__("previewArgs")={140,245,64,80};
void*previewThunk __asm__("previewThunk");
static void __cdecl fakeBackground(void*shape,float x,float y,uint32_t color,int a,int b){
 backgroundCalls++;previewCapture.shape=shape;previewCapture.x=x;previewCapture.y=y;previewCapture.color=color;previewCapture.a=a;previewCapture.b=b;
}
static void __cdecl fakePreview(void*shape,float x,float y,float w,float h,PreviewClip clip,uint32_t color,int a,int b){
 drawCalls++;previewCapture.shape=shape;previewCapture.x=x;previewCapture.y=y;previewCapture.w=w;previewCapture.h=h;previewCapture.clip=clip;
 previewCapture.color=color;previewCapture.a=a;previewCapture.b=b;
}
__attribute__((naked))static void invokePreview(void){
 __asm__ volatile("pushal\n\tmovl %esp,navEspBefore\n\tmovl $0x11223344,%ebx\n\tmovl $0x33445566,%esi\n\tmovl $0x55667788,%edi\n\tmovl $0x778899aa,%ebp\n\tpushl $9\n\tpushl $7\n\tpushl $0xaabbccdd\n\tpushl $380\n\tpushl $340\n\tpushl $200\n\tpushl $100\n\tpushl previewArgs+12\n\tpushl previewArgs+8\n\tpushl previewArgs+4\n\tpushl previewArgs\n\tpushl $0x1234\n\tcall *previewThunk\n\taddl $48,%esp\n\tmovl %esp,navEspAfter\n\tmovl %ebx,navRegisters\n\tmovl %esi,navRegisters+4\n\tmovl %edi,navRegisters+8\n\tmovl %ebp,navRegisters+12\n\tpopal\n\tret");
}
static int fakeAssets(void){return assetsPresent;}
static int WINAPI fakeMessage(HWND window,LPCWSTR text,LPCWSTR title,UINT type){
 (void)window;(void)text;(void)title;(void)type;messageCalls++;SetLastError(9999);return IDOK;
}
static uintptr_t __attribute__((thiscall)) fakeNavigation(void*self,const char*name,int a,int b){
 nativeNavCalls++;seenSelf=self;seenName=name;seenA=a;seenB=b;return 0xabcdef01;
}
__attribute__((naked))static void invokeNavigation(void){
 __asm__ volatile("pushal\n\tmovl %esp,navEspBefore\n\tmovl $0x11223344,%ebx\n\tmovl $0x33445566,%esi\n\tmovl $0x55667788,%edi\n\tmovl $0x778899aa,%ebp\n\tpushl $30\n\tpushl $20\n\tpushl navName\n\tmovl $0x6a4000,%ecx\n\tcall *navThunk\n\tmovl %esp,navEspAfter\n\tmovl %eax,navEax\n\tmovl %ecx,navEcx\n\tmovl %ebx,navRegisters\n\tmovl %esi,navRegisters+4\n\tmovl %edi,navRegisters+8\n\tmovl %ebp,navRegisters+12\n\tpopal\n\tret");
}
uint32_t returnedEax __asm__("returnedEax"),returnedFlags __asm__("returnedFlags");
void __cdecl captureTarget(const SavedFrame *f) __asm__("captureTarget") __attribute__((used));
void __cdecl captureTarget(const SavedFrame *f){targetFrame=*f;targetCalls++;}
__attribute__((naked)) static void originalTarget(void) {
    __asm__ volatile("fxsave targetFX\n\tpushfl\n\tpushal\n\tcld\n\tmovl %esp,%eax\n\tpushl %eax\n\tcall captureTarget\n\taddl $4,%esp\n\tpopal\n\tpopfl\n\tmovl $0xface1234,%eax\n\tret $4");
}
static void __cdecl clobberObserve(unsigned tag,const SavedFrame *f){
    observerCalls++;observerTag=tag;observerFrame=*f;
    observedModeValue=read32(0x61978c);
    __asm__ volatile("fninit\n\tfld1\n\tldmxcsr changedMxcsr\n\tpxor %%xmm0,%%xmm0\n\tpxor %%xmm1,%%xmm1\n\tpxor %%xmm2,%%xmm2\n\tpxor %%xmm3,%%xmm3\n\tpxor %%xmm4,%%xmm4\n\tpxor %%xmm5,%%xmm5\n\tpxor %%xmm6,%%xmm6\n\tpxor %%xmm7,%%xmm7\n\tstc\n\tstd" ::: "xmm0","xmm1","xmm2","xmm3","xmm4","xmm5","xmm6","xmm7");
}
__attribute__((naked)) static void invokeThunk(void) {
    __asm__ volatile("pushfl\n\tpushal\n\tfxsave callerFX\n\tfninit\n\tfldcw testControl\n\tfld1\n\tfldz\n\tldmxcsr defaultMxcsr\n\tmovdqu xmmPattern,%xmm0\n\tmovdqu xmmPattern,%xmm1\n\tmovdqu xmmPattern,%xmm2\n\tmovdqu xmmPattern,%xmm3\n\tmovdqu xmmPattern,%xmm4\n\tmovdqu xmmPattern,%xmm5\n\tmovdqu xmmPattern,%xmm6\n\tmovdqu xmmPattern,%xmm7\n\tfxsave beforeFX\n\tpushl $0x647\n\tpopfl\n\tmovl $0x11223344,%eax\n\tmovl $0x55667788,%ecx\n\tmovl $0x99aabbcc,%edx\n\tmovl $0x12345678,%ebx\n\tmovl $0x67654321,%esi\n\tmovl $0xabcdef01,%edi\n\tmovl $0x10203040,%ebp\n\tpushl $0xfeedbeef\n\tcall *testThunk\n\tmovl %eax,returnedEax\n\tpushfl\n\tpopl returnedFlags\n\tcld\n\tfxrstor callerFX\n\tpopal\n\tpopfl\n\tret");
}
int main(void){
 CHECK(sizeof(SavedFrame)==44);CHECK(ARRAY_COUNT(hudSizeSites)==61);CHECK(ARRAY_COUNT(patches)==88);
 CHECK(pathAllowed("D:\\Portable Game\\nfs5.exe"));CHECK(!pathAllowed("D:\\Portable Game\\Porsche.exe"));
 unsigned char*image=VirtualAlloc((void*)0x400000,0x2c4000,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
 if(!image){printf("fixture allocation failed: %lu\n",GetLastError());return 2;}
 IMAGE_DOS_HEADER*dos=(IMAGE_DOS_HEADER*)image;dos->e_magic=IMAGE_DOS_SIGNATURE;dos->e_lfanew=0x80;
 IMAGE_NT_HEADERS32*pe=(IMAGE_NT_HEADERS32*)(image+0x80);pe->Signature=IMAGE_NT_SIGNATURE;pe->FileHeader.Machine=IMAGE_FILE_MACHINE_I386;
 pe->FileHeader.TimeDateStamp=0x5d0d3dc7;pe->OptionalHeader.ImageBase=0x400000;pe->OptionalHeader.SizeOfImage=0x2c4000;pe->OptionalHeader.Magic=IMAGE_NT_OPTIONAL_HDR32_MAGIC;
 CHECK(peAllowed(image));pe->FileHeader.TimeDateStamp++;CHECK(!peAllowed(image));pe->FileHeader.TimeDateStamp--;
 for(unsigned i=0;i<ARRAY_COUNT(hudSizeSites);i++)memcpy((void*)hudSizeSites[i].site,hudSizeSites[i].expected,hudSizeSites[i].size);
 for(unsigned i=0;i<ARRAY_COUNT(required);i++)memcpy((void*)required[i].site,required[i].bytes,required[i].size);
 memcpy((void*)0x536ce0,nativeFont0,sizeof(nativeFont0));memcpy((void*)0x53e890,nativeFont1,sizeof(nativeFont1));
 CHECK(signaturesMatch());*(unsigned char*)0x417a9b^=1;CHECK(!signaturesMatch());*(unsigned char*)0x417a9b^=1;
 DWORD old;CHECK(VirtualProtect(image,0x1b0000,PAGE_EXECUTE_READ,&old));
 const int modes[][2]={{640,480},{1280,720},{1920,1080},{3440,1440},{3840,2160},{1024,768}};
 const float scales[]={.8f,1,1.2f};
 for(unsigned i=0;i<ARRAY_COUNT(modes);i++)for(unsigned j=0;j<ARRAY_COUNT(scales);j++){
  int vw,vh;hudScale=scales[j];virtualize(modes[i][0],modes[i][1],&vw,&vh);
  CHECK(abs(vh-(int)lroundf(480/hudScale))<=1);
  CHECK(fabsf((float)vw/vh-(float)modes[i][0]/modes[i][1])<.003f);
  int vw2,vh2;virtualize(vw,vh,&vw2,&vh2);CHECK(vw2==vw&&vh2==vh);
 }
 hudScale=1;*(int*)0x619784=1280;*(int*)0x619788=720;renderThread=GetCurrentThreadId();updateSize();
 CHECK(virtualWidth==853&&virtualHeight==480);CHECK(fabsf(factorY-1.5f)<1e-6f);
 uintptr_t holder=0x6a1000,font=0x6a2000,state=0x6a3000;*(uintptr_t*)(holder+4)=font;*(uintptr_t*)(font+4)=state;
 ((FontScaleFn)0x536ce0)((void*)font,1.25f,.875f);CHECK(*(float*)(state+0xb4)==1.25f&&*(float*)(state+0xb8)==.875f);
 SavedFrame sf={0};sf.edi=(uint32_t)holder;factorX=factorY=2;
 SetLastError(4545);mid(1,&sf);CHECK(GetLastError()==4545);CHECK(scaledFont==font);CHECK(*(float*)(state+0xb4)==2.5f&&*(float*)(state+0xb8)==1.75f);
 mid(2,&sf);CHECK(!scaledFont);CHECK(*(float*)(state+0xb4)==1.25f&&*(float*)(state+0xb8)==.875f);
 // Pointer reuse/new state must use current native values, not cached font scales.
 ((FontScaleFn)0x536ce0)((void*)font,.5f,1.5f);mid(1,&sf);CHECK(*(float*)(state+0xb4)==1&&*(float*)(state+0xb8)==3);
 mid(2,&sf);CHECK(*(float*)(state+0xb4)==.5f&&*(float*)(state+0xb8)==1.5f);
 sf.edi=0;unsigned reject=fontRejected;mid(1,&sf);CHECK(fontRejected==reject+1&&!scaledFont);
 unsigned char*thunk=VirtualAlloc(0,128,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);CHECK(thunk!=0);
 size_t n=makeMid(thunk,0x12345678,0,0,(uintptr_t)clobberObserve,(uintptr_t)originalTarget,0);
 CHECK(n<=128);CHECK(VirtualProtect(thunk,128,PAGE_EXECUTE_READ,&old));FlushInstructionCache(GetCurrentProcess(),thunk,n);testThunk=thunk;
 invokeThunk();CHECK(observerCalls==1&&targetCalls==1);CHECK(observerTag==0x12345678);
 CHECK(!memcmp(&observerFrame,&targetFrame,sizeof(SavedFrame)));CHECK(targetFrame.arg==0xfeedbeef);CHECK(targetFrame.eax==0x11223344);
 CHECK(targetFrame.ecx==0x55667788&&targetFrame.edx==0x99aabbcc);CHECK(targetFrame.ebx==0x12345678&&targetFrame.esi==0x67654321&&targetFrame.edi==0xabcdef01&&targetFrame.ebp==0x10203040);
 CHECK((targetFrame.flags&0xcd5)==(0x647&0xcd5));CHECK((returnedFlags&0xcd5)==(0x647&0xcd5));CHECK(returnedEax==0xface1234);
 CHECK(!memcmp(beforeFX,targetFX,160));CHECK(!memcmp(beforeFX+160,targetFX+160,128));
 // Execute the original mode store before callback; preserve flags/registers.
 CHECK(VirtualProtect(thunk,128,PAGE_READWRITE,&old));
 n=makeMid(thunk,0x99,required[0].bytes,5,(uintptr_t)clobberObserve,(uintptr_t)originalTarget,1);
 CHECK(VirtualProtect(thunk,128,PAGE_EXECUTE_READ,&old));FlushInstructionCache(GetCurrentProcess(),thunk,n);invokeThunk();
 CHECK(observedModeValue==0x11223344&&read32(0x61978c)==0x11223344);CHECK(targetFrame.eax==0x11223344&&targetCalls==2);
 CHECK((targetFrame.flags&0xcd5)==(0x647&0xcd5));CHECK(!memcmp(beforeFX,targetFX,160));
 // Execute the original text-end A1 after the callback, with native EAX effect.
 *(uint32_t*)0x60c7ec=0x76543210;CHECK(VirtualProtect(thunk,128,PAGE_READWRITE,&old));
 n=makeMid(thunk,0x98,required[3].bytes,5,(uintptr_t)clobberObserve,(uintptr_t)originalTarget,0);
 CHECK(VirtualProtect(thunk,128,PAGE_EXECUTE_READ,&old));FlushInstructionCache(GetCurrentProcess(),thunk,n);invokeThunk();
 CHECK(observerFrame.eax==0x11223344&&targetFrame.eax==0x76543210);CHECK(targetCalls==3);
 CHECK((targetFrame.flags&0xcd5)==(0x647&0xcd5));
 // Execute both original text-begin MOVs, no split instructions or relocation.
 void*entryPage=VirtualAlloc((void*)0x67650000,65536,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
 if(!entryPage){printf("fixture allocation failed: %lu\n",GetLastError());return 2;}
 *(uint32_t*)0x6765431d=0x12344321;*(uint32_t*)0x67654329=0xabcddcba;
 CHECK(VirtualProtect(thunk,128,PAGE_READWRITE,&old));
 n=makeMid(thunk,0x97,required[2].bytes,6,(uintptr_t)clobberObserve,(uintptr_t)originalTarget,0);
 CHECK(VirtualProtect(thunk,128,PAGE_EXECUTE_READ,&old));FlushInstructionCache(GetCurrentProcess(),thunk,n);invokeThunk();
 CHECK(observerFrame.ecx==0x55667788&&observerFrame.edx==0x99aabbcc);
 CHECK(targetFrame.ecx==0x12344321&&targetFrame.edx==0xabcddcba&&targetCalls==4);
 CHECK(targetFrame.esi==0x67654321&&targetFrame.edi==0xabcdef01&&targetFrame.ebp==0x10203040);
 CHECK((targetFrame.flags&0xcd5)==(0x647&0xcd5));CHECK(!memcmp(beforeFX,targetFX,160));
 // The preview alone fits selected virtual geometry in its original 240x180 panel.
 nativePreviewBackground=fakeBackground;nativePreviewDraw=fakePreview;previewThunk=(void*)previewDraw;
 previewBackground((void*)0x1234,100,200,0xaabbccdd,7,9);
 CHECK(backgroundCalls==1&&previewCapture.x==100&&previewCapture.y==200&&previewCapture.color==0xaabbccdd);
 CHECK(!previewState.ready);invokePreview();CHECK(previewCapture.x==140&&previewCapture.y==245&&previewCapture.w==64&&previewCapture.h==80);
 for(unsigned i=0;i<ARRAY_COUNT(modes);i++)for(unsigned j=0;j<ARRAY_COUNT(scales);j++){
  int vw,vh;hudScale=scales[j];virtualize(modes[i][0],modes[i][1],&vw,&vh);
  previewResolution(modes[i][0],modes[i][1],vw,vh);CHECK(previewState.ready);
  if((int64_t)modes[i][0]*3==(int64_t)modes[i][1]*4){
   CHECK(previewState.scaleX==1&&previewState.scaleY==1&&previewState.padX==0&&previewState.padY==0);
  }else{
   CHECK(fabsf(640.f/vw*previewState.scaleX-480.f/vh*previewState.scaleY)<1e-6f);
   CHECK(fabsf(240*previewState.scaleX/(180*previewState.scaleY)-(float)vw/vh)<.00001f);
  }
  CHECK(previewState.padX>=0&&previewState.padY>=0);
 }
 hudScale=.8f;int pvw,pvh;virtualize(1920,1080,&pvw,&pvh);previewResolution(1920,1080,pvw,pvh);
 CHECK(pvw==1067&&pvh==600&&previewState.scaleX==1&&fabsf(previewState.scaleY-.7497657f)<1e-6f);
 SetLastError(3434);invokePreview();CHECK(GetLastError()==3434&&navEspBefore==navEspAfter);
 CHECK(navRegisters[0]==0x11223344&&navRegisters[1]==0x33445566&&navRegisters[2]==0x55667788&&navRegisters[3]==0x778899aa);
 CHECK(previewCapture.shape==(void*)0x1234&&previewCapture.color==0xaabbccdd&&previewCapture.a==7&&previewCapture.b==9);
 CHECK(previewCapture.x==140&&fabsf(previewCapture.y-(200+previewState.padY+45*previewState.scaleY))<1e-5f);
 CHECK(previewCapture.w==64&&fabsf(previewCapture.h-80*previewState.scaleY)<1e-5f);
 CHECK(previewCapture.clip.left==100&&previewCapture.clip.right==340&&previewCapture.clip.top==222&&previewCapture.clip.bottom==358);
 virtualize(640,480,&pvw,&pvh);previewResolution(640,480,pvw,pvh);invokePreview();
 CHECK(previewCapture.x==140&&previewCapture.y==245&&previewCapture.w==64&&previewCapture.h==80);
 CHECK(previewCapture.clip.left==100&&previewCapture.clip.right==340&&previewCapture.clip.top==200&&previewCapture.clip.bottom==380);
 previewResolution(0,1080,0,600);CHECK(!previewState.ready);invokePreview();CHECK(previewCapture.y==245&&previewCapture.h==80);
 hudScale=1;
 // Header checks use a private temporary stream, never synthetic game assets.
 unsigned char fsh[40]={0};memcpy(fsh,"SHPI",4);*(uint32_t*)(fsh+4)=40;*(uint32_t*)(fsh+8)=1;
 *(uint32_t*)(fsh+20)=24;*(uint16_t*)(fsh+28)=2;*(uint16_t*)(fsh+30)=2;
 FILE*temp=tmpfile();CHECK(temp!=0);CHECK(fwrite(fsh,1,40,temp)==40);fflush(temp);CHECK(validFshHeader(temp));
 fsh[0]='X';rewind(temp);CHECK(fwrite(fsh,1,40,temp)==40);fflush(temp);CHECK(!validFshHeader(temp));fsh[0]='S';
 *(uint32_t*)(fsh+8)=0;rewind(temp);CHECK(fwrite(fsh,1,40,temp)==40);fflush(temp);CHECK(!validFshHeader(temp));*(uint32_t*)(fsh+8)=1;
 *(uint32_t*)(fsh+20)=100;rewind(temp);CHECK(fwrite(fsh,1,40,temp)==40);fflush(temp);CHECK(!validFshHeader(temp));fclose(temp);
 assetAvailability=fakeAssets;showMessage=fakeMessage;originalNavigation=fakeNavigation;navThunk=(void*)navigationEntry;
 navName="chronicle";assetsPresent=0;SetLastError(1234);invokeNavigation();CHECK(GetLastError()==1234);
 CHECK(navEax==0&&messageCalls==1&&nativeNavCalls==0);CHECK(navEcx==0x6a4000&&navEspBefore==navEspAfter);
 CHECK(navRegisters[0]==0x11223344&&navRegisters[1]==0x33445566&&navRegisters[2]==0x55667788&&navRegisters[3]==0x778899aa);
 navName="singleplayer";invokeNavigation();CHECK(navEax==0xabcdef01&&nativeNavCalls==1&&messageCalls==1);
 CHECK(seenSelf==(void*)0x6a4000&&seenName==navName&&seenA==20&&seenB==30);CHECK(navEcx==0x6a4000&&navEspBefore==navEspAfter);
 navName="chronicle";assetsPresent=1;invokeNavigation();CHECK(navEax==0xabcdef01&&nativeNavCalls==2&&messageCalls==1);
 navName=0;invokeNavigation();CHECK(nativeNavCalls==3&&messageCalls==1&&seenName==0);CHECK(navEspBefore==navEspAfter);
 navName="chroniclepicture";assetsPresent=0;invokeNavigation();CHECK(nativeNavCalls==4&&messageCalls==1);
 navName="Chronicle";invokeNavigation();CHECK(nativeNavCalls==5&&messageCalls==1);
 CHECK(install());CHECK(installed&&patchCount==88&&ownership(1));
 // Exercise the exact generated A1 gateway and its native resume address.
 // The private EXE fixture resumes at a ret12 instead of entering game logic.
 CHECK(!memcmp(code+640,required[12].bytes,5));
 CHECK((uint32_t)(uintptr_t)(code+650)+*(uint32_t*)(code+646)==0x4d2105);
 unsigned char resumeBytes[7];memcpy(resumeBytes,(void*)0x4d2105,sizeof(resumeBytes));
 CHECK(VirtualProtect((void*)0x4d2105,sizeof(resumeBytes),PAGE_EXECUTE_READWRITE,&old));
 memcpy((void*)0x4d2105,"\xc2\x0c\x00",3);FlushInstructionCache(GetCurrentProcess(),(void*)0x4d2105,3);
 *(uint32_t*)0x628c70=0x76544321;navThunk=(void*)originalNavigation;invokeNavigation();
 CHECK(navEax==0x76544321&&navEspBefore==navEspAfter&&navEcx==0x6a4000);
 memcpy((void*)0x4d2105,resumeBytes,sizeof(resumeBytes));CHECK(VirtualProtect((void*)0x4d2105,sizeof(resumeBytes),old,&old));
 FlushInstructionCache(GetCurrentProcess(),(void*)0x4d2105,sizeof(resumeBytes));
 MEMORY_BASIC_INFORMATION mem;CHECK(VirtualQuery((void*)0x417a9b,&mem,sizeof(mem))==sizeof(mem));CHECK(mem.Protect==PAGE_EXECUTE_READ);
 CHECK(!applyPatches());CHECK(restorePatches());CHECK(signaturesMatch());CHECK(!restorePatches());
 CHECK(VirtualQuery((void*)0x417a9b,&mem,sizeof(mem))==sizeof(mem));CHECK(mem.Protect==PAGE_EXECUTE_READ);
 printf("DesktopHUD checks=%d failed=%d. Native font/thunk/navigation/12-argument preview ABI, preview aspect fit, virtual sizing, FSH headers, guards and 88-patch ownership exercised; no game/renderer loaded.\n",checks,failed);
 VirtualFree(code,0,MEM_RELEASE);VirtualFree(thunk,0,MEM_RELEASE);VirtualFree(entryPage,0,MEM_RELEASE);VirtualFree(image,0,MEM_RELEASE);return failed?1:0;
}
