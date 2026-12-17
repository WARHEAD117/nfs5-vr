// SPDX-License-Identifier: GPL-3.0-or-later
#include "xr_d3d11_bridge.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <deque>
#include <algorithm>
#include <limits>
#include "../head_pose/seated_pose.hpp"
using namespace nfs5xr;
static int checks=0,failed=0;
static void check(bool ok,const char *label){++checks;std::printf("%s %s\n",ok?"PASS":"FAIL",label);if(!ok)++failed;}
struct Mock;
static Mock *g=nullptr;
struct Mock {
    ID3D11Device *device;LUID luid;D3D_FEATURE_LEVEL minimum=D3D_FEATURE_LEVEL_10_0;
    bool extension=true,opaque=true,formats=true,requirements=false,session=false,frame=false,shouldRender=true,tracking=true;
    bool running=false,invalid=false;int badView=0;
    int configCount=2,chainCount=0,waitFrames=0,beginFrames=0,endFrames=0,locates=0,endSessions=0,destroyedChains=0,destroyedSessions=0,destroyedInstances=0;
    int lastLayers=-1,waits[2]{},releases[2]{},acquires[2]{};
    bool acquired[2]{},waited[2]{};
    std::uint32_t widths[2]{},heights[2]{};
    ID3D11Texture2D *textures[2]{};
    XrTime predicted=123456789;float poseOffset=0;float submittedX[2]{};
    std::string missing,failName;int failEye=-1,failTimes=1;XrResult failCode=XR_ERROR_RUNTIME_FAILURE;
    std::vector<std::int64_t> availableFormats{DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_FORMAT_B8G8R8A8_UNORM_SRGB,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,DXGI_FORMAT_R8G8B8A8_UNORM};
    std::deque<XrSessionState> events;bool instanceLoss=false;
    std::vector<std::string> calls;
    bool liveSpaces[2]{};int createdSpaceCount=0,destroyedSpaceCount=0,headLocates=0,badHead=0;
    XrTime headTime=0,eyeTime=0;
    XrSpaceLocationFlags headFlags=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT|XR_SPACE_LOCATION_POSITION_VALID_BIT|XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT|XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
    XrPosef headPose{{0,0,0,1},{.007f,1.63f,.02f}};
    std::vector<XrSpace> destroyedSpaceOrder;
    std::deque<XrEventDataReferenceSpaceChangePending> referenceChanges,waitChanges;
    const Frame *callerFrame=nullptr;Frame observedBeforeRetire{};
    explicit Mock(ID3D11Device *d,LUID l):device(d),luid(l){g=this;}
    ~Mock(){for(auto *t:textures)if(t)t->Release();g=nullptr;}
    XrResult called(const char *name,int eye=-1){calls.emplace_back(name);if(failName==name&&(failEye<0||eye==failEye)&&failTimes!=0){if(failTimes>0)--failTimes;return failCode;}return XR_SUCCESS;}
    static int eye(XrSwapchain c){return static_cast<int>((std::uintptr_t)c)-100;}
    static XrResult XRAPI_PTR enumerateExtensions(const char*,std::uint32_t cap,std::uint32_t *n,XrExtensionProperties *out){*n=g->extension?1:0;if(cap&&*n){std::strcpy(out[0].extensionName,XR_KHR_D3D11_ENABLE_EXTENSION_NAME);out[0].extensionVersion=1;}return g->called("extensions");}
    static XrResult XRAPI_PTR createInstance(const XrInstanceCreateInfo *in,XrInstance *out){if(in->enabledExtensionCount!=1||std::strcmp(in->enabledExtensionNames[0],XR_KHR_D3D11_ENABLE_EXTENSION_NAME))g->invalid=true;*out=(XrInstance)1;return g->called("createInstance");}
    static XrResult XRAPI_PTR destroyInstance(XrInstance){++g->destroyedInstances;return g->called("destroyInstance");}
    static XrResult XRAPI_PTR getSystem(XrInstance,const XrSystemGetInfo *in,XrSystemId *out){if(in->formFactor!=XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY)g->invalid=true;*out=7;return g->called("getSystem");}
    static XrResult XRAPI_PTR graphics(XrInstance,XrSystemId,XrGraphicsRequirementsD3D11KHR *out){g->requirements=true;out->adapterLuid=g->luid;out->minFeatureLevel=g->minimum;return g->called("graphicsRequirements");}
    static XrResult XRAPI_PTR configurations(XrInstance,XrSystemId,XrViewConfigurationType type,std::uint32_t cap,std::uint32_t *n,XrViewConfigurationView *out){*n=g->configCount;if(type!=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO)g->invalid=true;if(cap){for(std::uint32_t e=0;e<cap&&e<2;++e){out[e].recommendedImageRectWidth=100+20*e;out[e].recommendedImageRectHeight=80+10*e;out[e].maxImageRectWidth=1000;out[e].maxImageRectHeight=1000;out[e].recommendedSwapchainSampleCount=4;out[e].maxSwapchainSampleCount=4;}}return g->called("viewConfigurations");}
    static XrResult XRAPI_PTR blendModes(XrInstance,XrSystemId,XrViewConfigurationType,std::uint32_t cap,std::uint32_t *n,XrEnvironmentBlendMode *out){*n=1;if(cap)out[0]=g->opaque?XR_ENVIRONMENT_BLEND_MODE_OPAQUE:XR_ENVIRONMENT_BLEND_MODE_ADDITIVE;return g->called("blendModes");}
    static XrResult XRAPI_PTR createSession(XrInstance,const XrSessionCreateInfo *in,XrSession *out){if(!g->requirements)g->invalid=true;auto *binding=(const XrGraphicsBindingD3D11KHR*)in->next;if(!binding||binding->type!=XR_TYPE_GRAPHICS_BINDING_D3D11_KHR||binding->device!=g->device)g->invalid=true;XrResult r=g->called("createSession");if(XR_SUCCEEDED(r)){*out=(XrSession)2;g->session=true;}return r;}
    static XrResult XRAPI_PTR destroySession(XrSession){if(g->frame||g->liveSpaces[0]||g->liveSpaces[1])g->invalid=true;++g->destroyedSessions;g->session=g->running=false;return g->called("destroySession");}
    static XrResult XRAPI_PTR createSpace(XrSession session,const XrReferenceSpaceCreateInfo *in,XrSpace *out){
      int e=in->referenceSpaceType==XR_REFERENCE_SPACE_TYPE_LOCAL?0:in->referenceSpaceType==XR_REFERENCE_SPACE_TYPE_VIEW?1:-1;
      const auto&p=in->poseInReferenceSpace;
      if(session!=(XrSession)2||e<0||p.orientation.w!=1||p.orientation.x||p.orientation.y||p.orientation.z||p.position.x||p.position.y||p.position.z)g->invalid=true;
      XrResult r=g->called("createSpace",e);if(XR_SUCCEEDED(r)&&e>=0){if(g->liveSpaces[e])g->invalid=true;g->liveSpaces[e]=true;g->createdSpaceCount++;*out=(XrSpace)(3+e);}return r;
    }
    static XrResult XRAPI_PTR destroySpace(XrSpace space){int e=space==(XrSpace)3?0:space==(XrSpace)4?1:-1;if(e<0||!g->liveSpaces[e])g->invalid=true;else g->liveSpaces[e]=false;g->destroyedSpaceCount++;g->destroyedSpaceOrder.push_back(space);return g->called("destroySpace");}
    static XrResult XRAPI_PTR locateSpace(XrSpace space,XrSpace base,XrTime time,XrSpaceLocation*out){
      ++g->headLocates;g->headTime=time;
      if(!g->frame||space!=(XrSpace)4||base!=(XrSpace)3||!g->liveSpaces[0]||!g->liveSpaces[1]||time!=g->predicted||out->type!=XR_TYPE_SPACE_LOCATION)g->invalid=true;
      out->locationFlags=g->headFlags;out->pose=g->headPose;out->pose.position.x+=g->poseOffset;
      if(g->badHead==1)out->pose.orientation.x=std::numeric_limits<float>::quiet_NaN();
      if(g->badHead==2)out->pose.orientation={0,0,0,0};
      if(g->badHead==3)out->pose.position.z=std::numeric_limits<float>::infinity();
      return g->called("locateSpace");
    }
    static XrResult XRAPI_PTR enumerateFormats(XrSession,std::uint32_t cap,std::uint32_t *n,std::int64_t *out){*n=g->formats?static_cast<std::uint32_t>(g->availableFormats.size()):1;if(cap){if(g->formats)std::copy(g->availableFormats.begin(),g->availableFormats.end(),out);else out[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;}return g->called("formats");}
    static XrResult XRAPI_PTR createSwapchain(XrSession,const XrSwapchainCreateInfo *in,XrSwapchain *out){int e=g->chainCount++;XrResult r=g->called("createSwapchain",e);if(XR_FAILED(r))return r;if(e>1)return XR_ERROR_LIMIT_REACHED;if(in->sampleCount!=1||in->arraySize!=1||in->faceCount!=1||!(in->usageFlags&XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT))g->invalid=true;g->widths[e]=in->width;g->heights[e]=in->height;D3D11_TEXTURE2D_DESC td{};td.Width=in->width;td.Height=in->height;td.MipLevels=td.ArraySize=1;td.Format=(DXGI_FORMAT)in->format;td.SampleDesc.Count=1;td.BindFlags=D3D11_BIND_RENDER_TARGET;HRESULT hr=g->device->CreateTexture2D(&td,nullptr,&g->textures[e]);if(FAILED(hr))return XR_ERROR_OUT_OF_MEMORY;*out=(XrSwapchain)(100+e);return r;}
    static XrResult XRAPI_PTR destroySwapchain(XrSwapchain c){int e=eye(c);if(g->textures[e]){g->textures[e]->Release();g->textures[e]=nullptr;}++g->destroyedChains;g->acquired[e]=g->waited[e]=false;return g->called("destroySwapchain",e);}
    static XrResult XRAPI_PTR images(XrSwapchain c,std::uint32_t cap,std::uint32_t *n,XrSwapchainImageBaseHeader *out){int e=eye(c);*n=1;XrResult r=g->called("images",e);if(XR_SUCCEEDED(r)&&cap)((XrSwapchainImageD3D11KHR*)out)[0].texture=g->textures[e];return r;}
    static XrResult XRAPI_PTR poll(XrInstance,XrEventDataBuffer *out){XrResult r=g->called("poll");if(XR_FAILED(r))return r;if(g->instanceLoss){g->instanceLoss=false;auto *p=(XrEventDataInstanceLossPending*)out;*p={XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING};return XR_SUCCESS;}if(!g->referenceChanges.empty()){*(XrEventDataReferenceSpaceChangePending*)out=g->referenceChanges.front();g->referenceChanges.pop_front();return XR_SUCCESS;}if(g->events.empty())return XR_EVENT_UNAVAILABLE;auto *p=(XrEventDataSessionStateChanged*)out;*p={XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED};p->session=(XrSession)2;p->state=g->events.front();g->events.pop_front();return XR_SUCCESS;}
    static XrResult XRAPI_PTR beginSession(XrSession,const XrSessionBeginInfo *in){if(g->running||in->primaryViewConfigurationType!=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO)g->invalid=true;XrResult r=g->called("beginSession");if(XR_SUCCEEDED(r))g->running=true;return r;}
    static XrResult XRAPI_PTR endSession(XrSession){if(g->frame||!g->running)g->invalid=true;++g->endSessions;g->running=false;return g->called("endSession");}
    static XrResult XRAPI_PTR waitFrame(XrSession,const XrFrameWaitInfo*,XrFrameState *out){if(!g->running||g->frame)g->invalid=true;++g->waitFrames;out->predictedDisplayTime=g->predicted;out->predictedDisplayPeriod=11111111;out->shouldRender=g->shouldRender;while(!g->waitChanges.empty()){g->referenceChanges.push_back(g->waitChanges.front());g->waitChanges.pop_front();}return g->called("waitFrame");}
    static XrResult XRAPI_PTR beginFrame(XrSession,const XrFrameBeginInfo*){if(g->frame)g->invalid=true;++g->beginFrames;XrResult r=g->called("beginFrame");if(XR_SUCCEEDED(r))g->frame=true;return r;}
    static XrResult XRAPI_PTR locate(XrSession,const XrViewLocateInfo *in,XrViewState *vs,std::uint32_t cap,std::uint32_t *n,XrView *out){++g->locates;g->eyeTime=in->displayTime;if(!g->frame||in->displayTime!=g->predicted||in->space!=(XrSpace)3||cap!=2)g->invalid=true;*n=2;vs->viewStateFlags=g->tracking?XR_VIEW_STATE_ORIENTATION_VALID_BIT|XR_VIEW_STATE_POSITION_VALID_BIT:0;for(int e=0;e<2;++e){out[e].pose.orientation={0,0,0,1};out[e].pose.position={g->poseOffset+(e?0.032f:-0.032f),1.6f,0};out[e].fov={-.8f,.9f,.7f,-.75f};}if(g->badView==1)out[1].pose.position.x=std::numeric_limits<float>::quiet_NaN();if(g->badView==2)out[0].fov.angleLeft=2;if(g->badView==3)out[0].pose.orientation={0,0,0,0};return g->called("locateViews");}
    static XrResult XRAPI_PTR acquire(XrSwapchain c,const XrSwapchainImageAcquireInfo*,std::uint32_t *i){int e=eye(c);if(!g->frame||g->acquired[e])g->invalid=true;++g->acquires[e];XrResult r=g->called("acquire",e);if(XR_SUCCEEDED(r)){g->acquired[e]=true;*i=0;}return r;}
    static XrResult XRAPI_PTR waitImage(XrSwapchain c,const XrSwapchainImageWaitInfo*){int e=eye(c);if(!g->acquired[e]||g->waited[e])g->invalid=true;++g->waits[e];XrResult r=g->called("waitImage",e);if(XR_SUCCEEDED(r)&&r!=XR_TIMEOUT_EXPIRED)g->waited[e]=true;return r;}
    static XrResult XRAPI_PTR release(XrSwapchain c,const XrSwapchainImageReleaseInfo*){int e=eye(c);if(!g->acquired[e]||!g->waited[e])g->invalid=true;++g->releases[e];XrResult r=g->called("release",e);if(XR_SUCCEEDED(r))g->acquired[e]=g->waited[e]=false;return r;}
    static XrResult XRAPI_PTR endFrame(XrSession,const XrFrameEndInfo *in){if(g->callerFrame)g->observedBeforeRetire=*g->callerFrame;if(!g->frame||in->displayTime!=g->predicted)g->invalid=true;++g->endFrames;g->frame=false;g->lastLayers=in->layerCount;if(in->layerCount){auto *p=(const XrCompositionLayerProjection*)in->layers[0];if(in->layerCount!=1||p->viewCount!=2||p->space!=(XrSpace)3||g->acquired[0]||g->acquired[1])g->invalid=true;for(int e=0;e<2;++e){if(p->views[e].subImage.swapchain!=(XrSwapchain)(100+e)||p->views[e].subImage.imageRect.extent.width!=(int)g->widths[e])g->invalid=true;g->submittedX[e]=p->views[e].pose.position.x;}}return g->called("endFrame");}
    static XrResult XRAPI_PTR getProc(XrInstance,const char *name,PFN_xrVoidFunction *out){if(g->missing==name)return XR_ERROR_FUNCTION_UNSUPPORTED;
#define MAP(n,f) if(!std::strcmp(name,#n)){*out=reinterpret_cast<PFN_xrVoidFunction>(f);return XR_SUCCESS;}
        MAP(xrEnumerateInstanceExtensionProperties,enumerateExtensions);MAP(xrCreateInstance,createInstance);MAP(xrDestroyInstance,destroyInstance);MAP(xrGetSystem,getSystem);MAP(xrGetD3D11GraphicsRequirementsKHR,graphics);MAP(xrEnumerateViewConfigurationViews,configurations);MAP(xrEnumerateEnvironmentBlendModes,blendModes);MAP(xrCreateSession,createSession);MAP(xrDestroySession,destroySession);MAP(xrCreateReferenceSpace,createSpace);MAP(xrDestroySpace,destroySpace);MAP(xrLocateSpace,locateSpace);MAP(xrEnumerateSwapchainFormats,enumerateFormats);MAP(xrCreateSwapchain,createSwapchain);MAP(xrDestroySwapchain,destroySwapchain);MAP(xrEnumerateSwapchainImages,images);MAP(xrPollEvent,poll);MAP(xrBeginSession,beginSession);MAP(xrEndSession,endSession);MAP(xrWaitFrame,waitFrame);MAP(xrBeginFrame,beginFrame);MAP(xrLocateViews,locate);MAP(xrAcquireSwapchainImage,acquire);MAP(xrWaitSwapchainImage,waitImage);MAP(xrReleaseSwapchainImage,release);MAP(xrEndFrame,endFrame);
#undef MAP
        return XR_ERROR_FUNCTION_UNSUPPORTED;
    }
    void ready(){events.push_back(XR_SESSION_STATE_READY);}
    void change(XrTime time,XrSession session=(XrSession)2,XrReferenceSpaceType type=XR_REFERENCE_SPACE_TYPE_LOCAL,bool duringWait=false){
      XrEventDataReferenceSpaceChangePending e{XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING};e.session=session;e.referenceSpaceType=type;e.changeTime=time;
      (duringWait?waitChanges:referenceChanges).push_back(e);
    }
};
static bool setup(Mock &m,XrD3D11Bridge &b,ID3D11Device *d){DeviceRequirements r;return b.prepare("offline mock",r)==XR_SUCCESS&&b.attach(d)==XR_SUCCESS&&(m.ready(),b.pollEvents()==XR_SUCCESS);}
static bool encodedCopyPreservesBits(ID3D11Device *device,const EyeImage &eye){
    D3D11_TEXTURE2D_DESC d{};eye.texture->GetDesc(&d);d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    std::vector<std::uint32_t> pixels(d.Width*d.Height,0xff203040);D3D11_SUBRESOURCE_DATA data{};data.pSysMem=pixels.data();data.SysMemPitch=d.Width*4;
    ID3D11Texture2D *source=nullptr,*readback=nullptr;ID3D11DeviceContext *context=nullptr;device->GetImmediateContext(&context);
    bool ok=SUCCEEDED(device->CreateTexture2D(&d,&data,&source));
    if(ok){d.Format=(DXGI_FORMAT)eye.format;d.BindFlags=0;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;ok=SUCCEEDED(device->CreateTexture2D(&d,nullptr,&readback));}
    if(ok){context->CopyResource(eye.texture,source);context->CopyResource(readback,eye.texture);D3D11_MAPPED_SUBRESOURCE mapped{};ok=SUCCEEDED(context->Map(readback,0,D3D11_MAP_READ,0,&mapped));if(ok){ok=*(const std::uint32_t*)mapped.pData==pixels[0];context->Unmap(readback,0);}}
    if(readback)readback->Release();if(source)source->Release();context->Release();return ok;
}
int main(){
    {XrD3D11Bridge b;DeviceRequirements r;check(b.prepare("offline missing loader",r,"NFS5_test_missing_xr_loader_20261020.dll")==XR_ERROR_INITIALIZATION_FAILED&&!b.running(),"missing explicit loader fails closed without starting a runtime");}
    ID3D11Device *device=nullptr;D3D_FEATURE_LEVEL level{};HRESULT hr=D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&device,&level,nullptr);
    check(SUCCEEDED(hr)&&device,"real D3D11 hardware device for adapter and texture tests");if(!device)return 2;
    IDXGIDevice *dxgi=nullptr;IDXGIAdapter *adapter=nullptr;DXGI_ADAPTER_DESC desc{};device->QueryInterface(__uuidof(IDXGIDevice),(void**)&dxgi);dxgi->GetAdapter(&adapter);adapter->GetDesc(&desc);adapter->Release();dxgi->Release();LUID luid=desc.AdapterLuid;
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);DeviceRequirements r;check(b.attach(device)==XR_ERROR_CALL_ORDER_INVALID,"attach prohibited before requirements");check(b.prepare("NFS5",r)==XR_SUCCESS&&m.requirements&&!m.session&&r.adapterLuid.LowPart==luid.LowPart,"runtime requirements obtained before session/device attachment");check(b.attach(device)==XR_SUCCESS&&m.widths[0]==100&&m.widths[1]==120&&m.heights[0]==80&&m.heights[1]==90,"independent recommended-size single-sample eye swapchains");Frame f;check(b.beginFrame(f)==XR_ERROR_SESSION_NOT_RUNNING&&m.waitFrames==0,"no frame before READY");m.ready();check(b.beginFrame(f)==XR_SUCCESS&&f.shouldRender&&f.eyes[0].texture!=f.eyes[1].texture,"READY begins session and acquires both real GPU textures");check(f.eyes[0].width==100&&f.eyes[1].width==120&&f.eyes[0].format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,"frame exports actual textures sizes and format");std::uint64_t token=f.token;check(b.beginFrame(f)==XR_ERROR_CALL_ORDER_INVALID&&f.token==token,"duplicate begin preserves original active frame token");Frame wrong=f;wrong.token++;check(b.endFrame(wrong,true)==XR_ERROR_CALL_ORDER_INVALID&&b.frameActive(),"stale frame token cannot release current images");m.poseOffset=10;check(b.endFrame(f,true)==XR_SUCCESS&&m.lastLayers==1&&m.locates==1&&m.submittedX[0]<0&&m.submittedX[1]>0,"one predicted-time pose snapshot retained through submission");check(m.releases[0]==1&&m.releases[1]==1&&!m.invalid,"both eyes released once before projection submission");check(b.endFrame(f,true)==XR_ERROR_CALL_ORDER_INVALID&&m.endFrames==1,"duplicate end never reaches runtime");b.shutdown();check(m.destroyedChains==2&&m.destroyedSessions==1&&m.destroyedInstances==1&&!m.invalid,"complete shutdown owns only bridge resources");}
    {Mock m(device,luid);m.extension=false;XrD3D11Bridge b(Mock::getProc);DeviceRequirements r;check(b.prepare("x",r)==XR_ERROR_EXTENSION_NOT_PRESENT&&!m.session,"missing D3D11 extension fails before instance/session use");}
    {Mock m(device,luid);m.missing="xrAcquireSwapchainImage";XrD3D11Bridge b(Mock::getProc);DeviceRequirements r;check(b.prepare("x",r)==XR_ERROR_FUNCTION_UNSUPPORTED&&m.destroyedInstances==1,"missing entry point unwinds instance");}
    {Mock m(device,luid);m.configCount=1;XrD3D11Bridge b(Mock::getProc);DeviceRequirements r;check(b.prepare("x",r)==XR_ERROR_VIEW_CONFIGURATION_TYPE_UNSUPPORTED&&m.destroyedInstances==1,"non-stereo view configuration rejected");}
    {Mock m(device,luid);m.opaque=false;XrD3D11Bridge b(Mock::getProc);DeviceRequirements r;check(b.prepare("x",r)==XR_ERROR_ENVIRONMENT_BLEND_MODE_UNSUPPORTED,"non-opaque runtime rejected explicitly");}
    {Mock m(device,luid);m.luid.LowPart^=1;XrD3D11Bridge b(Mock::getProc);DeviceRequirements r;b.prepare("x",r);check(b.attach(device)==XR_ERROR_GRAPHICS_DEVICE_INVALID&&!m.session,"wrong physical adapter rejected before xrCreateSession");}
    {Mock m(device,luid);m.minimum=(D3D_FEATURE_LEVEL)0xffff;XrD3D11Bridge b(Mock::getProc);DeviceRequirements r;b.prepare("x",r);check(b.attach(device)==XR_ERROR_GRAPHICS_DEVICE_INVALID&&!m.session,"insufficient feature level rejected before xrCreateSession");}
    for(const char *failure:{"createSpace","formats","createSwapchain","images"}){Mock m(device,luid);m.failName=failure;m.failEye=std::strcmp(failure,"createSwapchain")==0?1:-1;XrD3D11Bridge b(Mock::getProc);DeviceRequirements r;b.prepare("x",r);check(XR_FAILED(b.attach(device))&&m.destroyedSessions==1&&!b.running(),(std::string("attach failure cleanup: ")+failure).c_str());}
    {Mock m(device,luid);m.formats=false;XrD3D11Bridge b(Mock::getProc);DeviceRequirements r;b.prepare("x",r);check(b.attach(device)==XR_ERROR_SWAPCHAIN_FORMAT_UNSUPPORTED&&m.destroyedSessions==1,"unsupported swapchain format fails and cleans session");}
    {Mock m(device,luid);m.availableFormats={DXGI_FORMAT_B8G8R8A8_UNORM_SRGB,DXGI_FORMAT_B8G8R8A8_UNORM};XrD3D11Bridge b(Mock::getProc);setup(m,b,device);Frame f;check(b.beginFrame(f)==XR_SUCCESS&&f.eyes[0].format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB,"BGRA SRGB selected when RGBA SRGB unavailable");b.endFrame(f,false);}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);Frame f;b.beginFrame(f);check(encodedCopyPreservesBits(device,f.eyes[0]),"real GPU UNORM-to-SRGB CopyResource preserves encoded RGBA bits");b.endFrame(f,false);}
    {Mock m(device,luid);m.availableFormats={DXGI_FORMAT_B8G8R8A8_UNORM};XrD3D11Bridge b(Mock::getProc);setup(m,b,device);Frame f;check(b.beginFrame(f)==XR_SUCCESS&&f.eyes[0].format==DXGI_FORMAT_B8G8R8A8_UNORM,"UNORM-only fallback exposed for explicit caller linearization");b.endFrame(f,false);}
    {Mock m(device,luid);m.availableFormats={DXGI_FORMAT_R8G8B8A8_UNORM};XrD3D11Bridge b(Mock::getProc);DeviceRequirements r;b.prepare("x",r,nullptr,SwapchainColorPolicy::RequireSrgb);check(b.attach(device)==XR_ERROR_SWAPCHAIN_FORMAT_UNSUPPORTED&&m.chainCount==0&&m.destroyedSessions==1,"RequireSrgb rejects UNORM before allocating swapchains");}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);DeviceRequirements r;b.prepare("x",r,nullptr,SwapchainColorPolicy::LinearUnorm);b.attach(device);m.ready();Frame f;check(b.beginFrame(f)==XR_SUCCESS&&f.eyes[0].format==DXGI_FORMAT_R8G8B8A8_UNORM,"explicit LinearUnorm policy selects UNORM even with SRGB available");b.endFrame(f,false);}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);check(setup(m,b,device),"shouldRender=false fixture");m.shouldRender=false;Frame f;check(b.beginFrame(f)==XR_SUCCESS&&!f.shouldRender&&f.token,"non-rendering frame still has paired token");check(b.endFrame(f,true)==XR_SUCCESS&&m.lastLayers==0&&m.locates==0&&m.acquires[0]==0&&m.acquires[1]==0&&!m.invalid,"non-rendering frame skips locate/acquire and submits zero layers");}
    for(const char *failure:{"waitFrame","beginFrame","locateViews"}){Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);m.failName=failure;Frame f;check(XR_FAILED(b.beginFrame(f))&&!f.token&&b.restartRequired(),(std::string("frame failure poisons session: ")+failure).c_str());int expected=std::strcmp(failure,"locateViews")==0?1:0;check(m.endFrames==expected&&!m.invalid,(std::string("correct frame pairing after ")+failure).c_str());}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);m.tracking=false;Frame f;check(b.beginFrame(f)==XR_ERROR_POSE_INVALID&&m.endFrames==1&&m.lastLayers==0&&!b.restartRequired(),"invalid tracking aborts cleanly without poisoning session");m.tracking=true;check(b.beginFrame(f)==XR_SUCCESS&&b.endFrame(f,true)==XR_SUCCESS&&!m.invalid,"tracking recovers on next frame");}
    for(int bad=1;bad<=3;++bad){Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);m.badView=bad;Frame f;check(b.beginFrame(f)==XR_ERROR_POSE_INVALID&&m.acquires[0]==0&&m.lastLayers==0&&!m.invalid,(std::string("invalid finite/pose/FOV payload skipped: ")+std::to_string(bad)).c_str());}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);m.failName="beginFrame";m.failCode=XR_FRAME_DISCARDED;Frame f;check(b.beginFrame(f)==XR_SUCCESS&&b.endFrame(f,true)==XR_SUCCESS&&m.endFrames==1&&!m.invalid,"XR_FRAME_DISCARDED is a successful begin requiring one end");}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);m.failName="waitFrame";m.failCode=XR_SESSION_LOSS_PENDING;Frame f;check(b.beginFrame(f)==XR_SUCCESS&&!f.shouldRender&&b.endFrame(f,true)==XR_SUCCESS&&m.lastLayers==0&&m.locates==0&&b.restartRequired()&&!m.invalid,"positive session-loss status still balances begun frame without images");}
    for(const char *failure:{"acquire","waitImage"})for(int eye=0;eye<2;++eye){Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);m.failName=failure;m.failEye=eye;Frame f;check(XR_FAILED(b.beginFrame(f))&&!f.token&&m.endFrames==1&&m.lastLayers==0&&!m.invalid,(std::string("partial eye failure balances frame: ")+failure+std::to_string(eye)).c_str());check(!m.acquired[0]&&!m.acquired[1]&&b.restartRequired(),"successful waits released; no partial stereo submission");}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);m.failName="waitImage";m.failEye=1;m.failCode=XR_TIMEOUT_EXPIRED;Frame f;check(b.beginFrame(f)==XR_ERROR_RUNTIME_FAILURE&&m.waits[1]==2&&m.releases[1]==1&&!m.invalid,"timeout retried for cleanup and never treated as ready image");}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);m.failName="waitImage";m.failEye=1;m.failTimes=-1;Frame f;check(XR_FAILED(b.beginFrame(f))&&m.releases[0]==1&&m.releases[1]==0&&m.lastLayers==0&&!m.invalid,"persistent wait error never illegally releases unwaited image");check(b.beginFrame(f)==XR_ERROR_SESSION_LOST&&m.beginFrames==1,"poisoned session cannot acquire next frame");b.shutdown();check(m.destroyedChains==2&&m.destroyedSessions==1&&!m.invalid,"poisoned session destruction disposes outstanding ownership");}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);Frame f;b.beginFrame(f);m.failName="release";m.failEye=0;check(XR_FAILED(b.endFrame(f,true))&&m.releases[1]==1&&m.lastLayers==0&&b.restartRequired()&&!m.invalid,"one-eye release failure still releases other eye and submits no layer");}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);Frame f;b.beginFrame(f);m.failName="endFrame";check(XR_FAILED(b.endFrame(f,true))&&!b.frameActive()&&b.restartRequired(),"end-frame failure retires token and requires restart");b.shutdown();check(m.endFrames==1&&!m.invalid,"shutdown never repeats failed end-frame call");}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);Frame f;b.beginFrame(f);m.events.push_back(XR_SESSION_STATE_STOPPING);b.pollEvents();check(m.endSessions==0&&b.frameActive(),"STOPPING defers end-session while frame active");check(b.endFrame(f,true)==XR_SUCCESS&&m.lastLayers==0&&m.endSessions==1&&!b.running()&&!m.invalid,"STOPPING drains image/frame before ending session");m.ready();check(b.pollEvents()==XR_SUCCESS&&b.running(),"READY can restart stopped session");}
    for(bool instanceLoss:{false,true}){Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);Frame f;b.beginFrame(f);if(instanceLoss)m.instanceLoss=true;else m.events.push_back(XR_SESSION_STATE_LOSS_PENDING);b.pollEvents();b.endFrame(f,true);check(b.restartRequired()&&m.lastLayers==0&&!m.invalid,instanceLoss?"instance loss suppresses layers and requires restart":"session loss suppresses layers and requires restart");}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);Frame f;b.beginFrame(f);b.shutdown();check(m.endFrames==1&&m.lastLayers==0&&m.releases[0]==1&&m.releases[1]==1&&m.destroyedInstances==1&&!m.invalid,"active-frame shutdown releases images then ends frame before resources");DeviceRequirements r;check(b.prepare("restart",r)==XR_SUCCESS,"explicit prepare works after shutdown");}
    const int legacyChecks=checks;check(legacyChecks==68,"all 68 legacy checks retained before VIEW/space-generation additions");
    {Mock m(device,luid);m.missing="xrLocateSpace";XrD3D11Bridge b(Mock::getProc);DeviceRequirements r;
      check(b.prepare("missing head locator",r)==XR_ERROR_FUNCTION_UNSUPPORTED&&m.destroyedInstances==1&&!m.session,"missing xrLocateSpace unwinds instance before session");}
    {Mock m(device,luid);m.failName="createSpace";m.failEye=1;XrD3D11Bridge b(Mock::getProc);DeviceRequirements r;b.prepare("view fail",r);
      check(XR_FAILED(b.attach(device))&&m.createdSpaceCount==1&&m.destroyedSpaceCount==1&&m.destroyedSessions==1&&m.chainCount==0&&!m.invalid,"VIEW creation failure destroys already-created LOCAL and session exactly once");}
    {Mock m(device,luid);m.failName="formats";XrD3D11Bridge b(Mock::getProc);DeviceRequirements r;b.prepare("later attach fail",r);b.attach(device);
      check(m.createdSpaceCount==2&&m.destroyedSpaceCount==2&&m.destroyedSpaceOrder==std::vector<XrSpace>{(XrSpace)4,(XrSpace)3}&&m.destroyedSessions==1&&!m.invalid,"later attach failure destroys VIEW then LOCAL before session");}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);Frame f;b.beginFrame(f);
      check(f.spaceGeneration==1&&m.createdSpaceCount==2&&m.headLocates==1&&f.headLocationFlags==m.headFlags&&!m.invalid,"frame carries initial LOCAL epoch and real VIEW location flags");
      check(m.headTime==f.predictedDisplayTime&&m.eyeTime==f.predictedDisplayTime&&std::abs(f.headPose.position.x-.007f)<1e-6f&&std::abs(f.headPose.position.y-1.63f)<1e-6f,"VIEW head pose uses exact same predicted time and is not an average of eyes");
      m.headPose.position.x=42;check(std::abs(f.headPose.position.x-.007f)<1e-6f&&m.headLocates==1,"returned head snapshot remains immutable during rendering");b.endFrame(f,false);b.shutdown();
      check(m.destroyedSpaceCount==2&&!m.invalid,"normal shutdown destroys both reference spaces once");}
    for(int bad=1;bad<=3;bad++){Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);m.badHead=bad;Frame f;
      check(b.beginFrame(f)==XR_ERROR_POSE_INVALID&&!f.token&&!f.headLocationFlags&&!f.spaceGeneration&&m.endFrames==1&&m.lastLayers==0&&m.acquires[0]==0&&!b.restartRequired()&&!m.invalid,(std::string("invalid head payload aborts empty before images: ")+std::to_string(bad)).c_str());
      m.badHead=0;check(b.beginFrame(f)==XR_SUCCESS&&f.shouldRender&&b.endFrame(f,false)==XR_SUCCESS&&!m.invalid,"head payload can recover next frame without old pose reuse");}
    for(XrSpaceLocationFlags flags:{XrSpaceLocationFlags(0),XrSpaceLocationFlags(XR_SPACE_LOCATION_ORIENTATION_VALID_BIT),XrSpaceLocationFlags(XR_SPACE_LOCATION_POSITION_VALID_BIT)}){
      Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);m.headFlags=flags;Frame f;
      check(b.beginFrame(f)==XR_ERROR_POSE_INVALID&&!f.token&&!f.headLocationFlags&&m.acquires[0]==0&&m.lastLayers==0&&!m.invalid,"both VIEW position/orientation valid bits required before acquiring eyes");}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);m.headFlags=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT|XR_SPACE_LOCATION_POSITION_VALID_BIT;Frame f;
      check(b.beginFrame(f)==XR_SUCCESS&&f.headLocationFlags==m.headFlags&&b.endFrame(f,false)==XR_SUCCESS&&!m.invalid,"valid-but-inferred VIEW pose preserves raw flags for caller policy");}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);m.failName="locateSpace";Frame f;
      check(XR_FAILED(b.beginFrame(f))&&!f.token&&m.endFrames==1&&m.lastLayers==0&&m.acquires[0]==0&&b.restartRequired()&&!m.invalid,"VIEW locator runtime failure balances begun frame and requests restart");}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);m.failName="locateSpace";m.failCode=XR_SESSION_LOSS_PENDING;Frame f;
      check(b.beginFrame(f)==XR_ERROR_SESSION_LOST&&!f.token&&m.endFrames==1&&m.lastLayers==0&&m.acquires[0]==0&&b.restartRequired()&&!m.invalid,"positive VIEW session-loss status never acquires or submits stale eyes");}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);const auto first=m.predicted;m.change(first+30);m.change(first+10);Frame f;b.beginFrame(f);auto epoch=f.spaceGeneration;b.endFrame(f,false);
      check(epoch==1,"future LOCAL events do not advance epoch at receipt");m.predicted=first+10;b.beginFrame(f);
      check(f.spaceGeneration==epoch+1&&m.headTime==m.predicted&&m.eyeTime==m.predicted,"out-of-order queued event takes effect exactly at earlier changeTime");b.endFrame(f,false);
      m.predicted=first+30;b.beginFrame(f);check(f.spaceGeneration==epoch+2,"later queued event applies only when its timestamp is reached");b.endFrame(f,false);
      b.beginFrame(f);check(f.spaceGeneration==epoch+2&&!m.invalid,"consumed events cannot increment epoch again at identical predicted time");b.endFrame(f,false);}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);m.change(m.predicted,(XrSession)42);m.change(m.predicted,(XrSession)2,XR_REFERENCE_SPACE_TYPE_STAGE);m.change(m.predicted,(XrSession)2,XR_REFERENCE_SPACE_TYPE_VIEW);Frame f;b.beginFrame(f);
      check(f.spaceGeneration==1&&f.shouldRender&&!m.invalid,"events for another session or non-LOCAL spaces leave LOCAL epoch unchanged");b.endFrame(f,false);}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);m.change(m.predicted,(XrSession)2,XR_REFERENCE_SPACE_TYPE_LOCAL,true);Frame f;
      check(b.beginFrame(f)==XR_SUCCESS&&f.spaceGeneration==2&&m.headTime==m.predicted&&b.endFrame(f,true)==XR_SUCCESS&&m.lastLayers==1&&!m.invalid,"event delivered while WaitFrame blocks is drained before head and eyes locate");}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);Frame f;b.beginFrame(f);auto epoch=f.spaceGeneration;const Frame located=f;m.change(m.predicted);b.pollEvents();
      check(!std::memcmp(&f.headPose,&located.headPose,sizeof(f.headPose))&&!std::memcmp(f.views,located.views,sizeof(f.views))&&f.headLocationFlags==located.headLocationFlags&&m.headLocates==1&&m.locates==1,"late due event leaves handed-out head and eye pose bytes unchanged and does not relocalize");
      check(f.spaceGeneration==epoch&&b.endFrame(f,true)==XR_SUCCESS&&m.lastLayers==0&&!b.restartRequired(),"late due LOCAL event suppresses immutable active frame without rewriting its epoch");
      m.predicted++;b.beginFrame(f);check(f.spaceGeneration==epoch+1&&f.shouldRender&&!m.invalid,"late event advances epoch on next frame before pose reuse");b.endFrame(f,false);}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);Frame f;b.beginFrame(f);auto epoch=f.spaceGeneration;m.change(m.predicted+100);b.pollEvents();
      check(b.endFrame(f,true)==XR_SUCCESS&&m.lastLayers==1&&!m.invalid,"future LOCAL notification does not discard an unaffected active frame");
      b.beginFrame(f);check(f.spaceGeneration==epoch,"unreached future event stays queued across frames");b.endFrame(f,false);}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);m.shouldRender=false;m.change(m.predicted);Frame f;b.beginFrame(f);
      check(f.spaceGeneration==2&&f.token&&!f.shouldRender&&!f.headLocationFlags&&m.headLocates==0&&b.endFrame(f,false)==XR_SUCCESS&&!m.invalid,"non-rendering frame advances due epoch without fabricating a head pose");}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);for(int n=0;n<33;n++)m.change(m.predicted+100+n);Frame f;
      check(b.beginFrame(f)==XR_ERROR_LIMIT_REACHED&&!f.token&&m.waitFrames==0&&b.restartRequired()&&!m.invalid,"33 pending LOCAL events overflow bounded queue and fail closed before WaitFrame");}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);for(int n=0;n<64;n++)m.change(m.predicted,(XrSession)42);Frame f;
      check(b.beginFrame(f)==XR_ERROR_LIMIT_REACHED&&!f.token&&m.waitFrames==0&&b.restartRequired()&&!m.invalid,"event-drain work-budget exhaustion cannot silently start a frame with unknown epoch");}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);Frame f;b.beginFrame(f);b.endFrame(f,false);m.predicted--;
      check(b.beginFrame(f)==XR_ERROR_TIME_INVALID&&!f.token&&m.endFrames==2&&m.lastLayers==0&&b.restartRequired()&&!m.invalid,"regressing predicted time fails closed instead of rolling an epoch backward");}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);Frame f;b.beginFrame(f);auto epoch=f.spaceGeneration;b.endFrame(f,false);b.shutdown();m.chainCount=0;setup(m,b,device);b.beginFrame(f);
      check(f.spaceGeneration==epoch+1&&m.createdSpaceCount==4&&m.destroyedSpaceCount==2&&!m.invalid,"new LOCAL after explicit shutdown uses a new monotonic epoch");b.endFrame(f,false);}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);Frame f;b.beginFrame(f);auto epoch=f.spaceGeneration;
      auto seated=[](const XrPosef&p){return vr_dx11::pose::Pose{{p.orientation.x,p.orientation.y,p.orientation.z,p.orientation.w},{p.position.x,p.position.y,p.position.z}};};
      vr_dx11::pose::SeatedAnchor anchor;check(anchor.recenter(seated(f.headPose),true,true),"seated recenter consumes actual located VIEW pose");b.endFrame(f,false);
      m.change(++m.predicted);b.beginFrame(f);if(f.spaceGeneration!=epoch)anchor.invalidate();
      check(f.spaceGeneration==epoch+1&&!anchor.valid()&&anchor.recenter(seated(f.headPose),true,true),"caller epoch comparison invalidates old seated anchor before explicit recenter");b.endFrame(f,false);}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);Frame f;b.beginFrame(f);const Frame located=f;m.callerFrame=&f;m.change(m.predicted);bool submitted=true;
      check(b.endFrame(f,true,&submitted)==XR_SUCCESS&&!submitted&&m.lastLayers==0&&m.endFrames==1&&m.releases[0]==1&&m.releases[1]==1&&!m.invalid,"endFrame drains late due change without caller polling and retires both images empty");
      check(!std::memcmp(&m.observedBeforeRetire.headPose,&located.headPose,sizeof(located.headPose))&&!std::memcmp(m.observedBeforeRetire.views,located.views,sizeof(located.views))&&m.observedBeforeRetire.spaceGeneration==located.spaceGeneration&&m.headLocates==1&&m.locates==1,"end-only late event keeps exact head eye poses and epoch until normal frame reset");
      m.predicted++;b.beginFrame(f);check(f.spaceGeneration==located.spaceGeneration+1&&!m.invalid,"end-only late event advances next-frame epoch before locations");b.endFrame(f,false);}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);Frame f;b.beginFrame(f);m.change(m.predicted+100);bool submitted=false;
      check(b.endFrame(f,true,&submitted)==XR_SUCCESS&&submitted&&m.lastLayers==1&&!m.invalid,"end-only future event preserves actual unaffected projection submission");}
    for(auto state:{XR_SESSION_STATE_STOPPING,XR_SESSION_STATE_LOSS_PENDING}){Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);Frame f;b.beginFrame(f);m.events.push_back(state);bool submitted=true;
      check(b.endFrame(f,true,&submitted)==XR_SUCCESS&&!submitted&&m.lastLayers==0&&m.endFrames==1&&m.releases[0]==1&&m.releases[1]==1&&!m.invalid,state==XR_SESSION_STATE_STOPPING?"end-only STOPPING submits empty then ends session":"end-only LOSS_PENDING submits empty and requires restart");
      check(state==XR_SESSION_STATE_STOPPING?(m.endSessions==1&&!b.running()):b.restartRequired(),"end-only session event preserves stop/restart ownership contract");}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);Frame f;b.beginFrame(f);m.instanceLoss=true;bool submitted=true;
      check(b.endFrame(f,true,&submitted)==XR_SUCCESS&&!submitted&&m.lastLayers==0&&m.endFrames==1&&b.restartRequired()&&!m.invalid,"end-only instance loss retires frame empty");}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);Frame f;b.beginFrame(f);m.failName="poll";bool submitted=true;
      check(b.endFrame(f,true,&submitted)==XR_ERROR_RUNTIME_FAILURE&&!submitted&&!f.token&&m.lastLayers==0&&m.endFrames==1&&m.releases[0]==1&&m.releases[1]==1&&b.restartRequired()&&!m.invalid,"end-only poll failure still releases both images and pairs frame before returning original error");}
    {Mock m(device,luid);XrD3D11Bridge b(Mock::getProc);setup(m,b,device);Frame f;bool submitted=true;
      check(b.endFrame(f,true,&submitted)==XR_ERROR_CALL_ORDER_INVALID&&!submitted&&m.endFrames==0,"actual submission output fails closed for invalid token");b.beginFrame(f);m.failName="endFrame";submitted=true;
      check(XR_FAILED(b.endFrame(f,true,&submitted))&&!submitted&&m.lastLayers==1&&m.endFrames==1,"failed runtime EndFrame never reports accepted projection layer");}
    device->Release();std::printf("RESULT checks=%d failed=%d legacy=%d\n",checks,failed,legacyChecks);return failed?1:0;
}
