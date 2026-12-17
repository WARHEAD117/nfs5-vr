#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace nfi_link {
inline constexpr std::uint32_t WireVersion=1;
inline constexpr std::uint32_t ObjectVtable=0x5B3CF0;
inline constexpr std::uint32_t SubmitSlot=0x5B3CF4, SubmitMethod=0x450DE0;
inline constexpr std::uint32_t DrawSlot=0x5B3CF8, DrawMethod=0x450CA0;
inline constexpr std::uint32_t AlternativeSlot=0x5B3CFC, AlternativeMethod=0x450D10;
enum Flag:std::uint32_t {
 MainOwned=1, KnownDraw=2, PayloadMatches=4, EnqueueMatched=8,
 SubmitFromVisibility=16, ProgramNested=32, AfterStable=64
};
#pragma pack(push,4)
// Self-contained little-endian wire POD. Game pointers are x86 addresses, never
// dereferenced by this header. All serials are capture-local, never timestamps.
struct ObjectLinkSnapshot {
 std::uint32_t version{WireVersion},bytes{112},flags{},thread{};
 std::uint64_t captureId{},mainSerial{},drawSerial{},submitSerial{},queueSerial{};
 std::uint32_t frame{},object{},objectVtable{},item{},payload{},node{},resource{},
  sortKey{},payloadFlag{},drawMethod{},returnAddress{},queueClass{},sourceProgram{},reserved{};
};
struct QueuePayload {
 std::uint32_t resource{},object{};
 std::uint8_t flag{},padding9{};
 std::uint16_t item{};
 std::uint32_t sortKey{};
};
#pragma pack(pop)
static_assert(sizeof(ObjectLinkSnapshot)==112);
static_assert(sizeof(QueuePayload)==16);
static_assert(std::is_trivially_copyable_v<ObjectLinkSnapshot>);
inline bool samePayload(const QueuePayload&a,const QueuePayload&b) noexcept {
 // 466DB0 copies semantic fields individually: byte+9 is deliberately ignored.
 return a.resource==b.resource&&a.object==b.object&&a.flag==b.flag&&
  a.item==b.item&&a.sortKey==b.sortKey;
}
inline bool visibilityReturn(std::uint32_t r) noexcept {
 return r==0x47FA29||r==0x47FA5E||r==0x47FABB;
}
inline std::uint32_t queueClass(std::uint32_t r) noexcept {
 return r==0x4668E6?1:r==0x4666E9?2:r==0x46672E?3:r==0x466769?4:0;
}
inline std::uint32_t allocationQueue(std::uint32_t call) noexcept {
 switch(call){
  case 0x466956:case 0x466971:return 1;
  case 0x466A26:case 0x466A41:return 2;
  case 0x466AF6:case 0x466B11:return 3;
  case 0x466BC6:case 0x466BE1:return 4;
  default:return 0;
 }
}
struct Pass {
 std::uint64_t captureId{},mainSerial{};
 std::uint32_t thread{},frame{};
 bool valid()const noexcept{return captureId&&mainSerial&&thread&&frame;}
};
struct DrawInput {
 std::uint64_t serial{};
 std::uint32_t object{},vtable{},item{},payloadAddress{},method{},returnAddress{};
 QueuePayload payload{};
 bool readable{};
};
inline ObjectLinkSnapshot makeSnapshot(const Pass&p,const DrawInput&d) noexcept {
 ObjectLinkSnapshot s{};
 s.captureId=p.captureId;s.mainSerial=p.mainSerial;s.thread=p.thread;s.frame=p.frame;
 s.drawSerial=d.serial;s.object=d.object;s.objectVtable=d.vtable;s.item=d.item;
 s.payload=d.payloadAddress;s.resource=d.payload.resource;s.sortKey=d.payload.sortKey;
 s.payloadFlag=d.payload.flag;s.drawMethod=d.method;s.returnAddress=d.returnAddress;
 s.queueClass=queueClass(d.returnAddress);
 if(p.valid())s.flags|=MainOwned;
 if(d.vtable==ObjectVtable&&d.method==DrawMethod&&s.queueClass&&s.queueClass!=4&&d.serial)
  s.flags|=KnownDraw;
 if(d.readable&&d.payloadAddress>=16&&d.payloadAddress<=0xFFFFFFF0u&&d.object&&
    d.item<=0xFFFFu&&d.object==d.payload.object&&d.item==d.payload.item){
  s.node=d.payloadAddress-16;s.flags|=PayloadMatches;
 }
 return s;
}
inline bool sameDraw(const ObjectLinkSnapshot&a,const ObjectLinkSnapshot&b) noexcept {
 return a.version==WireVersion&&b.version==WireVersion&&a.bytes==112&&b.bytes==112&&
  a.captureId==b.captureId&&a.mainSerial==b.mainSerial&&a.thread==b.thread&&a.frame==b.frame&&
  a.drawSerial==b.drawSerial&&a.object==b.object&&a.objectVtable==b.objectVtable&&
  a.item==b.item&&a.payload==b.payload&&a.node==b.node&&a.resource==b.resource&&
  a.sortKey==b.sortKey&&a.payloadFlag==b.payloadFlag&&a.drawMethod==b.drawMethod&&
  a.returnAddress==b.returnAddress&&a.queueClass==b.queueClass;
}
inline bool bindProgram(ObjectLinkSnapshot&s,std::uint32_t program) noexcept {
 if(program&&(s.flags&(MainOwned|KnownDraw|PayloadMatches))==(MainOwned|KnownDraw|PayloadMatches)){
  s.sourceProgram=program;s.flags|=ProgramNested;return true;
 }
 return false;
}
inline bool markAfter(ObjectLinkSnapshot&s,const ObjectLinkSnapshot&after) noexcept {
 if(sameDraw(s,after)){s.flags|=AfterStable;return true;}return false;
}
inline bool certified(const ObjectLinkSnapshot&s,bool requireVisibility=true) noexcept {
 constexpr std::uint32_t base=MainOwned|KnownDraw|PayloadMatches|EnqueueMatched|ProgramNested|AfterStable;
 return s.version==WireVersion&&s.bytes==112&&s.reserved==0&&s.sourceProgram&&s.drawSerial&&
  s.captureId&&s.mainSerial&&s.thread&&s.frame&&!(s.flags&~127u)&&
  s.object&&s.objectVtable==ObjectVtable&&
  s.item<=0xFFFFu&&s.payload>=16&&s.payload<=0xFFFFFFF0u&&s.node==s.payload-16&&
  s.drawMethod==DrawMethod&&s.queueClass&&s.queueClass<4&&s.queueClass==queueClass(s.returnAddress)&&
  s.queueSerial&&s.submitSerial&&(s.flags&base)==base&&
  (!requireVisibility||(s.flags&SubmitFromVisibility));
}
// The collector supplies one instance owned by its render thread (or actual TLS).
// Every hooked draw, including unsupported callers, MUST enter and leave to
// shadow a parent scope. Overflow poisons current() until scopes unwind.
template<std::size_t Capacity=32> class ScopeStack {
 static_assert(Capacity>0);
 ObjectLinkSnapshot stack_[Capacity]{};
 std::uint32_t depth_{};
public:
 std::uint32_t enter(const ObjectLinkSnapshot&s) noexcept {
  if(depth_==UINT32_MAX)return 0;
  ++depth_;if(depth_<=Capacity)stack_[depth_-1]=s;return depth_;
 }
 bool leave(std::uint32_t token) noexcept {
  if(!token||token!=depth_){depth_=0;return false;}
  --depth_;return true;
 }
 ObjectLinkSnapshot current()const noexcept {
  return depth_&&depth_<=Capacity?stack_[depth_-1]:ObjectLinkSnapshot{};
 }
 std::uint32_t depth()const noexcept{return depth_;}
 void reset()noexcept{depth_=0;}
};
struct Reader {
 void* user{};
 bool(*read)(void*,std::uint32_t,void*,std::size_t) noexcept{};
 bool copy(std::uint32_t a,void*out,std::size_t n)const noexcept {
  return read&&a&&n&&n<=0x100000000ull-a&&read(user,a,out,n);
 }
};
struct Token {std::uint64_t serial{};std::uint32_t depth{},kind{};};
#pragma pack(push,4)
struct SubmitEvent {
 std::uint64_t serial{};std::uint32_t object{},item{},distanceBits{},returnAddress{};
 std::uint32_t eligible{};
};
struct AllocationEvent {
 std::uint64_t serial{},submitSerial{};
 std::uint32_t callsite{},node{},queueClass{};
 QueuePayload payload{};
 std::uint32_t eligible{},visibility{};
};
#pragma pack(pop)
static_assert(sizeof(SubmitEvent)==28&&sizeof(AllocationEvent)==52);
// No process reads, heap allocations, hooks, or original calls are performed by
// State. Reader is collector-owned bounded memory-copy; false means no evidence.
// One instance per render owner/TLS. Collector must serialize this instance.
template<std::size_t QueueCapacity=4096,std::size_t DepthCapacity=32> class State {
 static_assert(QueueCapacity&&DepthCapacity&&DepthCapacity<=UINT32_MAX);
 Pass pass_{};
 std::uint64_t serial_{};
 std::uint32_t submitDepth_{},drawDepth_{},allocDepth_{},queueCount_{};
 bool poisoned_{};
 SubmitEvent submits_[DepthCapacity]{};
 ObjectLinkSnapshot draws_[DepthCapacity]{};
 AllocationEvent pending_[DepthCapacity]{},queue_[QueueCapacity]{};
 std::uint64_t next()noexcept {
  if(serial_==UINT64_MAX){poisoned_=true;return 0;}return ++serial_;
 }
 bool objectType(std::uint32_t object,Reader r)const noexcept {
  std::uint32_t v{};return r.copy(object,&v,4)&&v==ObjectVtable;
 }
 static bool room(std::uint32_t&depth)noexcept {
  if(depth==UINT32_MAX)return false;++depth;return true;
 }
 bool check(Token t,std::uint32_t kind,std::uint32_t depth)noexcept {
  if(!t.serial||t.kind!=kind||!t.depth||t.depth!=depth){poisoned_=true;return false;}
  return true;
 }
public:
 bool beginPass(Pass p)noexcept {
  if(submitDepth_||drawDepth_||allocDepth_){poisoned_=true;return false;}
  if(!p.valid()){pass_={};poisoned_=true;return false;}
  pass_=p;queueCount_=0;poisoned_=false;return true;
 }
 bool endPass()noexcept {
  const bool ok=pass_.valid()&&!poisoned_&&!submitDepth_&&!drawDepth_&&!allocDepth_;
  pass_={};if(!ok)poisoned_=true;return ok;
 }
 bool poisoned()const noexcept{return poisoned_;}
 Token beginSubmit(std::uint32_t ecx,const std::uint32_t*args,
                   std::uint32_t returnAddress,Reader r)noexcept {
  if(!room(submitDepth_)){poisoned_=true;return {};}
  Token t{next(),submitDepth_,1};
  if(submitDepth_>DepthCapacity)return t;
  auto&s=submits_[submitDepth_-1];s={};s.serial=t.serial;s.object=ecx;
  s.returnAddress=returnAddress;
  if(args){s.item=args[0];s.distanceBits=args[1];}
  s.eligible=!poisoned_&&pass_.valid()&&args&&s.item<=0xFFFFu&&objectType(ecx,r);
  return t;
 }
 bool endSubmit(Token t,std::uint32_t originalReturnAddress)noexcept {
  if(!check(t,1,submitDepth_))return false;
  bool ok=true;
  if(submitDepth_<=DepthCapacity){const auto&s=submits_[submitDepth_-1];
   ok=s.serial==t.serial&&s.returnAddress==originalReturnAddress;}
  --submitDepth_;if(!ok)poisoned_=true;return ok;
 }
 SubmitEvent currentSubmit()const noexcept {
  return !poisoned_&&submitDepth_&&submitDepth_<=DepthCapacity?
    submits_[submitDepth_-1]:SubmitEvent{};
 }
 Token beginAllocation(std::uint32_t callsite,std::uint32_t payloadAddress,Reader r)noexcept {
  if(!room(allocDepth_)){poisoned_=true;return {};}
  Token t{next(),allocDepth_,3};if(allocDepth_>DepthCapacity)return t;
  auto&e=pending_[allocDepth_-1];e={};e.serial=t.serial;e.callsite=callsite;
  e.queueClass=allocationQueue(callsite);const auto s=currentSubmit();
  e.submitSerial=s.serial;e.visibility=visibilityReturn(s.returnAddress);
  e.eligible=!poisoned_&&pass_.valid()&&s.eligible&&e.queueClass&&
   r.copy(payloadAddress,&e.payload,sizeof(e.payload))&&e.payload.object==s.object&&e.payload.item==s.item;
  return t;
 }
 AllocationEvent endAllocation(Token t,std::uint32_t node,Reader r)noexcept {
  AllocationEvent out{};if(!check(t,3,allocDepth_))return out;
  if(allocDepth_<=DepthCapacity){out=pending_[allocDepth_-1];
   QueuePayload after{};const auto s=currentSubmit();out.node=node;
   out.eligible=out.eligible&&!poisoned_&&out.serial==t.serial&&s.eligible&&
    s.serial==out.submitSerial&&node&&node<=0xFFFFFFDFu&&
    r.copy(node+16,&after,sizeof(after))&&samePayload(out.payload,after);
   if(out.eligible){
    for(std::uint32_t i=0;i<queueCount_;++i)if(queue_[i].node==node){
     queue_[i].eligible=false;out.eligible=false;break;
    }
    if(queueCount_==QueueCapacity)out.eligible=false;
    if(out.eligible)queue_[queueCount_++]=out;
   }
  }
  --allocDepth_;return out;
 }
 Token beginDraw(std::uint32_t ecx,const std::uint32_t*args,
                 std::uint32_t returnAddress,Reader r)noexcept {
  if(!room(drawDepth_)){poisoned_=true;return {};}
  Token t{next(),drawDepth_,2};if(drawDepth_>DepthCapacity)return t;
  DrawInput d{};d.serial=t.serial;d.object=ecx;d.returnAddress=returnAddress;d.method=DrawMethod;
  if(args){d.item=args[0];d.payloadAddress=args[1];}
  const bool vt=r.copy(ecx,&d.vtable,4);
  d.readable=vt&&args&&r.copy(d.payloadAddress,&d.payload,sizeof(d.payload));
  auto&s=draws_[drawDepth_-1];s=makeSnapshot(poisoned_?Pass{}:pass_,d);
  if((s.flags&(MainOwned|KnownDraw|PayloadMatches))==(MainOwned|KnownDraw|PayloadMatches)){
   for(std::uint32_t i=0;i<queueCount_;++i){const auto&e=queue_[i];
    if(e.eligible&&e.node==s.node&&e.queueClass==s.queueClass&&samePayload(e.payload,d.payload)){
     s.submitSerial=e.submitSerial;s.queueSerial=e.serial;s.flags|=EnqueueMatched;
     if(e.visibility)s.flags|=SubmitFromVisibility;break;
    }
   }
  }
  return t;
 }
 ObjectLinkSnapshot currentLink(std::uint32_t program,Reader r)const noexcept {
  if(poisoned_||!pass_.valid()||!drawDepth_||drawDepth_>DepthCapacity)return {};
  auto s=draws_[drawDepth_-1];
  QueuePayload now{};std::uint32_t vt{};
  if(r.copy(s.object,&vt,4)&&vt==s.objectVtable&&
     r.copy(s.payload,&now,sizeof(now))&&now.object==s.object&&now.item==s.item&&
     now.resource==s.resource&&now.sortKey==s.sortKey&&now.flag==s.payloadFlag)
   s.flags|=AfterStable;
  else s.flags&=~(PayloadMatches|EnqueueMatched|AfterStable);
  bindProgram(s,program);return s;
 }
 ObjectLinkSnapshot endDraw(Token t,std::uint32_t originalReturnAddress,Reader r)noexcept {
  if(!check(t,2,drawDepth_))return {};
  auto out=currentLink(0,r);
  if(drawDepth_<=DepthCapacity&&
     (draws_[drawDepth_-1].drawSerial!=t.serial||draws_[drawDepth_-1].returnAddress!=originalReturnAddress)){
   poisoned_=true;out={};
  }
  --drawDepth_;return out;
 }
};
struct SourceBinding {
 std::uint64_t captureId{},mainSerial{},drawWitness{},sourceBlockSerial{};
 std::uint32_t frame{},thread{},program{},attributeNode{};
};
enum class BindingResult:std::uint32_t {Certified,MissingEvidence,ChangedScope,MismatchedSource};
inline BindingResult authorize(const ObjectLinkSnapshot&pre,const ObjectLinkSnapshot&post,
                              const SourceBinding&b)noexcept {
 if(!certified(pre)||!certified(post))return BindingResult::MissingEvidence;
 if(!sameDraw(pre,post)||pre.submitSerial!=post.submitSerial||pre.queueSerial!=post.queueSerial)
  return BindingResult::ChangedScope;
 if(!b.drawWitness||!b.sourceBlockSerial||!b.program||!b.attributeNode||
    b.captureId!=pre.captureId||b.mainSerial!=pre.mainSerial||b.frame!=pre.frame||
    b.thread!=pre.thread||b.program!=pre.sourceProgram||b.program!=post.sourceProgram)
  return BindingResult::MismatchedSource;
 return BindingResult::Certified;
}
inline BindingResult authorize(const ObjectLinkSnapshot&pre,const ObjectLinkSnapshot&post,
                              const SourceBinding&b,const Pass&expected)noexcept {
 if(!expected.valid()||b.captureId!=expected.captureId||b.mainSerial!=expected.mainSerial||
    b.thread!=expected.thread||b.frame!=expected.frame)return BindingResult::MismatchedSource;
 return authorize(pre,post,b);
}
inline bool authorizeEvents(const ObjectLinkSnapshot&s,
 const SubmitEvent*submits,std::size_t submitCount,
 const AllocationEvent*allocations,std::size_t allocationCount)noexcept {
 if(!certified(s)||!submits||!allocations||submitCount>65536||allocationCount>65536)return false;
 const SubmitEvent*sub=nullptr;const AllocationEvent*alloc=nullptr;
 for(std::size_t i=0;i<submitCount;++i)if(submits[i].serial==s.submitSerial){
  if(sub)return false;sub=&submits[i];
 }
 for(std::size_t i=0;i<allocationCount;++i)if(allocations[i].serial==s.queueSerial){
  if(alloc)return false;alloc=&allocations[i];
 }
 return sub&&alloc&&sub->eligible==1&&alloc->eligible==1&&alloc->visibility==1&&
  visibilityReturn(sub->returnAddress)&&sub->object==s.object&&sub->item==s.item&&
  alloc->submitSerial==sub->serial&&alloc->node==s.node&&alloc->queueClass==s.queueClass&&
  allocationQueue(alloc->callsite)==s.queueClass&&alloc->payload.object==s.object&&
  alloc->payload.item==s.item&&alloc->payload.resource==s.resource&&
  alloc->payload.sortKey==s.sortKey&&alloc->payload.flag==s.payloadFlag;
}
} // namespace nfi_link
