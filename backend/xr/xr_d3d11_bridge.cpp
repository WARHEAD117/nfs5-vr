// SPDX-License-Identifier: GPL-3.0-or-later
#include "xr_d3d11_bridge.h"
#include <algorithm>
#include <cstring>
#include <cmath>
#include <vector>
#include <array>
#include <limits>

namespace nfs5xr {
static bool validPose(const XrPosef &pose) {
    const float values[]={pose.orientation.x,pose.orientation.y,pose.orientation.z,pose.orientation.w,
      pose.position.x,pose.position.y,pose.position.z};
    for(float v:values)if(!std::isfinite(v))return false;
    const auto&q=pose.orientation;float norm=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;
    return norm>.5f&&norm<1.5f;
}
static bool validView(const XrView &v) {
    const float values[]={v.pose.orientation.x,v.pose.orientation.y,v.pose.orientation.z,v.pose.orientation.w,
        v.pose.position.x,v.pose.position.y,v.pose.position.z,v.fov.angleLeft,v.fov.angleRight,v.fov.angleUp,v.fov.angleDown};
    for(float x:values)if(!std::isfinite(x))return false;
    const auto &q=v.pose.orientation;float norm=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;
    return norm>.5f&&norm<1.5f&&v.fov.angleLeft<v.fov.angleRight&&v.fov.angleDown<v.fov.angleUp&&
        std::fabs(v.fov.angleLeft)<1.5707963f&&std::fabs(v.fov.angleRight)<1.5707963f&&std::fabs(v.fov.angleUp)<1.5707963f&&std::fabs(v.fov.angleDown)<1.5707963f;
}
// Tests on SteamVR's virtual headset (tools/virtual_headset.py; only with NFS5_XR_FORCE_RENDER): that headset says it is
// worn upside down (a head rolled 180 degrees), and it never moves. NFS5_XR_TEST_HEAD=level: the game gets an upright
// head at the origin instead; sway: one that looks about (yaw 25, pitch 10 degrees, 10 cm sideways), from that place on;
// lean: one that leans 20 cm to either side and 15 cm forward, turned 12 degrees back to the middle. The eyes keep their
// places in the head, and the runtime gets its own poses back.
static XrQuaternionf times(const XrQuaternionf&a,const XrQuaternionf&b){return{a.w*b.x+a.x*b.w+a.y*b.z-a.z*b.y,a.w*b.y-a.x*b.z+a.y*b.w+a.z*b.x,a.w*b.z+a.x*b.y-a.y*b.x+a.z*b.w,a.w*b.w-a.x*b.x-a.y*b.y-a.z*b.z};}
static XrVector3f turned(const XrQuaternionf&q,const XrVector3f&v){const auto r=times(times(q,{v.x,v.y,v.z,0}),{-q.x,-q.y,-q.z,q.w});return{r.x,r.y,r.z};}
static void placeTestHead(Frame&f) {
    static const int kind=[]{wchar_t v[16]{};GetEnvironmentVariableW(L"NFS5_XR_TEST_HEAD",v,16);return !wcscmp(v,L"level")?1:!wcscmp(v,L"sway")?2:!wcscmp(v,L"lean")?3:0;}();
    if(!kind)return;
    XrPosef head{{0,0,0,1},{0,0,0}};
    static const XrTime start=f.predictedDisplayTime;const double t=double(f.predictedDisplayTime-start)*1e-9*6.283185307;
    if(kind==3){const double s=std::sin(t/7.);head.orientation={0,float(std::sin(.1047*s)),0,float(std::cos(.1047*s))};head.position={float(.2*s),0,float(-.15*s*s)};}
    if(kind==2){const float yaw=float(.2182*std::sin(t/3.)),pitch=float(.0873*std::sin(t/2.3)); // half angles
        head.orientation=times({0,std::sin(yaw),0,std::cos(yaw)},{std::sin(pitch),0,0,std::cos(pitch)});head.position.x=float(.1*std::sin(t/2.7));}
    const XrPosef was=f.headPose;const XrQuaternionf back{-was.orientation.x,-was.orientation.y,-was.orientation.z,was.orientation.w};
    for(auto&v:f.views){const XrVector3f d{v.pose.position.x-was.position.x,v.pose.position.y-was.position.y,v.pose.position.z-was.position.z};
        const auto o=turned(head.orientation,turned(back,d));v.pose.orientation=times(head.orientation,times(back,v.pose.orientation));v.pose.position={head.position.x+o.x,head.position.y+o.y,head.position.z+o.z};}
    f.headPose=head;
}
struct XrD3D11Bridge::Impl {
    PFN_xrGetInstanceProcAddr getProc=nullptr,injected=nullptr;
    HMODULE loader=nullptr;
    XrInstance instance=XR_NULL_HANDLE;
    XrSystemId system=XR_NULL_SYSTEM_ID;
    XrSession session=XR_NULL_HANDLE;
    XrSpace space=XR_NULL_HANDLE,viewSpace=XR_NULL_HANDLE;
    std::uint64_t spaceGeneration=0;
    std::array<XrTime,32> pendingSpaceChanges{};
    unsigned pendingSpaceChangeCount=0;
    XrTime lastPredictedTime=0;
    bool havePredictedTime=false,frameLocated=false;
    ID3D11Device *device=nullptr;
    DeviceRequirements requirements{};
    XrViewConfigurationView config[2]{{XR_TYPE_VIEW_CONFIGURATION_VIEW},{XR_TYPE_VIEW_CONFIGURATION_VIEW}};
    struct Chain {XrSwapchain handle=XR_NULL_HANDLE;std::vector<XrSwapchainImageD3D11KHR> images;std::uint32_t index=0;bool acquired=false,waited=false;};
    Chain chains[3];
    float renderScale=1;std::uint32_t renderCap=16384,quadWidth=0,quadHeight=0,recommendedRaw[2]{};
    std::int64_t format=0;
    SwapchainColorPolicy colorPolicy=SwapchainColorPolicy::PreferSrgb;
    XrSessionState state=XR_SESSION_STATE_UNKNOWN;
    bool prepared=false,started=false,fault=false,stopPending=false,active=false,canRender=false;
    std::uint64_t serial=0,activeToken=0;
    double waitSum=0,inputSum=0,endSum=0;unsigned waitFrames=0; // xrWaitFrame blocking, input sync and xrEndFrame time (diagnostic)
    // frame times (takeFrameStats): 0.1 ms bins to 25.5 ms; the thread's cycles at the last xrWaitFrame return
    LARGE_INTEGER lastWaitEnd{},tscQpc0{};ULONG64 lastCycles=0;unsigned long long tsc0=0;double tscPerMs=0;
    unsigned frameHist[256]{},statFrames=0,statLate=0;double statMax=0,statRun=0,statBlocked=0,statLateRun=0,statLateBlocked=0,statPeriod=0;
    void frameDone(LARGE_INTEGER waitStart,LARGE_INTEGER freq,double periodMs){
        ULONG64 cycles=0;QueryThreadCycleTime(GetCurrentThread(),&cycles);
        const unsigned long long tsc=__builtin_ia32_rdtsc();
        if(!tsc0){tsc0=tsc;tscQpc0=waitStart;}
        else{const double ms=double(waitStart.QuadPart-tscQpc0.QuadPart)*1000.0/double(freq.QuadPart);if(ms>500)tscPerMs=double(tsc-tsc0)/ms;} // thread cycles count the invariant TSC
        if(lastWaitEnd.QuadPart&&tscPerMs>0){
            const double work=double(waitStart.QuadPart-lastWaitEnd.QuadPart)*1000.0/double(freq.QuadPart),run=std::min(work,double(cycles-lastCycles)/tscPerMs),blocked=work-run;
            ++frameHist[std::min(255u,unsigned(work*10.0))];++statFrames;statMax=std::max(statMax,work);statRun+=run;statBlocked+=blocked;statPeriod=periodMs;
            if(periodMs>0&&work>periodMs){++statLate;statLateRun+=run;statLateBlocked+=blocked;}
        }}
    XrTime displayTime=0;
    XrView frameViews[2]{{XR_TYPE_VIEW},{XR_TYPE_VIEW}};
    XrResult last=XR_SUCCESS;
#define XR_FN(name) PFN_##name name=nullptr
    XR_FN(xrEnumerateInstanceExtensionProperties);XR_FN(xrCreateInstance);XR_FN(xrDestroyInstance);
    XR_FN(xrGetSystem);XR_FN(xrEnumerateViewConfigurationViews);XR_FN(xrEnumerateEnvironmentBlendModes);
    XR_FN(xrGetD3D11GraphicsRequirementsKHR);XR_FN(xrCreateSession);XR_FN(xrDestroySession);
    XR_FN(xrCreateReferenceSpace);XR_FN(xrDestroySpace);XR_FN(xrLocateSpace);XR_FN(xrEnumerateSwapchainFormats);
    XR_FN(xrCreateSwapchain);XR_FN(xrDestroySwapchain);XR_FN(xrEnumerateSwapchainImages);
    XR_FN(xrPollEvent);XR_FN(xrBeginSession);XR_FN(xrEndSession);
    XR_FN(xrWaitFrame);XR_FN(xrBeginFrame);XR_FN(xrLocateViews);XR_FN(xrEndFrame);
    XR_FN(xrAcquireSwapchainImage);XR_FN(xrWaitSwapchainImage);XR_FN(xrReleaseSwapchainImage);
#undef XR_FN
    // Controller input (optional; loaded without failing the session).
    struct Input {
        PFN_xrStringToPath xrStringToPath=nullptr;PFN_xrPathToString xrPathToString=nullptr;PFN_xrCreateActionSet xrCreateActionSet=nullptr;PFN_xrCreateAction xrCreateAction=nullptr;
        PFN_xrSuggestInteractionProfileBindings xrSuggestInteractionProfileBindings=nullptr;PFN_xrAttachSessionActionSets xrAttachSessionActionSets=nullptr;PFN_xrSyncActions xrSyncActions=nullptr;
        PFN_xrGetActionStateFloat xrGetActionStateFloat=nullptr;PFN_xrGetActionStateBoolean xrGetActionStateBoolean=nullptr;PFN_xrGetActionStateVector2f xrGetActionStateVector2f=nullptr;PFN_xrGetCurrentInteractionProfile xrGetCurrentInteractionProfile=nullptr;PFN_xrCreateActionSpace xrCreateActionSpace=nullptr;
        XrActionSet set=XR_NULL_HANDLE;XrSpace aimSpace=XR_NULL_HANDLE;
        enum {LeftStick,RightStick,LeftTrigger,RightTrigger,LeftGrip,RightGrip,A,B,X,Y,Menu,LeftClick,RightClick,RightAim,Count};
        XrAction actions[Count]{};bool ready=false,attached=false;unsigned suggested=0;ControllerState state;
    } input;
    template<class T> XrResult load(XrInstance in,const char *name,T &out) {
        PFN_xrVoidFunction fn=nullptr;XrResult r=getProc(in,name,&fn);
        if(XR_SUCCEEDED(r)&&fn){out=reinterpret_cast<T>(fn);return XR_SUCCESS;}
        return XR_FAILED(r)?r:XR_ERROR_FUNCTION_UNSUPPORTED;
    }
    void createInput() {
        auto &in=input;in=Input{};
#define LOAD_INPUT(name) do{if(XR_FAILED(load(instance,#name,in.name)))return;}while(0)
        LOAD_INPUT(xrStringToPath);LOAD_INPUT(xrPathToString);LOAD_INPUT(xrCreateActionSet);LOAD_INPUT(xrCreateAction);LOAD_INPUT(xrSuggestInteractionProfileBindings);LOAD_INPUT(xrAttachSessionActionSets);
        LOAD_INPUT(xrSyncActions);LOAD_INPUT(xrGetActionStateFloat);LOAD_INPUT(xrGetActionStateBoolean);LOAD_INPUT(xrGetActionStateVector2f);LOAD_INPUT(xrGetCurrentInteractionProfile);LOAD_INPUT(xrCreateActionSpace);
#undef LOAD_INPUT
        XrActionSetCreateInfo si{XR_TYPE_ACTION_SET_CREATE_INFO};std::strcpy(si.actionSetName,"driving");std::strcpy(si.localizedActionSetName,"Driving");
        if(XR_FAILED(in.xrCreateActionSet(instance,&si,&in.set)))return;
        static const struct {const char *name,*label;XrActionType type;} defs[Input::Count]{
            {"left_stick","Steer / menu",XR_ACTION_TYPE_VECTOR2F_INPUT},{"right_stick","Look / menu",XR_ACTION_TYPE_VECTOR2F_INPUT},
            {"left_trigger","Brake",XR_ACTION_TYPE_FLOAT_INPUT},{"right_trigger","Throttle",XR_ACTION_TYPE_FLOAT_INPUT},
            {"left_grip","Left grip",XR_ACTION_TYPE_FLOAT_INPUT},{"right_grip","Right grip",XR_ACTION_TYPE_FLOAT_INPUT},
            {"button_a","A",XR_ACTION_TYPE_BOOLEAN_INPUT},{"button_b","B",XR_ACTION_TYPE_BOOLEAN_INPUT},{"button_x","X",XR_ACTION_TYPE_BOOLEAN_INPUT},{"button_y","Y",XR_ACTION_TYPE_BOOLEAN_INPUT},
            {"menu","Pause",XR_ACTION_TYPE_BOOLEAN_INPUT},{"left_stick_click","Left stick click",XR_ACTION_TYPE_BOOLEAN_INPUT},{"right_stick_click","Right stick click",XR_ACTION_TYPE_BOOLEAN_INPUT},
            {"right_aim","Menu pointer",XR_ACTION_TYPE_POSE_INPUT}};
        for(unsigned i=0;i<Input::Count;++i){XrActionCreateInfo ai{XR_TYPE_ACTION_CREATE_INFO};std::strcpy(ai.actionName,defs[i].name);std::strcpy(ai.localizedActionName,defs[i].label);ai.actionType=defs[i].type;
            if(XR_FAILED(in.xrCreateAction(in.set,&ai,&in.actions[i])))return;}
        // Suggested bindings; each profile is independent (a runtime may reject one it does not know).
        // PSVR2 Sense controllers on SteamVR use the Touch-style layout.
        struct Bind {int action;const char *path;};
        auto suggest=[&](const char *profile,std::initializer_list<Bind> list){XrPath pp=XR_NULL_PATH;if(XR_FAILED(in.xrStringToPath(instance,profile,&pp)))return;std::vector<XrActionSuggestedBinding> b;
            for(const auto &e:list){XrPath path=XR_NULL_PATH;if(XR_SUCCEEDED(in.xrStringToPath(instance,e.path,&path)))b.push_back({in.actions[e.action],path});}
            XrInteractionProfileSuggestedBinding sb{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};sb.interactionProfile=pp;sb.countSuggestedBindings=std::uint32_t(b.size());sb.suggestedBindings=b.data();
            if(XR_SUCCEEDED(in.xrSuggestInteractionProfileBindings(instance,&sb)))++in.suggested;};
        suggest("/interaction_profiles/oculus/touch_controller",{{Input::LeftStick,"/user/hand/left/input/thumbstick"},{Input::RightStick,"/user/hand/right/input/thumbstick"},
            {Input::LeftTrigger,"/user/hand/left/input/trigger/value"},{Input::RightTrigger,"/user/hand/right/input/trigger/value"},{Input::LeftGrip,"/user/hand/left/input/squeeze/value"},{Input::RightGrip,"/user/hand/right/input/squeeze/value"},
            {Input::A,"/user/hand/right/input/a/click"},{Input::B,"/user/hand/right/input/b/click"},{Input::X,"/user/hand/left/input/x/click"},{Input::Y,"/user/hand/left/input/y/click"},
            {Input::Menu,"/user/hand/left/input/menu/click"},{Input::LeftClick,"/user/hand/left/input/thumbstick/click"},{Input::RightClick,"/user/hand/right/input/thumbstick/click"},{Input::RightAim,"/user/hand/right/input/aim/pose"}});
        suggest("/interaction_profiles/valve/index_controller",{{Input::LeftStick,"/user/hand/left/input/thumbstick"},{Input::RightStick,"/user/hand/right/input/thumbstick"},
            {Input::LeftTrigger,"/user/hand/left/input/trigger/value"},{Input::RightTrigger,"/user/hand/right/input/trigger/value"},{Input::LeftGrip,"/user/hand/left/input/squeeze/value"},{Input::RightGrip,"/user/hand/right/input/squeeze/value"},
            {Input::A,"/user/hand/right/input/a/click"},{Input::B,"/user/hand/right/input/b/click"},{Input::X,"/user/hand/left/input/a/click"},{Input::Y,"/user/hand/left/input/b/click"},
            {Input::LeftClick,"/user/hand/left/input/thumbstick/click"},{Input::RightClick,"/user/hand/right/input/thumbstick/click"},{Input::RightAim,"/user/hand/right/input/aim/pose"}});
        suggest("/interaction_profiles/htc/vive_controller",{{Input::LeftStick,"/user/hand/left/input/trackpad"},{Input::RightStick,"/user/hand/right/input/trackpad"},
            {Input::LeftTrigger,"/user/hand/left/input/trigger/value"},{Input::RightTrigger,"/user/hand/right/input/trigger/value"},{Input::LeftGrip,"/user/hand/left/input/squeeze/click"},{Input::RightGrip,"/user/hand/right/input/squeeze/click"},
            {Input::A,"/user/hand/right/input/trackpad/click"},{Input::B,"/user/hand/right/input/menu/click"},{Input::Menu,"/user/hand/left/input/menu/click"},{Input::X,"/user/hand/left/input/trackpad/click"},{Input::RightAim,"/user/hand/right/input/aim/pose"}});
        suggest("/interaction_profiles/microsoft/motion_controller",{{Input::LeftStick,"/user/hand/left/input/thumbstick"},{Input::RightStick,"/user/hand/right/input/thumbstick"},
            {Input::LeftTrigger,"/user/hand/left/input/trigger/value"},{Input::RightTrigger,"/user/hand/right/input/trigger/value"},{Input::LeftGrip,"/user/hand/left/input/squeeze/click"},{Input::RightGrip,"/user/hand/right/input/squeeze/click"},
            {Input::A,"/user/hand/right/input/trackpad/click"},{Input::B,"/user/hand/right/input/menu/click"},{Input::Menu,"/user/hand/left/input/menu/click"},{Input::X,"/user/hand/left/input/trackpad/click"},
            {Input::LeftClick,"/user/hand/left/input/thumbstick/click"},{Input::RightClick,"/user/hand/right/input/thumbstick/click"},{Input::RightAim,"/user/hand/right/input/aim/pose"}});
        suggest("/interaction_profiles/khr/simple_controller",{{Input::LeftTrigger,"/user/hand/left/input/select/click"},{Input::RightTrigger,"/user/hand/right/input/select/click"},{Input::Menu,"/user/hand/left/input/menu/click"},{Input::B,"/user/hand/right/input/menu/click"},{Input::RightAim,"/user/hand/right/input/aim/pose"}});
        in.ready=in.suggested>0;
    }
    void attachInput() {auto &in=input;in.attached=false;if(!in.ready||!session)return;XrSessionActionSetsAttachInfo ai{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};ai.countActionSets=1;ai.actionSets=&in.set;in.attached=XR_SUCCEEDED(in.xrAttachSessionActionSets(session,&ai));
        in.aimSpace=XR_NULL_HANDLE;if(in.attached){XrActionSpaceCreateInfo si{XR_TYPE_ACTION_SPACE_CREATE_INFO};si.action=in.actions[Input::RightAim];si.poseInActionSpace.orientation.w=1;if(XR_FAILED(in.xrCreateActionSpace(session,&si,&in.aimSpace)))in.aimSpace=XR_NULL_HANDLE;}}
    void syncInput(XrTime time) {
        auto &in=input;auto &st=in.state;if(!in.attached||state!=XR_SESSION_STATE_FOCUSED){st.valid=false;return;}
        XrActiveActionSet active{in.set,XR_NULL_PATH};XrActionsSyncInfo si{XR_TYPE_ACTIONS_SYNC_INFO};si.countActiveActionSets=1;si.activeActionSets=&active;
        if(XR_FAILED(in.xrSyncActions(session,&si))){st.valid=false;return;}
        auto vec=[&](int a,float *out){XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO};gi.action=in.actions[a];XrActionStateVector2f v{XR_TYPE_ACTION_STATE_VECTOR2F};out[0]=out[1]=0;if(XR_SUCCEEDED(in.xrGetActionStateVector2f(session,&gi,&v))&&v.isActive){out[0]=v.currentState.x;out[1]=v.currentState.y;}};
        auto flt=[&](int a){XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO};gi.action=in.actions[a];XrActionStateFloat v{XR_TYPE_ACTION_STATE_FLOAT};return XR_SUCCEEDED(in.xrGetActionStateFloat(session,&gi,&v))&&v.isActive?v.currentState:0.f;};
        auto btn=[&](int a){XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO};gi.action=in.actions[a];XrActionStateBoolean v{XR_TYPE_ACTION_STATE_BOOLEAN};return XR_SUCCEEDED(in.xrGetActionStateBoolean(session,&gi,&v))&&v.isActive&&v.currentState;};
        vec(Input::LeftStick,st.leftStick);vec(Input::RightStick,st.rightStick);st.leftTrigger=flt(Input::LeftTrigger);st.rightTrigger=flt(Input::RightTrigger);st.leftGrip=flt(Input::LeftGrip);st.rightGrip=flt(Input::RightGrip);
        st.buttons=(btn(Input::A)?ButtonA:0)|(btn(Input::B)?ButtonB:0)|(btn(Input::X)?ButtonX:0)|(btn(Input::Y)?ButtonY:0)|(btn(Input::Menu)?ButtonMenu:0)|(btn(Input::LeftClick)?ButtonLeftStick:0)|(btn(Input::RightClick)?ButtonRightStick:0);
        st.valid=true;st.aimValid=false;
        if(in.aimSpace&&space){XrSpaceLocation l{XR_TYPE_SPACE_LOCATION};const auto need=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT|XR_SPACE_LOCATION_POSITION_VALID_BIT;
            if(XR_SUCCEEDED(xrLocateSpace(in.aimSpace,space,time,&l))&&(l.locationFlags&need)==need){st.aim=l.pose;st.aimValid=true;}}
        if(!st.profile[0]){XrPath hand=XR_NULL_PATH;XrInteractionProfileState ps{XR_TYPE_INTERACTION_PROFILE_STATE};std::uint32_t n=0;
            if(XR_SUCCEEDED(in.xrStringToPath(instance,"/user/hand/right",&hand))&&XR_SUCCEEDED(in.xrGetCurrentInteractionProfile(session,hand,&ps))&&ps.interactionProfile!=XR_NULL_PATH)
                in.xrPathToString(instance,ps.interactionProfile,sizeof st.profile,&n,st.profile);}
    }
    XrResult note(XrResult r) {last=r;if(r==XR_SESSION_LOSS_PENDING||r==XR_ERROR_SESSION_LOST||r==XR_ERROR_INSTANCE_LOST)fault=true;return r;}
    XrResult fail(XrResult r) {fault=true;return note(r);}
    bool nextSpaceGeneration() {
        if(spaceGeneration==std::numeric_limits<std::uint64_t>::max()){fail(XR_ERROR_LIMIT_REACHED);return false;}
        ++spaceGeneration;return true;
    }
    bool applySpaceChanges(XrTime time) {
        unsigned keep=0;
        for(unsigned i=0;i<pendingSpaceChangeCount;i++){
            if(pendingSpaceChanges[i]<=time){if(!nextSpaceGeneration())return false;}
            else pendingSpaceChanges[keep++]=pendingSpaceChanges[i];
        }
        pendingSpaceChangeCount=keep;return true;
    }
    void finishStop() {
        if(stopPending&&!active&&started) {
            XrResult r=xrEndSession(session);started=false;stopPending=false;
            if(XR_FAILED(r))fail(r);else note(r);
        }
    }
    // Never release an image which has not been successfully waited. A failed
    // wait gets one cleanup attempt; failure poisons this session, so the next
    // frame cannot reuse outstanding image ownership or submit an old eye.
    XrResult finish(bool rendered,bool *actuallySubmitted=nullptr,bool quadRendered=false,float physicalWidth=2,float distance=1.5f,const XrPosef *quadPose=nullptr,const XrView *heldViews=nullptr) {
        if(actuallySubmitted)*actuallySubmitted=false;
        XrResult first=XR_SUCCESS;
        for(auto &c:chains)if(c.acquired) {
            if(!c.waited) {
                XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};wi.timeout=XR_INFINITE_DURATION;
                XrResult r=xrWaitSwapchainImage(c.handle,&wi);
                if(XR_SUCCEEDED(r)&&r!=XR_TIMEOUT_EXPIRED){c.waited=true;note(r);}
                else {if(XR_SUCCEEDED(first))first=r==XR_TIMEOUT_EXPIRED?XR_ERROR_RUNTIME_FAILURE:r;fail(first);}
            }
            if(c.waited) {
                XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};XrResult r=xrReleaseSwapchainImage(c.handle,&ri);
                if(XR_SUCCEEDED(r)){c.acquired=c.waited=false;note(r);}
                else {if(XR_SUCCEEDED(first))first=r;fail(r);}
            }
        }
        XrCompositionLayerProjectionView views[2]{{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW},{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}};
        for(int e=0;e<2;++e) {
            const XrView &v=heldViews?heldViews[e]:frameViews[e];views[e].pose=v.pose;views[e].fov=v.fov;
            views[e].subImage.swapchain=chains[e].handle;
            views[e].subImage.imageRect.extent={static_cast<std::int32_t>(config[e].recommendedImageRectWidth),static_cast<std::int32_t>(config[e].recommendedImageRectHeight)};
        }
        XrCompositionLayerProjection projection{XR_TYPE_COMPOSITION_LAYER_PROJECTION};projection.space=space;projection.viewCount=2;projection.views=views;
        const XrCompositionLayerBaseHeader *layers[2]{};std::uint32_t layerCount=0;
        if(rendered&&canRender&&!fault&&!stopPending&&XR_SUCCEEDED(first))layers[layerCount++]=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&projection);
        XrCompositionLayerQuad quad{XR_TYPE_COMPOSITION_LAYER_QUAD};quad.space=viewSpace;quad.eyeVisibility=XR_EYE_VISIBILITY_BOTH;
        quad.layerFlags=XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;quad.pose.orientation.w=1;quad.pose.position.z=-distance;
        if(quadPose){quad.space=space;quad.pose=*quadPose;}
        quad.size={physicalWidth,quadWidth?physicalWidth*float(quadHeight)/float(quadWidth):physicalWidth};
        quad.subImage.swapchain=chains[2].handle;quad.subImage.imageRect.extent={static_cast<std::int32_t>(quadWidth),static_cast<std::int32_t>(quadHeight)};
        if(quadRendered&&quadWidth&&canRender&&!fault&&!stopPending&&XR_SUCCEEDED(first))layers[layerCount++]=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&quad);
        XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};end.displayTime=displayTime;end.environmentBlendMode=XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        end.layerCount=layerCount;end.layers=layerCount?layers:nullptr;
        active=false;activeToken=0;canRender=false;frameLocated=false;
        XrResult r=xrEndFrame(session,&end);if(XR_FAILED(r)){if(XR_SUCCEEDED(first))first=r;fail(r);}else {note(r);if(actuallySubmitted)*actuallySubmitted=end.layerCount!=0;}
        finishStop();return XR_FAILED(first)||first==XR_TIMEOUT_EXPIRED?note(first):note(r);
    }
    void destroySessionObjects() {
        // Destruction disposes unrecoverable images; an unsuccessful wait never
        // gets converted into an illegal release call merely for bookkeeping.
        if(active&&session&&xrEndFrame)finish(false);
        for(auto &c:chains) {
            if(c.handle&&xrDestroySwapchain)xrDestroySwapchain(c.handle);
            c=Chain{};
        }
        if(input.aimSpace&&xrDestroySpace)xrDestroySpace(input.aimSpace);input.aimSpace=XR_NULL_HANDLE;input.attached=false;input.state.valid=input.state.aimValid=false;
        if(viewSpace&&xrDestroySpace)xrDestroySpace(viewSpace);viewSpace=XR_NULL_HANDLE;
        if(space&&xrDestroySpace)xrDestroySpace(space);space=XR_NULL_HANDLE;
        if(session&&xrDestroySession)xrDestroySession(session);session=XR_NULL_HANDLE;
        if(device){device->Release();device=nullptr;}
        started=stopPending=active=canRender=frameLocated=false;activeToken=0;state=XR_SESSION_STATE_UNKNOWN;
        pendingSpaceChangeCount=0;havePredictedTime=false;lastPredictedTime=0;
    }
};
XrD3D11Bridge::XrD3D11Bridge(PFN_xrGetInstanceProcAddr f):p(new Impl){p->injected=f;}
XrD3D11Bridge::~XrD3D11Bridge(){shutdown();}
void XrD3D11Bridge::eyeSizes(std::uint32_t out[4])const{out[0]=p->recommendedRaw[0];out[1]=p->recommendedRaw[1];out[2]=p->config[0].recommendedImageRectWidth;out[3]=p->config[0].recommendedImageRectHeight;}
bool XrD3D11Bridge::setRenderScale(float scale,std::uint32_t cap){if(p->prepared||p->session||!std::isfinite(scale)||scale<.25f||scale>1.5f||cap<16||cap>8192)return false;p->renderScale=scale;p->renderCap=cap;return true;}
XrResult XrD3D11Bridge::enableQuad(std::uint32_t width,std::uint32_t height){auto&s=*p;if(!s.session||s.active||s.chains[2].handle||width<16||height<16||width>4096||height>4096)return s.note(XR_ERROR_CALL_ORDER_INVALID);auto&c=s.chains[2];
 XrSwapchainCreateInfo sc{XR_TYPE_SWAPCHAIN_CREATE_INFO};sc.usageFlags=XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT|XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;sc.format=s.format;sc.sampleCount=1;sc.width=width;sc.height=height;sc.faceCount=sc.arraySize=sc.mipCount=1;
 XrResult r=s.xrCreateSwapchain(s.session,&sc,&c.handle);if(XR_FAILED(r))return s.note(r);std::uint32_t count=0;r=s.xrEnumerateSwapchainImages(c.handle,0,&count,nullptr);if(XR_FAILED(r)||!count||count>64){s.xrDestroySwapchain(c.handle);c={};return s.note(XR_FAILED(r)?r:XR_ERROR_LIMIT_REACHED);}
 c.images.assign(count,{XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR});r=s.xrEnumerateSwapchainImages(c.handle,count,&count,reinterpret_cast<XrSwapchainImageBaseHeader*>(c.images.data()));if(XR_FAILED(r)||count!=c.images.size()){s.xrDestroySwapchain(c.handle);c={};return s.note(XR_FAILED(r)?r:XR_ERROR_RUNTIME_FAILURE);}for(const auto&i:c.images)if(!i.texture){s.xrDestroySwapchain(c.handle);c={};return s.note(XR_ERROR_RUNTIME_FAILURE);}s.quadWidth=width;s.quadHeight=height;return s.note(XR_SUCCESS);
}
XrResult XrD3D11Bridge::prepare(const char *appName,DeviceRequirements &out,const char *loaderPath,SwapchainColorPolicy policy) {
    out={};auto &s=*p;if(s.instance||s.prepared)return s.note(XR_ERROR_CALL_ORDER_INVALID);
    s.fault=false;s.getProc=s.injected;s.colorPolicy=policy;
    if(!s.getProc) {
        s.loader=LoadLibraryA(loaderPath?loaderPath:"openxr_loader.dll");
        if(!s.loader)return s.note(XR_ERROR_INITIALIZATION_FAILED);
        s.getProc=reinterpret_cast<PFN_xrGetInstanceProcAddr>(reinterpret_cast<void*>(GetProcAddress(s.loader,"xrGetInstanceProcAddr")));
        if(!s.getProc){shutdown();return s.note(XR_ERROR_FUNCTION_UNSUPPORTED);}
    }
#define LOAD_GLOBAL(name) do{XrResult r=s.load(XR_NULL_HANDLE,#name,s.name);if(XR_FAILED(r)){shutdown();return s.note(r);}}while(0)
    LOAD_GLOBAL(xrEnumerateInstanceExtensionProperties);LOAD_GLOBAL(xrCreateInstance);
#undef LOAD_GLOBAL
    std::uint32_t count=0;XrResult r=s.xrEnumerateInstanceExtensionProperties(nullptr,0,&count,nullptr);
    if(XR_FAILED(r)||count>4096){shutdown();return s.note(XR_FAILED(r)?r:XR_ERROR_LIMIT_REACHED);}
    std::vector<XrExtensionProperties> extensions(count,{XR_TYPE_EXTENSION_PROPERTIES});
    r=s.xrEnumerateInstanceExtensionProperties(nullptr,count,&count,extensions.data());
    if(XR_FAILED(r)){shutdown();return s.note(r);}
    bool found=false;for(auto &e:extensions)found|=!std::strcmp(e.extensionName,XR_KHR_D3D11_ENABLE_EXTENSION_NAME);
    if(!found){shutdown();return s.note(XR_ERROR_EXTENSION_NOT_PRESENT);}
    const char *extension=XR_KHR_D3D11_ENABLE_EXTENSION_NAME;
    XrInstanceCreateInfo ci{XR_TYPE_INSTANCE_CREATE_INFO};ci.enabledExtensionCount=1;ci.enabledExtensionNames=&extension;
    std::strncpy(ci.applicationInfo.applicationName,appName?appName:"NFS5 D3D11 VR",XR_MAX_APPLICATION_NAME_SIZE-1);
    std::strncpy(ci.applicationInfo.engineName,"NFS5 D3D11 bridge",XR_MAX_ENGINE_NAME_SIZE-1);ci.applicationInfo.apiVersion=XR_MAKE_VERSION(1,0,0);
    r=s.xrCreateInstance(&ci,&s.instance);if(XR_FAILED(r)){shutdown();return s.note(r);}
#define LOAD(name) do{r=s.load(s.instance,#name,s.name);if(XR_FAILED(r)){shutdown();return s.note(r);}}while(0)
    LOAD(xrDestroyInstance);LOAD(xrGetSystem);LOAD(xrEnumerateViewConfigurationViews);LOAD(xrEnumerateEnvironmentBlendModes);
    LOAD(xrGetD3D11GraphicsRequirementsKHR);LOAD(xrCreateSession);LOAD(xrDestroySession);LOAD(xrCreateReferenceSpace);LOAD(xrDestroySpace);LOAD(xrLocateSpace);
    LOAD(xrEnumerateSwapchainFormats);LOAD(xrCreateSwapchain);LOAD(xrDestroySwapchain);LOAD(xrEnumerateSwapchainImages);
    LOAD(xrPollEvent);LOAD(xrBeginSession);LOAD(xrEndSession);LOAD(xrWaitFrame);LOAD(xrBeginFrame);LOAD(xrLocateViews);LOAD(xrEndFrame);
    LOAD(xrAcquireSwapchainImage);LOAD(xrWaitSwapchainImage);LOAD(xrReleaseSwapchainImage);
#undef LOAD
    s.createInput();
    XrSystemGetInfo si{XR_TYPE_SYSTEM_GET_INFO};si.formFactor=XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    r=s.xrGetSystem(s.instance,&si,&s.system);if(XR_FAILED(r)){shutdown();return s.note(r);}
    XrGraphicsRequirementsD3D11KHR gr{XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR};
    r=s.xrGetD3D11GraphicsRequirementsKHR(s.instance,s.system,&gr);if(XR_FAILED(r)){shutdown();return s.note(r);}
    s.requirements={gr.adapterLuid,gr.minFeatureLevel};
    count=0;r=s.xrEnumerateViewConfigurationViews(s.instance,s.system,XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,0,&count,nullptr);
    if(XR_FAILED(r)||count!=2){shutdown();return s.note(XR_FAILED(r)?r:XR_ERROR_VIEW_CONFIGURATION_TYPE_UNSUPPORTED);}
    r=s.xrEnumerateViewConfigurationViews(s.instance,s.system,XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,2,&count,s.config);
    if(XR_FAILED(r)||count!=2){shutdown();return s.note(XR_FAILED(r)?r:XR_ERROR_VIEW_CONFIGURATION_TYPE_UNSUPPORTED);}
    for(auto &v:s.config)if(!v.recommendedImageRectWidth||!v.recommendedImageRectHeight||v.recommendedImageRectWidth>16384||v.recommendedImageRectHeight>16384){shutdown();return s.note(XR_ERROR_LIMIT_REACHED);}
    s.recommendedRaw[0]=s.config[0].recommendedImageRectWidth;s.recommendedRaw[1]=s.config[0].recommendedImageRectHeight;
    for(auto&v:s.config){v.recommendedImageRectWidth=std::max(16u,std::min(s.renderCap,static_cast<std::uint32_t>(std::lround(v.recommendedImageRectWidth*s.renderScale))));v.recommendedImageRectHeight=std::max(16u,std::min(s.renderCap,static_cast<std::uint32_t>(std::lround(v.recommendedImageRectHeight*s.renderScale))));}
    count=0;r=s.xrEnumerateEnvironmentBlendModes(s.instance,s.system,XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,0,&count,nullptr);
    if(XR_FAILED(r)||count>64){shutdown();return s.note(XR_FAILED(r)?r:XR_ERROR_LIMIT_REACHED);}
    std::vector<XrEnvironmentBlendMode> modes(count);r=s.xrEnumerateEnvironmentBlendModes(s.instance,s.system,XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,count,&count,modes.data());
    if(XR_FAILED(r)||std::find(modes.begin(),modes.end(),XR_ENVIRONMENT_BLEND_MODE_OPAQUE)==modes.end()){shutdown();return s.note(XR_FAILED(r)?r:XR_ERROR_ENVIRONMENT_BLEND_MODE_UNSUPPORTED);}
    s.prepared=true;out=s.requirements;return s.note(XR_SUCCESS);
}
XrResult XrD3D11Bridge::attach(ID3D11Device *device) {
    auto &s=*p;if(!s.prepared||s.session||s.fault)return s.note(XR_ERROR_CALL_ORDER_INVALID);
    if(!device)return s.note(XR_ERROR_GRAPHICS_DEVICE_INVALID);
    IDXGIDevice *dxgi=nullptr;IDXGIAdapter *adapter=nullptr;DXGI_ADAPTER_DESC desc{};
    HRESULT hr=device->QueryInterface(__uuidof(IDXGIDevice),reinterpret_cast<void**>(&dxgi));
    if(SUCCEEDED(hr)){hr=dxgi->GetAdapter(&adapter);dxgi->Release();}
    if(SUCCEEDED(hr)){hr=adapter->GetDesc(&desc);adapter->Release();}
    // SteamVR's virtual headset (tools/virtual_headset.py) names no graphics adapter: not asked for in that test.
    if(FAILED(hr)||(!forceRender()&&std::memcmp(&desc.AdapterLuid,&s.requirements.adapterLuid,sizeof(LUID)))||device->GetFeatureLevel()<s.requirements.minFeatureLevel)return s.note(XR_ERROR_GRAPHICS_DEVICE_INVALID);
    s.device=device;device->AddRef();
    // The runtime's client leaves a thread in d3d11.dll that is still there when the game unloads this driver at its end,
    // and d3d11.dll with it: the process then died in code no longer loaded (0xC0000005, exits with the headset only).
    {HMODULE kept=nullptr;GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN,L"d3d11.dll",&kept);}
    auto failAttach=[&](XrResult r){s.destroySessionObjects();return s.note(r);};
    XrGraphicsBindingD3D11KHR binding{XR_TYPE_GRAPHICS_BINDING_D3D11_KHR};binding.device=device;
    XrSessionCreateInfo ci{XR_TYPE_SESSION_CREATE_INFO};ci.next=&binding;ci.systemId=s.system;
    XrResult r=s.xrCreateSession(s.instance,&ci,&s.session);if(XR_FAILED(r))return failAttach(r);
    XrReferenceSpaceCreateInfo sp{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};sp.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_LOCAL;sp.poseInReferenceSpace.orientation.w=1;
    r=s.xrCreateReferenceSpace(s.session,&sp,&s.space);if(XR_FAILED(r))return failAttach(r);
    sp.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_VIEW;
    r=s.xrCreateReferenceSpace(s.session,&sp,&s.viewSpace);if(XR_FAILED(r))return failAttach(r);
    s.attachInput();
    std::uint32_t count=0;r=s.xrEnumerateSwapchainFormats(s.session,0,&count,nullptr);if(XR_FAILED(r)||count>4096)return failAttach(XR_FAILED(r)?r:XR_ERROR_LIMIT_REACHED);
    std::vector<std::int64_t> formats(count);r=s.xrEnumerateSwapchainFormats(s.session,count,&count,formats.data());if(XR_FAILED(r))return failAttach(r);
    // OpenXR interprets SRGB formats as encoded RGB and other formats as
    // linear. Copying the legacy encoded bits into an SRGB image preserves
    // their meaning; UNORM fallback needs explicit renderer linearization.
    std::vector<DXGI_FORMAT> preferred;
    if(s.colorPolicy!=SwapchainColorPolicy::LinearUnorm)preferred={DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,DXGI_FORMAT_B8G8R8A8_UNORM_SRGB};
    if(s.colorPolicy!=SwapchainColorPolicy::RequireSrgb){preferred.push_back(DXGI_FORMAT_R8G8B8A8_UNORM);preferred.push_back(DXGI_FORMAT_B8G8R8A8_UNORM);}
    s.format=0;for(auto f:preferred)if(std::find(formats.begin(),formats.end(),static_cast<std::int64_t>(f))!=formats.end()){s.format=f;break;}
    if(!s.format)return failAttach(XR_ERROR_SWAPCHAIN_FORMAT_UNSUPPORTED);
    for(int e=0;e<2;++e) {
        XrSwapchainCreateInfo sc{XR_TYPE_SWAPCHAIN_CREATE_INFO};sc.usageFlags=XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT|XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
        sc.format=s.format;sc.sampleCount=1;sc.width=s.config[e].recommendedImageRectWidth;sc.height=s.config[e].recommendedImageRectHeight;sc.faceCount=sc.arraySize=sc.mipCount=1;
        r=s.xrCreateSwapchain(s.session,&sc,&s.chains[e].handle);if(XR_FAILED(r))return failAttach(r);
        count=0;r=s.xrEnumerateSwapchainImages(s.chains[e].handle,0,&count,nullptr);if(XR_FAILED(r)||!count||count>64)return failAttach(XR_FAILED(r)?r:XR_ERROR_LIMIT_REACHED);
        s.chains[e].images.assign(count,{XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR});
        r=s.xrEnumerateSwapchainImages(s.chains[e].handle,count,&count,reinterpret_cast<XrSwapchainImageBaseHeader*>(s.chains[e].images.data()));if(XR_FAILED(r)||count!=s.chains[e].images.size())return failAttach(XR_FAILED(r)?r:XR_ERROR_RUNTIME_FAILURE);
        for(auto &image:s.chains[e].images)if(!image.texture)return failAttach(XR_ERROR_RUNTIME_FAILURE);
    }
    if(!s.nextSpaceGeneration())return failAttach(XR_ERROR_LIMIT_REACHED);
    return s.note(XR_SUCCESS);
}
XrResult XrD3D11Bridge::pollEvents() {
    auto &s=*p;if(!s.instance||!s.session)return s.note(XR_ERROR_CALL_ORDER_INVALID);
    for(unsigned n=0;n<64;++n) {
        XrEventDataBuffer ev{XR_TYPE_EVENT_DATA_BUFFER};XrResult r=s.xrPollEvent(s.instance,&ev);
        if(r==XR_EVENT_UNAVAILABLE){s.finishStop();return s.note(XR_SUCCESS);}
        if(XR_FAILED(r))return s.fail(r);
        if(ev.type==XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING){s.fault=true;return s.note(XR_SESSION_LOSS_PENDING);}
        if(ev.type==XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING){
            auto &change=*reinterpret_cast<XrEventDataReferenceSpaceChangePending*>(&ev);
            if(change.session!=s.session||change.referenceSpaceType!=XR_REFERENCE_SPACE_TYPE_LOCAL)continue;
            if(s.pendingSpaceChangeCount==s.pendingSpaceChanges.size())return s.fail(XR_ERROR_LIMIT_REACHED);
            s.pendingSpaceChanges[s.pendingSpaceChangeCount++]=change.changeTime;
            // An already-located frame is immutable. A late notification that
            // affects it suppresses its layer; the epoch is applied next begin.
            if(s.active&&s.frameLocated&&change.changeTime<=s.displayTime)s.canRender=false;
            continue;
        }
        if(ev.type!=XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED)continue;
        auto &change=*reinterpret_cast<XrEventDataSessionStateChanged*>(&ev);if(change.session!=s.session)continue;s.state=change.state;
        if(s.state==XR_SESSION_STATE_READY&&!s.started&&!s.fault) {
            XrSessionBeginInfo bi{XR_TYPE_SESSION_BEGIN_INFO};bi.primaryViewConfigurationType=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
            r=s.xrBeginSession(s.session,&bi);if(XR_FAILED(r))return s.fail(r);s.started=true;s.note(r);
        } else if(s.state==XR_SESSION_STATE_STOPPING) {s.stopPending=true;s.finishStop();}
        else if(s.state==XR_SESSION_STATE_LOSS_PENDING||s.state==XR_SESSION_STATE_EXITING)s.fault=true;
    }
    // Starting a frame with an undrained event stream could miss a due space
    // epoch. Bounded-work exhaustion is explicitly fail-closed.
    return s.fail(XR_ERROR_LIMIT_REACHED);
}
XrResult XrD3D11Bridge::beginFrame(Frame &out) {
    auto &s=*p;if(s.active)return s.note(XR_ERROR_CALL_ORDER_INVALID);out=Frame{};
    XrResult r=pollEvents();if(XR_FAILED(r)||s.fault)return s.note(XR_FAILED(r)?r:XR_ERROR_SESSION_LOST);
    if(!s.started||s.stopPending)return s.note(XR_ERROR_SESSION_NOT_RUNNING);
    XrFrameWaitInfo wi{XR_TYPE_FRAME_WAIT_INFO};XrFrameState fs{XR_TYPE_FRAME_STATE};LARGE_INTEGER w0,w1,wf;QueryPerformanceFrequency(&wf);QueryPerformanceCounter(&w0);
    s.frameDone(w0,wf,s.statPeriod);r=s.xrWaitFrame(s.session,&wi,&fs);QueryPerformanceCounter(&w1);
    { ULONG64 c=0;QueryThreadCycleTime(GetCurrentThread(),&c);s.lastCycles=c;s.lastWaitEnd=w1;if(XR_SUCCEEDED(r)&&fs.predictedDisplayPeriod>0)s.statPeriod=double(fs.predictedDisplayPeriod)/1e6; }
    s.waitSum+=double(w1.QuadPart-w0.QuadPart)*1000.0/double(wf.QuadPart);++s.waitFrames;if(XR_FAILED(r))return s.fail(r);s.note(r);
    XrFrameBeginInfo bi{XR_TYPE_FRAME_BEGIN_INFO};r=s.xrBeginFrame(s.session,&bi);if(XR_FAILED(r))return s.fail(r);s.note(r);
    {LARGE_INTEGER i0,i1;QueryPerformanceCounter(&i0);s.syncInput(fs.predictedDisplayTime);QueryPerformanceCounter(&i1);s.inputSum+=double(i1.QuadPart-i0.QuadPart)*1000.0/double(wf.QuadPart);}
    s.active=true;s.activeToken=++s.serial;s.displayTime=fs.predictedDisplayTime;s.canRender=(fs.shouldRender||forceRender())&&!s.fault;s.frameLocated=false;
    out.token=s.activeToken;out.predictedDisplayTime=fs.predictedDisplayTime;out.predictedDisplayPeriod=fs.predictedDisplayPeriod;
    auto abort=[&](XrResult error){s.finish(false);out=Frame{};return s.note(error);};
    // Events may arrive while WaitFrame blocks. Drain again before locating
    // either head or eyes; STOPPING is safe because this frame is now active.
    r=pollEvents();if(XR_FAILED(r))return abort(r);
    if(s.havePredictedTime&&fs.predictedDisplayTime<s.lastPredictedTime){s.fail(XR_ERROR_TIME_INVALID);return abort(XR_ERROR_TIME_INVALID);}
    s.havePredictedTime=true;s.lastPredictedTime=fs.predictedDisplayTime;
    if(!s.applySpaceChanges(fs.predictedDisplayTime))return abort(XR_ERROR_LIMIT_REACHED);
    out.spaceGeneration=s.spaceGeneration;
    s.canRender=s.canRender&&!s.fault&&!s.stopPending;
    if(!s.canRender)return s.note(XR_SUCCESS);
    XrViewLocateInfo li{XR_TYPE_VIEW_LOCATE_INFO};li.viewConfigurationType=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;li.displayTime=fs.predictedDisplayTime;li.space=s.space;
    XrViewState vs{XR_TYPE_VIEW_STATE};std::uint32_t count=0;r=s.xrLocateViews(s.session,&li,&vs,2,&count,s.frameViews);
    if(XR_FAILED(r)||count!=2){s.fail(XR_FAILED(r)?r:XR_ERROR_RUNTIME_FAILURE);return abort(XR_FAILED(r)?r:XR_ERROR_RUNTIME_FAILURE);}
    s.note(r);if(s.fault)return abort(XR_ERROR_SESSION_LOST);
    out.trackingFlags=vs.viewStateFlags;
    if((vs.viewStateFlags&(XR_VIEW_STATE_ORIENTATION_VALID_BIT|XR_VIEW_STATE_POSITION_VALID_BIT))!=(XR_VIEW_STATE_ORIENTATION_VALID_BIT|XR_VIEW_STATE_POSITION_VALID_BIT))return abort(XR_ERROR_POSE_INVALID);
    if(!validView(s.frameViews[0])||!validView(s.frameViews[1]))return abort(XR_ERROR_POSE_INVALID);
    XrSpaceLocation head{XR_TYPE_SPACE_LOCATION};
    r=s.xrLocateSpace(s.viewSpace,s.space,fs.predictedDisplayTime,&head);
    if(XR_FAILED(r)){s.fail(r);return abort(r);}s.note(r);if(s.fault)return abort(XR_ERROR_SESSION_LOST);
    const auto required=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT|XR_SPACE_LOCATION_POSITION_VALID_BIT;
    if((head.locationFlags&required)!=required||!validPose(head.pose))return abort(XR_ERROR_POSE_INVALID);
    out.headPose=head.pose;out.headLocationFlags=head.locationFlags;s.frameLocated=true;
    for(int e=0;e<2;++e) {
        auto &c=s.chains[e];XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};r=s.xrAcquireSwapchainImage(c.handle,&ai,&c.index);
        if(XR_FAILED(r)){s.fail(r);return abort(r);}c.acquired=true;s.note(r);
        XrSwapchainImageWaitInfo swi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};swi.timeout=XR_INFINITE_DURATION;r=s.xrWaitSwapchainImage(c.handle,&swi);
        if(XR_FAILED(r)||r==XR_TIMEOUT_EXPIRED){XrResult error=r==XR_TIMEOUT_EXPIRED?XR_ERROR_RUNTIME_FAILURE:r;s.fail(error);return abort(error);}c.waited=true;s.note(r);
        if(c.index>=c.images.size()){s.fail(XR_ERROR_RUNTIME_FAILURE);return abort(XR_ERROR_RUNTIME_FAILURE);}
        out.views[e]=s.frameViews[e];out.eyes[e]={c.images[c.index].texture,s.config[e].recommendedImageRectWidth,s.config[e].recommendedImageRectHeight,c.index,s.format};
    }
    if(s.chains[2].handle){auto&c=s.chains[2];XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};r=s.xrAcquireSwapchainImage(c.handle,&ai,&c.index);if(XR_FAILED(r)){s.fail(r);return abort(r);}c.acquired=true;
        XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};wi.timeout=XR_INFINITE_DURATION;r=s.xrWaitSwapchainImage(c.handle,&wi);if(XR_FAILED(r)||r==XR_TIMEOUT_EXPIRED){s.fail(XR_FAILED(r)?r:XR_ERROR_RUNTIME_FAILURE);return abort(s.last);}c.waited=true;
        if(c.index>=c.images.size())return abort(s.fail(XR_ERROR_RUNTIME_FAILURE));out.quad={c.images[c.index].texture,s.quadWidth,s.quadHeight,c.index,s.format};}
    if(s.fault)return abort(XR_ERROR_SESSION_LOST);
    if(forceRender())placeTestHead(out);
    out.shouldRender=true;return s.note(XR_SUCCESS);
}
const ControllerState &XrD3D11Bridge::controller() const {return p->input.state;}
XrResult XrD3D11Bridge::endFrame(Frame &frame,bool rendered,bool *actuallySubmitted,bool quadRendered,float quadWidth,float quadDistance,const XrPosef *quadPose,const XrView *heldViews) {
    if(actuallySubmitted)*actuallySubmitted=false;
    auto &s=*p;if(!s.active||!frame.token||frame.token!=s.activeToken)return s.note(XR_ERROR_CALL_ORDER_INVALID);
    // A change or STOPPING/LOSS event may arrive while either eye callback is
    // drawing. Retire the already-begun frame even if this final drain fails.
    const XrResult events=pollEvents();
    LARGE_INTEGER e0,e1,ef;QueryPerformanceCounter(&e0);
    const XrResult ended=s.finish(rendered&&frame.shouldRender&&XR_SUCCEEDED(events),actuallySubmitted,quadRendered&&frame.shouldRender&&XR_SUCCEEDED(events),quadWidth,quadDistance,quadPose,heldViews);
    QueryPerformanceCounter(&e1);QueryPerformanceFrequency(&ef);s.endSum+=double(e1.QuadPart-e0.QuadPart)*1000.0/double(ef.QuadPart);
    frame=Frame{};return s.note(XR_FAILED(events)?events:ended);
}
void XrD3D11Bridge::shutdown() {
    auto &s=*p;s.destroySessionObjects();if(s.instance&&s.xrDestroyInstance)s.xrDestroyInstance(s.instance);s.instance=XR_NULL_HANDLE;s.system=XR_NULL_SYSTEM_ID;
    if(s.loader)FreeLibrary(s.loader);s.loader=nullptr;s.getProc=nullptr;s.prepared=false;s.fault=false;s.requirements={};s.format=0;
#define CLEAR(name) s.name=nullptr
    CLEAR(xrEnumerateInstanceExtensionProperties);CLEAR(xrCreateInstance);CLEAR(xrDestroyInstance);CLEAR(xrGetSystem);
    CLEAR(xrEnumerateViewConfigurationViews);CLEAR(xrEnumerateEnvironmentBlendModes);CLEAR(xrGetD3D11GraphicsRequirementsKHR);
    CLEAR(xrCreateSession);CLEAR(xrDestroySession);CLEAR(xrCreateReferenceSpace);CLEAR(xrDestroySpace);CLEAR(xrLocateSpace);CLEAR(xrEnumerateSwapchainFormats);
    CLEAR(xrCreateSwapchain);CLEAR(xrDestroySwapchain);CLEAR(xrEnumerateSwapchainImages);CLEAR(xrPollEvent);CLEAR(xrBeginSession);CLEAR(xrEndSession);
    CLEAR(xrWaitFrame);CLEAR(xrBeginFrame);CLEAR(xrLocateViews);CLEAR(xrEndFrame);CLEAR(xrAcquireSwapchainImage);CLEAR(xrWaitSwapchainImage);CLEAR(xrReleaseSwapchainImage);
#undef CLEAR
}
bool XrD3D11Bridge::running()const{return p->started&&!p->fault;}
bool XrD3D11Bridge::restartRequired()const{return p->fault;}
bool XrD3D11Bridge::frameActive()const{return p->active;}
XrSessionState XrD3D11Bridge::sessionState()const{return p->state;}
double XrD3D11Bridge::takeWaitMs(unsigned&frames,double*inputMs,double*endMs){frames=p->waitFrames;const double n=frames?double(frames):1.0,ms=p->waitSum/n;if(inputMs)*inputMs=p->inputSum/n;if(endMs)*endMs=p->endSum/n;p->waitSum=p->inputSum=p->endSum=0;p->waitFrames=0;return frames?ms:0;}
void XrD3D11Bridge::takeFrameStats(FrameStats&out){auto&s=*p;out=FrameStats{};out.frames=s.statFrames;out.late=s.statLate;out.periodMs=s.statPeriod;out.maxMs=s.statMax;
    if(s.statFrames){const double n=s.statFrames;out.runMs=s.statRun/n;out.blockedMs=s.statBlocked/n;
        const auto at=[&](double q){const unsigned want=unsigned(std::ceil(q*n));unsigned sum=0;for(unsigned b=0;b<256;++b){sum+=s.frameHist[b];if(sum>=want)return (b+0.5)/10.0;}return 25.5;};
        out.p50=at(.5);out.p90=at(.9);out.p99=at(.99);}
    if(s.statLate){out.lateRunMs=s.statLateRun/s.statLate;out.lateBlockedMs=s.statLateBlocked/s.statLate;}
    std::fill(std::begin(s.frameHist),std::end(s.frameHist),0u);s.statFrames=s.statLate=0;s.statMax=s.statRun=s.statBlocked=s.statLateRun=s.statLateBlocked=0;}
bool XrD3D11Bridge::forceRender(){static const bool on=GetEnvironmentVariableW(L"NFS5_XR_FORCE_RENDER",nullptr,0)>0;return on;}
XrResult XrD3D11Bridge::lastResult()const{return p->last;}
}
