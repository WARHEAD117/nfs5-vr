// SPDX-License-Identifier: GPL-3.0-or-later
#include "xr/xr_d3d11_bridge.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <deque>
#include <algorithm>
#include <limits>
#include "head_pose/seated_pose.hpp"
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
    int lastLayers=-1,waits[3]{},releases[3]{},acquires[3]{};
    bool acquired[3]{},waited[3]{};
    std::uint32_t widths[3]{},heights[3]{};
    ID3D11Texture2D *textures[3]{};
    XrTime predicted=123456789;float poseOffset=0;float submittedX[2]{};
    // Controller input: paths are 1-based indices into `paths`, actions 1-based into actionNames.
    std::vector<std::string> paths,actionNames;int actionSets=0,suggestedProfiles=0,attaches=0,syncs=0;bool touchBound=false;
    float stickX=0,stickY=0,trigger=0;bool buttonA=false;bool aimSpaceLive=false;XrPosef aimPose{{0,0,0,1},{0,0,0}};int aimLocates=0;
    std::string missing,failName;int failEye=-1,failTimes=1;XrResult failCode=XR_ERROR_RUNTIME_FAILURE;
    std::vector<std::int64_t> availableFormats{DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_FORMAT_B8G8R8A8_UNORM_SRGB,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,DXGI_FORMAT_R8G8B8A8_UNORM};
    std::deque<XrSessionState> events;bool instanceLoss=false;
    std::vector<std::string> calls;
    bool liveSpaces[2]{};int createdSpaceCount=0,destroyedSpaceCount=0,headLocates=0,badHead=0;
    XrTime headTime=0,eyeTime=0;
    XrSpaceLocationFlags headFlags=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT|XR_SPACE_LOCATION_POSITION_VALID_BIT|XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT|XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
    XrPosef headPose{{0,0,0,1},{.007f,1.63f,.02f}},quadPose{};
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
    static XrResult XRAPI_PTR createSession(XrInstance,const XrSessionCreateInfo *in,XrSession *out){if(!g->requirements)g->invalid=true;auto *binding=(const XrGraphicsBindingD3D11KHR*)in->next;if(!binding||binding->type!=XR_TYPE_GRAPHICS_BINDING_D3D11_KHR||binding->device!=g->device)g->invalid=true;XrResult r=g->called("createSession");if(XR_SUCCEEDED(r)){*out=(XrSession)2;g->session=true;g->chainCount=0;g->createdSpaceCount=0;}return r;}
    static XrResult XRAPI_PTR destroySession(XrSession){if(g->frame||g->liveSpaces[0]||g->liveSpaces[1])g->invalid=true;++g->destroyedSessions;g->session=g->running=false;return g->called("destroySession");}
    static XrResult XRAPI_PTR createSpace(XrSession session,const XrReferenceSpaceCreateInfo *in,XrSpace *out){
      int e=in->referenceSpaceType==XR_REFERENCE_SPACE_TYPE_LOCAL?0:in->referenceSpaceType==XR_REFERENCE_SPACE_TYPE_VIEW?1:-1;
      const auto&p=in->poseInReferenceSpace;
      if(session!=(XrSession)2||e<0||p.orientation.w!=1||p.orientation.x||p.orientation.y||p.orientation.z||p.position.x||p.position.y||p.position.z)g->invalid=true;
      XrResult r=g->called("createSpace",e);if(XR_SUCCEEDED(r)&&e>=0){if(g->liveSpaces[e])g->invalid=true;g->liveSpaces[e]=true;g->createdSpaceCount++;*out=(XrSpace)(3+e);}return r;
    }
    static XrResult XRAPI_PTR destroySpace(XrSpace space){if(space==(XrSpace)900){if(!g->aimSpaceLive)g->invalid=true;g->aimSpaceLive=false;return XR_SUCCESS;}int e=space==(XrSpace)3?0:space==(XrSpace)4?1:-1;if(e<0||!g->liveSpaces[e])g->invalid=true;else g->liveSpaces[e]=false;g->destroyedSpaceCount++;g->destroyedSpaceOrder.push_back(space);return g->called("destroySpace");}
    static XrResult XRAPI_PTR createActionSpace(XrSession,const XrActionSpaceCreateInfo *in,XrSpace *out){if(actionName(in->action)!="right_aim"||g->aimSpaceLive)g->invalid=true;g->aimSpaceLive=true;*out=(XrSpace)900;return XR_SUCCESS;}
    static XrResult XRAPI_PTR locateSpace(XrSpace space,XrSpace base,XrTime time,XrSpaceLocation*out){
      if(space==(XrSpace)900){++g->aimLocates;if(!g->aimSpaceLive||base!=(XrSpace)3||time!=g->predicted)g->invalid=true;out->locationFlags=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT|XR_SPACE_LOCATION_POSITION_VALID_BIT;out->pose=g->aimPose;return XR_SUCCESS;}
      ++g->headLocates;g->headTime=time;
      if(!g->frame||space!=(XrSpace)4||base!=(XrSpace)3||!g->liveSpaces[0]||!g->liveSpaces[1]||time!=g->predicted||out->type!=XR_TYPE_SPACE_LOCATION)g->invalid=true;
      out->locationFlags=g->headFlags;out->pose=g->headPose;out->pose.position.x+=g->poseOffset;
      if(g->badHead==1)out->pose.orientation.x=std::numeric_limits<float>::quiet_NaN();
      if(g->badHead==2)out->pose.orientation={0,0,0,0};
      if(g->badHead==3)out->pose.position.z=std::numeric_limits<float>::infinity();
      return g->called("locateSpace");
    }
    static XrResult XRAPI_PTR enumerateFormats(XrSession,std::uint32_t cap,std::uint32_t *n,std::int64_t *out){*n=g->formats?static_cast<std::uint32_t>(g->availableFormats.size()):1;if(cap){if(g->formats)std::copy(g->availableFormats.begin(),g->availableFormats.end(),out);else out[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;}return g->called("formats");}
    static XrResult XRAPI_PTR createSwapchain(XrSession,const XrSwapchainCreateInfo *in,XrSwapchain *out){int e=g->chainCount++;XrResult r=g->called("createSwapchain",e);if(XR_FAILED(r))return r;if(e>2)return XR_ERROR_LIMIT_REACHED;if(in->sampleCount!=1||in->arraySize!=1||in->faceCount!=1||!(in->usageFlags&XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT))g->invalid=true;g->widths[e]=in->width;g->heights[e]=in->height;D3D11_TEXTURE2D_DESC td{};td.Width=in->width;td.Height=in->height;td.MipLevels=td.ArraySize=1;td.Format=(DXGI_FORMAT)in->format;td.SampleDesc.Count=1;td.BindFlags=D3D11_BIND_RENDER_TARGET;HRESULT hr=g->device->CreateTexture2D(&td,nullptr,&g->textures[e]);if(FAILED(hr))return XR_ERROR_OUT_OF_MEMORY;*out=(XrSwapchain)(100+e);return r;}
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
    static XrResult XRAPI_PTR endFrame(XrSession,const XrFrameEndInfo*in){if(!g->frame||in->displayTime!=g->predicted)g->invalid=true;++g->endFrames;g->frame=false;g->lastLayers=in->layerCount;for(int e=0;e<3;++e)if(g->acquired[e])g->invalid=true;for(unsigned l=0;l<in->layerCount;++l){const auto*base=in->layers[l];if(base->type==XR_TYPE_COMPOSITION_LAYER_PROJECTION){auto*p=(const XrCompositionLayerProjection*)base;if(p->viewCount!=2||p->space!=(XrSpace)3)g->invalid=true;for(int e=0;e<2;++e){if(p->views[e].subImage.swapchain!=(XrSwapchain)(100+e))g->invalid=true;g->submittedX[e]=p->views[e].pose.position.x;}}else if(base->type==XR_TYPE_COMPOSITION_LAYER_QUAD){auto*q=(const XrCompositionLayerQuad*)base;if(q->space!=(XrSpace)3||q->subImage.swapchain!=(XrSwapchain)102||!(q->layerFlags&XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT)||(q->layerFlags&XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT))g->invalid=true;g->quadPose=q->pose;}else g->invalid=true;}return g->called("endFrame");}
    static XrResult XRAPI_PTR stringToPath(XrInstance,const char *s,XrPath *out){for(std::size_t i=0;i<g->paths.size();++i)if(g->paths[i]==s){*out=XrPath(i+1);return XR_SUCCESS;}g->paths.push_back(s);*out=XrPath(g->paths.size());return XR_SUCCESS;}
    static XrResult XRAPI_PTR pathToString(XrInstance,XrPath path,std::uint32_t cap,std::uint32_t *n,char *buf){if(!path||path>g->paths.size())return XR_ERROR_PATH_INVALID;const auto &s=g->paths[path-1];*n=std::uint32_t(s.size()+1);if(cap&&buf){std::strncpy(buf,s.c_str(),cap-1);buf[cap-1]=0;}return XR_SUCCESS;}
    static XrResult XRAPI_PTR createActionSet(XrInstance,const XrActionSetCreateInfo*,XrActionSet *out){*out=(XrActionSet)(std::uintptr_t)(700+ ++g->actionSets);return XR_SUCCESS;}
    static XrResult XRAPI_PTR createAction(XrActionSet,const XrActionCreateInfo *in,XrAction *out){g->actionNames.push_back(in->actionName);*out=(XrAction)(std::uintptr_t)g->actionNames.size();return XR_SUCCESS;}
    static XrResult XRAPI_PTR suggest(XrInstance,const XrInteractionProfileSuggestedBinding *in){++g->suggestedProfiles;if(g->paths[in->interactionProfile-1]=="/interaction_profiles/oculus/touch_controller")g->touchBound=in->countSuggestedBindings==14;return XR_SUCCESS;}
    static XrResult XRAPI_PTR attachSets(XrSession,const XrSessionActionSetsAttachInfo *in){++g->attaches;return in->countActionSets==1?XR_SUCCESS:XR_ERROR_VALIDATION_FAILURE;}
    static XrResult XRAPI_PTR syncActions(XrSession,const XrActionsSyncInfo*){++g->syncs;return XR_SUCCESS;}
    static const std::string &actionName(XrAction a){return g->actionNames[(std::uintptr_t)a-1];}
    static XrResult XRAPI_PTR stateFloat(XrSession,const XrActionStateGetInfo *in,XrActionStateFloat *out){out->isActive=XR_TRUE;out->currentState=actionName(in->action)=="right_trigger"?g->trigger:0.f;return XR_SUCCESS;}
    static XrResult XRAPI_PTR stateBool(XrSession,const XrActionStateGetInfo *in,XrActionStateBoolean *out){out->isActive=XR_TRUE;out->currentState=actionName(in->action)=="button_a"&&g->buttonA;return XR_SUCCESS;}
    static XrResult XRAPI_PTR stateVec(XrSession,const XrActionStateGetInfo *in,XrActionStateVector2f *out){out->isActive=XR_TRUE;const bool left=actionName(in->action)=="left_stick";out->currentState={left?g->stickX:0.f,left?g->stickY:0.f};return XR_SUCCESS;}
    static XrResult XRAPI_PTR currentProfile(XrSession,XrPath,XrInteractionProfileState *out){XrPath p=0;stringToPath(XR_NULL_HANDLE,"/interaction_profiles/oculus/touch_controller",&p);out->interactionProfile=p;return XR_SUCCESS;}
    static XrResult XRAPI_PTR getProc(XrInstance,const char *name,PFN_xrVoidFunction *out){if(g->missing==name)return XR_ERROR_FUNCTION_UNSUPPORTED;
#define MAP(n,f) if(!std::strcmp(name,#n)){*out=reinterpret_cast<PFN_xrVoidFunction>(f);return XR_SUCCESS;}
        MAP(xrEnumerateInstanceExtensionProperties,enumerateExtensions);MAP(xrCreateInstance,createInstance);MAP(xrDestroyInstance,destroyInstance);MAP(xrGetSystem,getSystem);MAP(xrGetD3D11GraphicsRequirementsKHR,graphics);MAP(xrEnumerateViewConfigurationViews,configurations);MAP(xrEnumerateEnvironmentBlendModes,blendModes);MAP(xrCreateSession,createSession);MAP(xrDestroySession,destroySession);MAP(xrCreateReferenceSpace,createSpace);MAP(xrDestroySpace,destroySpace);MAP(xrLocateSpace,locateSpace);MAP(xrEnumerateSwapchainFormats,enumerateFormats);MAP(xrCreateSwapchain,createSwapchain);MAP(xrDestroySwapchain,destroySwapchain);MAP(xrEnumerateSwapchainImages,images);MAP(xrPollEvent,poll);MAP(xrBeginSession,beginSession);MAP(xrEndSession,endSession);MAP(xrWaitFrame,waitFrame);MAP(xrBeginFrame,beginFrame);MAP(xrLocateViews,locate);MAP(xrAcquireSwapchainImage,acquire);MAP(xrWaitSwapchainImage,waitImage);MAP(xrReleaseSwapchainImage,release);MAP(xrEndFrame,endFrame);
        MAP(xrStringToPath,stringToPath);MAP(xrPathToString,pathToString);MAP(xrCreateActionSet,createActionSet);MAP(xrCreateAction,createAction);MAP(xrSuggestInteractionProfileBindings,suggest);
        MAP(xrAttachSessionActionSets,attachSets);MAP(xrSyncActions,syncActions);MAP(xrGetActionStateFloat,stateFloat);MAP(xrGetActionStateBoolean,stateBool);MAP(xrGetActionStateVector2f,stateVec);MAP(xrGetCurrentInteractionProfile,currentProfile);MAP(xrCreateActionSpace,createActionSpace);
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

#include "live_consumer.hpp"
#include "material_gpu/pipeline_builder.hpp"
#include "state_proof.hpp"
#include <bit>
HMODULE g_Module=nullptr;
static void ident(std::uint32_t*m){for(unsigned n=0;n<16;++n)m[n]=std::bit_cast<unsigned>(n%5==0?1.f:0.f);}
static unsigned nonBlack(ID3D11Device*d,ID3D11DeviceContext*c,ID3D11Texture2D*t){D3D11_TEXTURE2D_DESC td;t->GetDesc(&td);td.BindFlags=0;td.Usage=D3D11_USAGE_STAGING;td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;ID3D11Texture2D*s=nullptr;if(FAILED(d->CreateTexture2D(&td,nullptr,&s)))return 0;c->CopyResource(s,t);D3D11_MAPPED_SUBRESOURCE m{};unsigned count=0;if(SUCCEEDED(c->Map(s,0,D3D11_MAP_READ,0,&m))){for(unsigned y=0;y<td.Height;++y)for(unsigned x=0;x<td.Width;++x){auto*p=(unsigned char*)m.pData+y*m.RowPitch+x*4;count+=p[0]||p[1]||p[2];}c->Unmap(s,0);}s->Release();return count;}
int main(){using namespace nfs5_live;g_Module=GetModuleHandleW(nullptr);ID3D11Device*d=nullptr;ID3D11DeviceContext*c=nullptr;D3D_FEATURE_LEVEL fl{};check(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&d,&fl,&c)),"hardware GPU for full injected XR consumer");if(!d)return 2;IDXGIDevice*dx=nullptr;IDXGIAdapter*ad=nullptr;DXGI_ADAPTER_DESC desc{};d->QueryInterface(__uuidof(IDXGIDevice),(void**)&dx);dx->GetAdapter(&ad);ad->GetDesc(&desc);ad->Release();dx->Release();Mock m(d,desc.AdapterLuid);Consumer consumer((std::uintptr_t)Mock::getProc);Config cfg;cfg.enabled=1;cfg.mode=ModePreviewXR;cfg.session=123;cfg.samples=4;cfg.width=320;cfg.height=240;cfg.maxRenderedOwners=1;cfg.positionUnitsPerMeter=2;check(consumer.configure(cfg)==Ok,"XR preview configure without starting runtime");
 nfw_backend::Snapshot cpu;cpu.status=nfw_backend::Ok;cpu.thread=cpu.ownerThread=GetCurrentThreadId();cpu.flip=1;cpu.width=cpu.renderWidth=320;cpu.height=cpu.renderHeight=240;cpu.scaleX=cpu.scaleY=1;cpu.samples=1;cpu.clip[2]=cpu.scaledClip[2]=320;cpu.clip[3]=cpu.scaledClip[3]=240;cpu.render[dx11z::rs::SRCBLEND]=2;cpu.render[dx11z::rs::DESTBLEND]=1;cpu.render[dx11z::rs::ZFUNC]=8;for(auto&stage:cpu.stages){stage[dx11z::tss::COLOROP]=stage[dx11z::tss::ALPHAOP]=1;stage[dx11z::tss::COLORARG1]=stage[dx11z::tss::ALPHAARG1]=0;stage[dx11z::tss::COLORARG2]=stage[dx11z::tss::ALPHAARG2]=0;}
 D3D11_TEXTURE2D_DESC td{320,240,1,1,DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},D3D11_USAGE_DEFAULT,D3D11_BIND_RENDER_TARGET,0,0};ID3D11Texture2D*desktop=nullptr;d->CreateTexture2D(&td,nullptr,&desktop);ID3D11RenderTargetView*rt=nullptr;d->CreateRenderTargetView(desktop,nullptr,&rt);float bg[]{.1f,.2f,.3f,1};c->ClearRenderTargetView(rt,bg);c->OMSetRenderTargets(1,&rt,nullptr);
 Owner seed;seed.identity={123,1,100,GetCurrentThreadId(),1,0x1000,0x2000,0x3000,0x4000,0,0};seed.known=CameraKnown;ident(seed.rawA);m.ready();check(consumer.locate(seed,d,c,cpu)==NotReady,"unfocused first Main cannot recenter or issue native rig");consumer.flip(d,c,desktop,1,true);check(m.lastLayers==0&&m.endFrames==1&&!m.invalid,"unfocused Main retires zero layers without desktop menu quad");m.events.push_back(XR_SESSION_STATE_FOCUSED);m.poseOffset=4;m.predicted++;seed.identity.ownerSerial=2;check(consumer.locate(seed,d,c,cpu)==Ok,"first focused valid head pose latches XR rig");check(seed.xr.frameSerial==seed.rigSerial&&seed.xr.spaceGeneration&&seed.worldUnitsPerMeter==2&&seed.physicalScaleKnown==0&&std::abs(seed.eyes[0].eyeFromSource[3])<.1f,"focused seated origin and explicit uncalibrated position scale");
 Vertex36 vv[3]{{{-1,1,-4},0xffff0000,0,{},{}},{{1,1,-4},0xffff0000,0,{},{}},{{-1,-1,-4},0xffff0000,0,{},{}}};unsigned ii[]{0,1,2};Command command;command.programSerial=command.producerSerial=command.drawEvidence=command.tableProofId=1;command.program=1;command.argumentTable=2;command.producerNode=3;command.attributeNode=4;command.vertexCount=3;command.indexCount=3;command.knownAttributes=4;command.normalization=TriangleList;command.verticesAddress=(std::uintptr_t)vv;command.indicesAddress=(std::uintptr_t)ii;ident(command.rawA);ident(command.rawB);ident(command.rawProjection);command.sourceNearBits=std::bit_cast<unsigned>(.5f);command.sourceFarBits=std::bit_cast<unsigned>(100.f);command.depthScaleBits=std::bit_cast<unsigned>(1.f);command.depthOffsetBits=std::bit_cast<unsigned>(-.5f);
 auto render=[&](Owner owner){check(consumer.begin(owner,d,c,cpu)==Ok,"XR begin uses exactly located immutable views");owner.identity.query=7;owner.identity.epoch=1;owner.known|=QueryKnown|EpochKnown;check(consumer.bind(owner)==Ok,"XR bind query and epoch");command.owner=owner.identity;command.drawEvidence=owner.identity.ownerSerial;command.programSerial=command.producerSerial=command.tableProofId=owner.identity.ownerSerial;check(consumer.append(command,cpu,nullptr)==Ok,"original XYZ admitted to own two-eye native packet");owner.known|=Closed;check(consumer.end(owner)==Ok,"XR packet seals before natural Flip");StateProof before(c);consumer.flip(d,c,desktop,cpu.flip,true);check(before==StateProof(c),"full desktop context restored after XR swapchain render");++cpu.flip;};
 const auto first=seed.xr;const int locates=m.locates;render(seed);check(m.lastLayers==1&&m.locates==locates&&!m.invalid&&nonBlack(d,c,m.textures[0])>50&&nonBlack(d,c,m.textures[1])>50,"original XYZ reaches both actual GPU XR swapchain images");m.predicted++;m.poseOffset=4.2f;seed.identity.ownerSerial=3;seed.identity.gameFrame++;seed.known=CameraKnown;check(consumer.locate(seed,d,c,cpu)==Ok,"next predicted pose moves eyes");check(seed.eyes[0].eyeFromSource[3]<-.2f&&seed.eyes[1].eyeFromSource[3]<-.2f,"head translation uses configured two native units per meter");const auto held=seed;const auto beforeLocates=m.locates;m.poseOffset=99;render(seed);check(m.locates==beforeLocates&&m.submittedX[0]<5&&!std::memcmp(&seed,&held,sizeof seed),"late head motion never changes latched visibility/render pose");
 consumer.recenter();m.predicted++;seed.identity.ownerSerial=4;seed.identity.gameFrame++;seed.known=CameraKnown;check(consumer.locate(seed,d,c,cpu)==Ok&&std::abs(seed.eyes[0].eyeFromSource[3])<.1f,"explicit recenter applies to next focused frame");render(seed);check(consumer.counters().rendered==3&&consumer.counters().renderFailed==0,"preview ignores diagnostic single-owner total budget");const auto last=seed.xr;check(consumer.stopXR()==Ok,"shutdown retires and waits only once");const auto waits=m.waitFrames;consumer.flip(d,c,desktop,cpu.flip,true);check(m.waitFrames==waits,"paused menu Flip cannot restart XR");Sleep(1100);m.ready();m.events.push_back(XR_SESSION_STATE_FOCUSED);m.predicted++;seed.identity.ownerSerial=5;seed.identity.gameFrame++;seed.known=CameraKnown;check(consumer.locate(seed,d,c,cpu)==Ok&&seed.xr.frameSerial>last.frameSerial&&seed.xr.spaceGeneration>last.spaceGeneration,"resume keeps frame and space generations monotonic");render(seed);

 m.predicted++;seed.identity.ownerSerial=6;seed.identity.gameFrame++;seed.known=CameraKnown;check(consumer.locate(seed,d,c,cpu)==Ok,"HUD owner shares native XR frame");struct TL40{float x,y,z,rhw;unsigned color,spec;float uv0[2],uv1[2];};TL40 hud[3]{{0,0,.5f,1,0xff00ff00,0,{},{}},{300,0,.5f,1,0xff00ff00,0,{},{}},{0,220,.5f,1,0xff00ff00,0,{},{}}};check(consumer.presentationDomain(1,55)==Ok,"explicit 2D HUD source domain");ID3D11Texture2D*emptyTextures[2]{};consumer.captureHud(hud,cpu,d,c,emptyTextures);consumer.presentationDomain(0,0);render(seed);std::printf("HUD layers=%d black=%u invalid=%d accepted=%llu rejected=%llu\n",m.lastLayers,nonBlack(d,c,m.textures[2]),m.invalid,consumer.counters().hudTriangles,consumer.counters().hudRejected);check(m.lastLayers==2&&nonBlack(d,c,m.textures[2])>100&&!m.invalid,"world projection plus independent premultiplied VIEW-space HUD quad");
 m.predicted++;const auto beforeMenu=m.endFrames;consumer.flip(d,c,desktop,cpu.flip++,true);std::printf("MENU layers=%d black=%u invalid=%d before=%d after=%d\n",m.lastLayers,nonBlack(d,c,m.textures[2]),m.invalid,beforeMenu,m.endFrames);check(m.endFrames==beforeMenu+1&&m.lastLayers==1&&nonBlack(d,c,m.textures[2])>100&&!m.invalid,"no-Main menu intentionally uses desktop-only flat quad");
 {const auto screen=m.quadPose;check(std::abs(screen.position.y-1.63f)<.01f&&screen.position.z<-1.f&&std::abs(screen.orientation.w)>.99f,"menu screen sits ahead of the seated anchor in LOCAL space");
  m.poseOffset+=.25f;m.predicted++;consumer.flip(d,c,desktop,cpu.flip++,true);check(m.lastLayers==1&&std::abs(m.quadPose.position.x-screen.position.x)<1e-5f&&std::abs(m.quadPose.position.z-screen.position.z)<1e-5f&&!m.invalid,"menu screen stays fixed in the room when the head moves");m.poseOffset-=.25f;}
 m.shouldRender=false;m.predicted++;seed.identity.ownerSerial=7;seed.identity.gameFrame++;seed.known=CameraKnown;check(consumer.locate(seed,d,c,cpu)==NotReady,"runtime non-rendering frame does not emit rig");consumer.flip(d,c,desktop,cpu.flip++,true);check(m.lastLayers==0&&!m.invalid,"non-rendering frame still pairs Wait Begin End with zero layers");m.shouldRender=true;
 m.tracking=false;m.predicted++;seed.identity.ownerSerial=8;seed.identity.gameFrame++;seed.known=CameraKnown;check(consumer.locate(seed,d,c,cpu)==NotReady,"invalid tracking never returns a usable rig");consumer.flip(d,c,desktop,cpu.flip,true);check(m.lastLayers==0&&!m.invalid,"failed-tracking Main submits no projection and no background quad");
 // TL path: the driver redraws desktop batches into the eye/HUD targets during Main (simulated by
 // clears); an owner with no native commands still reaches the swapchains. Camera follow: once the
 // located head is committed as the game camera, eyes at the same head pose carry only their offset.
 m.tracking=true;m.poseOffset+=.5f;consumer.setTlEyes(true);consumer.setCameraFollow(true);
 auto tlLocate=[&](unsigned serial){m.predicted++;seed.identity.ownerSerial=serial;seed.identity.gameFrame++;seed.known=CameraKnown;return consumer.locate(seed,d,c,cpu)==Ok;};
 auto tlRender=[&](Owner o,bool paint,bool sidePass=false){bool ok=consumer.begin(o,d,c,cpu)==Ok;Consumer::TlEye e0,e1,h;ok=ok&&consumer.tlEye(0,e0)&&consumer.tlEye(1,e1)&&e0.eye&&e1.eye&&e0.dsv&&consumer.tlHud(h)&&h.rtv&&h.dsv;
  if(ok&&paint){float red[]{1,0,0,1},green[]{0,1,0,1};c->ClearRenderTargetView(e0.rtv,red);c->ClearRenderTargetView(e1.rtv,red);c->ClearRenderTargetView(h.rtv,green);}
  o.identity.query=7;o.identity.epoch=1;o.known|=QueryKnown|EpochKnown;ok=ok&&consumer.bind(o)==Ok;o.known|=Closed;ok=ok&&consumer.end(o)==Ok;
  if(ok&&sidePass)for(unsigned i=0;i<2;++i){Consumer::TlEye s;const float blue[]{0,0,1,1};ok=ok&&consumer.sideMirrorEye(0,i,64,64,s)&&s.rtv;if(ok)c->ClearRenderTargetView(s.rtv,blue);} // the driver's side mirror pass
  consumer.flip(d,c,desktop,cpu.flip++,true);return ok;};
 check(tlLocate(20),"TL frame located");const Owner seated=seed;check(tlRender(seed,true),"TL eye/HUD targets handed out during Main; owner without native commands closes");
 check(m.lastLayers==2&&nonBlack(d,c,m.textures[0])>100&&nonBlack(d,c,m.textures[1])>100&&nonBlack(d,c,m.textures[2])>100&&!m.invalid,"TL eye content and HUD layer reach both eye swapchains and the quad");
 float head[7]{};check(consumer.cameraHead(head)&&std::abs(head[3])>.99f&&std::isfinite(head[4]),"camera head pose relative to the seated anchor");const auto s1=consumer.cameraCommit();check(s1!=0,"commit returns a serial");
 {double seatS[3]{};const bool seatOk=consumer.seatInSource(seatS);std::printf("SEAT head %.4f %.4f %.4f q %.4f seat %.4f %.4f %.4f\n",head[4],head[5],head[6],head[3],seatS[0],seatS[1],seatS[2]);
  check(seatOk&&std::abs(seatS[0]+2*head[4])<5e-3&&std::abs(seatS[1]+2*head[5])<5e-3&&std::abs(seatS[2]-2*head[6])<5e-3,"the seat in source space is the applied head undone (2 units per metre, +Z forward)");}
 check(tlLocate(21),"TL frame after camera commit");const float*t0=seed.eyes[0].eyeFromSource,*t1=seed.eyes[1].eyeFromSource;
 // Mock: head (x+.007, 1.63, .02), eyes (x-/+.032, 1.6, 0); 2 units per metre, +Z forward source.
 auto approx=[](float a,float b){return std::abs(a-b)<1e-3f;};
 check(approx(t0[0],1)&&approx(t0[5],1)&&approx(t0[10],1)&&approx(t0[3],.078f)&&approx(t0[7],.06f)&&approx(t0[11],-.04f)&&approx(t1[3],-.050f)&&approx(t1[7],.06f),"followed camera leaves only the eye offset in eyeFromSource");
 check(std::abs(seated.eyes[0].eyeFromSource[3]-t0[3])>.5f,"before the commit eyes still carried the head offset from the seated anchor");
 check(tlRender(seed,false),"TL frame after commit renders");
 // The game rebuilds its camera only on some frames: the observer names the commit actually used.
 m.poseOffset+=.3f;check(tlLocate(22)&&approx(seed.eyes[0].eyeFromSource[3],-.522f),"head moved 0.3 m since the applied commit");check(tlRender(seed,false),"frame 22 renders");
 check(consumer.cameraHead(head),"second head pose");const auto s2=consumer.cameraCommit();check(s2&&s2!=s1,"second commit serial");
 check(consumer.cameraUsed(s1)&&tlLocate(23)&&approx(seed.eyes[0].eyeFromSource[3],-.522f),"camera still built from the older commit: eyes follow that commit");check(tlRender(seed,false),"frame 23 renders");
 check(consumer.cameraUsed(s2)&&tlLocate(24)&&approx(seed.eyes[0].eyeFromSource[3],.078f),"camera rebuilt from the newer commit: only the eye offset remains");check(tlRender(seed,false),"frame 24 renders");
 check(!consumer.cameraUsed(s2+100)&&!consumer.cameraUsed(0),"unknown commit serial rejected");
 // Pause: the game camera freezes on one commit while new commits keep arriving every flip.
 {for(int i=0;i<12;++i){check(consumer.cameraHead(head),"head during pause");consumer.cameraCommit();}check(consumer.cameraUsed(s2)&&tlLocate(25)&&approx(seed.eyes[0].eyeFromSource[3],.078f),"frozen camera keeps its commit after the ring has moved on");check(tlRender(seed,false),"frame 25 renders");}
 // Controllers: actions created, Touch bindings suggested, attached to the session and synced each frame.
 {float v[nfs5_live::Consumer::ControllerValues];char profile[96];std::printf("INPUT sets=%d actions=%zu touch=%d profiles=%d attaches=%d\n",m.actionSets,m.actionNames.size(),int(m.touchBound),m.suggestedProfiles,m.attaches);check(m.actionSets>=1&&m.actionNames.size()==14u*m.actionSets&&m.touchBound&&m.suggestedProfiles>=5&&m.attaches>=1,"controller actions created, bound (Touch layout) and attached");
  m.stickX=-.5f;m.trigger=.75f;m.buttonA=true;const int syncs=m.syncs;check(tlLocate(30)&&m.syncs==syncs+1,"actions synced with the focused frame");check(tlRender(seed,false),"frame 30 renders");
  check(consumer.controller(v,profile,sizeof profile)&&v[0]==1&&v[1]==-.5f&&v[6]==.75f&&(unsigned(v[9])&1)&&std::strcmp(profile,"/interaction_profiles/oculus/touch_controller")==0,"controller state and profile reach the consumer");
  // Pointer over the TL HUD of a 4:3 game screen (640x480, letterboxed in the 16:9 panel): aim from the anchor straight
  // ahead hits the screen centre; 0.3 m to the right moves u by 0.3/2 of the panel, 0.2 of the game screen.
  {float v0[nfs5_live::Consumer::ControllerValues],v1[nfs5_live::Consumer::ControllerValues],rel[7];check(consumer.cameraHead(rel),"head relative to the anchor");
   // the screen hangs ahead of the anchor: aim from the anchor itself (current head minus its offset from the anchor)
   m.aimPose={{0,0,0,1},{m.headPose.position.x+m.poseOffset-rel[4],m.headPose.position.y-rel[5],m.headPose.position.z-rel[6]}};consumer.setScreenSize(640,480);check(tlLocate(35)&&tlRender(seed,false),"frame 35 renders");
   check(consumer.controller(v0,nullptr,0)&&v0[10]==1&&std::abs(v0[12]-.5f)<.02f,"pointer ray from the head hits the 2D screen");
   m.aimPose.position.x+=.3f;check(tlLocate(36)&&tlRender(seed,false),"frame 36 renders");check(consumer.controller(v1,nullptr,0)&&v1[10]==1&&std::abs((v1[11]-v0[11])-.2f)<.01f&&m.aimLocates>=2&&!m.invalid,"pointer moves across the screen with the hand (4:3 menu letterboxed in the 16:9 panel: .15/.75)");
   std::printf("AIM locates=%d live=%d valid=%.0f code=%.0f a=%.3f b=%.3f\n",m.aimLocates,int(m.aimSpaceLive),v0[0],v0[10],v0[11],v0[12]);std::printf("POINTER u0=%.3f v0=%.3f u1=%.3f\n",v0[11],v0[12],v1[11]);
   m.aimPose.orientation={0,1,0,0};check(tlLocate(37)&&tlRender(seed,false)&&consumer.controller(v1,nullptr,0)&&v1[10]==0,"pointer aimed away from the screen is off");}
  m.buttonA=false;m.trigger=0;}
 // A side mirror in a car without a cockpit mirror (550, 928, GT1): its image reaches the glass in both eyes. The glass
 // shaders were made only by drawing the car mirror, so these cars never showed their side mirrors: tested before that.
 {const float glass[12]{-1,.6f,4, 1,.6f,4, -1,-.6f,4, 1,-.6f,4};
  check(tlLocate(38)&&tlRender(seed,false),"frame without side mirror");const unsigned plain=nonBlack(d,c,m.textures[0]);
  check(tlLocate(39)&&tlRender(seed,false,true),"side mirror pass drawn before its glass is placed");
  consumer.setSideMirror(0,glass,nullptr,0,true);check(tlLocate(40)&&tlRender(seed,false,true),"frame with a side mirror and no car mirror");
  const unsigned side0=nonBlack(d,c,m.textures[0]),side1=nonBlack(d,c,m.textures[1]);std::printf("SIDE plain=%u eye0=%u eye1=%u\n",plain,side0,side1);
  check(side0>plain+100&&side1>plain+100&&!m.invalid,"side mirror drawn into both eyes without a car mirror");}
 // Mirror on the car: the desktop mirror image is drawn at the given 3D corners in both eyes.
 {const float rect[4]{0,0,320,240},quad[12]{-1,.6f,4, 1,.6f,4, -1,-.6f,4, 1,-.6f,4};
  check(tlLocate(41),"frame without car mirror");check(tlRender(seed,false),"frame 32 renders");const unsigned plain=nonBlack(d,c,m.textures[0]);
  check(tlLocate(42),"frame with car mirror");consumer.setMirror(rect,true,320,240);consumer.setMirrorQuad(quad,true);check(tlRender(seed,false),"frame 33 renders");
  const unsigned mirrored=nonBlack(d,c,m.textures[0]),mirrored1=nonBlack(d,c,m.textures[1]);std::printf("MIRROR plain=%u eye0=%u eye1=%u\n",plain,mirrored,mirrored1);
  check(mirrored>plain+100&&mirrored1>plain+100&&!m.invalid,"car mirror drawn into both eyes");
  const float behind[12]{-1,.6f,-4, 1,.6f,-4, -1,-.6f,-4, 1,-.6f,-4};check(tlLocate(43),"frame with mirror behind the eyes");consumer.setMirror(rect,true,320,240);consumer.setMirrorQuad(behind,true);check(tlRender(seed,false)&&nonBlack(d,c,m.textures[0])<=plain+10,"a mirror behind the eye is skipped");}
  // Dashboard gauges: the HUD layer's gauge rectangle is drawn on the dial square in both eyes and cleared from the 2D panel.
  {auto hudFrame=[&](unsigned serial,bool dash){if(!tlLocate(serial))return false;bool ok=consumer.begin(seed,d,c,cpu)==Ok;Consumer::TlEye e0,e1,h;ok=ok&&consumer.tlEye(0,e0)&&consumer.tlEye(1,e1)&&consumer.tlHud(h);
    if(ok){float green[]{0,1,0,1};c->ClearRenderTargetView(h.rtv,green);}const float dial[12]{-1,.6f,4, 1,.6f,4, -1,-.6f,4, 1,-.6f,4},clip[4]{0,0,1,1},rect[4]{0,0,160,120};
    if(dash){consumer.setDashDial(0,dial,clip,true);consumer.setDashHud(0,rect,true,320,240);}Owner o=seed;o.identity.query=7;o.identity.epoch=1;o.known|=QueryKnown|EpochKnown;ok=ok&&consumer.bind(o)==Ok;o.known|=Closed;ok=ok&&consumer.end(o)==Ok;consumer.flip(d,c,desktop,cpu.flip++,true);return ok;};
   // Green at a pixel of the quad image given in game-screen fractions (the 320x240 screen is fitted, centred, into it).
   auto greenAt=[&](float gx,float gy){D3D11_TEXTURE2D_DESC td;m.textures[2]->GetDesc(&td);const double fit=std::min(td.Width/320.0,td.Height/240.0);const unsigned x=unsigned((td.Width-320*fit)/2+gx*320*fit),y=unsigned((td.Height-240*fit)/2+gy*240*fit);
    td.BindFlags=0;td.Usage=D3D11_USAGE_STAGING;td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;ID3D11Texture2D*s=nullptr;if(FAILED(d->CreateTexture2D(&td,nullptr,&s)))return false;c->CopyResource(s,m.textures[2]);D3D11_MAPPED_SUBRESOURCE map{};bool g=false;
    if(SUCCEEDED(c->Map(s,0,D3D11_MAP_READ,0,&map))){const auto*px=(const unsigned char*)map.pData+y*map.RowPitch+x*4;g=px[1]>200;c->Unmap(s,0);}s->Release();return g;};
   for(unsigned i=0;i<7;++i)hudFrame(41+i,false); // the car mirror above is held for a few frames: let it expire
   check(hudFrame(48,false),"HUD frame without gauges");const unsigned eye0=nonBlack(d,c,m.textures[0]);const bool gauge0=greenAt(.25f,.25f),other0=greenAt(.75f,.75f);const auto drawn0=consumer.dashFrames(0);
   check(hudFrame(49,true),"HUD frame with the speedometer on its dial");const unsigned eye1=nonBlack(d,c,m.textures[0]),eye1b=nonBlack(d,c,m.textures[1]);const bool gauge1=greenAt(.25f,.25f),other1=greenAt(.75f,.75f);
   std::printf("DASH eye %u -> %u/%u panel gauge %d -> %d other %d -> %d frames %llu\n",eye0,eye1,eye1b,int(gauge0),int(gauge1),int(other0),int(other1),(unsigned long long)consumer.dashFrames(0));
   check(eye1>eye0+100&&eye1b>eye0+100&&consumer.dashFrames(0)==drawn0+1&&!m.invalid,"HUD gauge drawn on the dial in both eyes");
   check(gauge0&&!gauge1&&other0&&other1,"HUD gauge cleared from the 2D panel, the rest kept");
   check(hudFrame(50,false)&&nonBlack(d,c,m.textures[0])<=eye0+10&&greenAt(.25f,.25f),"without a dial this frame nothing is drawn or cleared");}
 // Render hook: the next XR frame is waited for/begun before the game builds it; Main then locates in it.
 {const int waits=m.waitFrames;m.predicted++;check(consumer.xrBegin(d,c)==Ok&&m.waitFrames==waits+1,"xrBegin waits for and begins the next frame early");
  check(consumer.cameraHead(head),"camera head from the early frame");seed.identity.ownerSerial=51;seed.identity.gameFrame++;seed.known=CameraKnown;
  check(consumer.locate(seed,d,c,cpu)==Ok&&m.waitFrames==waits+1&&!m.invalid,"Main locates in the early frame without a second wait");check(tlRender(seed,false),"early-begun frame renders");
  const int ends=m.endFrames;m.predicted++;check(consumer.xrBegin(d,c)==Ok,"early frame without a Main");consumer.flip(d,c,desktop,cpu.flip++,true);check(m.endFrames==ends+1&&!m.invalid,"an early frame no Main used is still ended at flip");}
 // Held images keep the poses they were drawn with (else the world turns with the head).
 {m.poseOffset=0;m.predicted++;seed.identity.ownerSerial=52;seed.identity.gameFrame++;seed.known=CameraKnown;check(consumer.locate(seed,d,c,cpu)==Ok&&tlRender(seed,false),"frame drawn before the hold");
  const float drawnX=m.submittedX[0];m.poseOffset=.5f;m.predicted++;consumer.flip(d,c,desktop,cpu.flip++,true);
  check(m.lastLayers>=1&&std::abs(m.submittedX[0]-drawnX)<1e-5f&&consumer.eyesHeld()>0&&!m.invalid,"a flip without a Main sends the last eyes with the poses they were drawn with");
  m.poseOffset=0;m.predicted++;seed.identity.ownerSerial=53;seed.identity.gameFrame++;seed.known=CameraKnown;check(consumer.locate(seed,d,c,cpu)==Ok&&tlRender(seed,false)&&!m.invalid,"the game's next frame renders");}
 // A session the runtime loses is shut down at the next frame and prepared again a second later: frames go out again.
 {const int sessions=m.destroyedSessions,instances=m.destroyedInstances;m.instanceLoss=true;check(!tlLocate(54)&&!m.invalid,"a lost session gives the game no frame");
  check(!tlLocate(55)&&m.destroyedSessions==sessions+1&&m.destroyedInstances==instances+1&&consumer.xrRestarts()==1&&!m.invalid,"the lost session is shut down, not left as it was");
  check(!tlLocate(56)&&m.destroyedSessions==sessions+1,"no new session at once");Sleep(1100);m.ready();m.events.push_back(XR_SESSION_STATE_FOCUSED);
  check(tlLocate(57)&&m.session&&m.running&&tlRender(seed,false)&&m.lastLayers>=1&&!m.invalid,"a second later a new session runs and the game's frames reach the headset again");}
 // Red frame catcher: nine plain frames, one with the eyes painted red, plain ones after: caught once, as that flip.
 {const auto before=consumer.redFrames();while(consumer.takeFlash()){}bool ok=true;std::uint64_t painted=0;
  for(unsigned k=0;k<16;++k){ok&=tlLocate(60+k);if(k==9)painted=cpu.flip;ok&=tlRender(seed,k==9);}
  for(unsigned k=0;k<4;++k)consumer.flip(d,c,desktop,cpu.flip++,true);
  const auto caught=consumer.takeFlash();check(ok&&consumer.redFrames()==before+1&&caught==painted&&!consumer.takeFlash(),"the frame painted red was caught, once, as its own flip");}
 consumer.stopXR();consumer.reset();rt->Release();desktop->Release();c->Release();d->Release();std::printf("RESULT checks=%d failed=%d injectedXR=true realHardwareGPU=true realRuntimeStarted=false\n",checks,failed);return failed?1:0;
}
