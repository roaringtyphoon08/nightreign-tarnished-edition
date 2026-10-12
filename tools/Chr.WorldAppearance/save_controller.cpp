#include "save_controller.h"
#include "hero_identity.h"
#include "../Chr.AppearanceStore/json_internal.h"
#include <cstring>
#include <limits>

namespace chr::world {
using namespace appearance::detail;
#ifdef CHR_SAVE_CONTROLLER_TEST
void (*workerTestHook)(WorkerBoundary)=nullptr;
#define BOUNDARY(x) do{if(workerTestHook)workerTestHook(WorkerBoundary::x);}while(false)
#else
#define BOUNDARY(x) do{}while(false)
#endif
namespace {
bool SameOwner(const Owner& a,const Owner& b)noexcept{return a.actor==b.actor&&a.actorGeneration==b.actorGeneration&&a.worldData==b.worldData&&a.sourceData==b.sourceData&&a.hero==b.hero&&a.preset==b.preset&&a.local==b.local;}
bool SameCurrent(const Owner& a,const Owner& b)noexcept{return SameOwner(a,b)&&a.resourceGeneration==b.resourceGeneration;}
bool NativeOwner(const Owner& o)noexcept{return o.local&&o.hero!=11&&o.preset!=51000&&o.actor&&o.actorGeneration&&o.worldData&&o.sourceData==o.worldData&&o.resourceGeneration;}
std::string Name(const AppearanceValue& value){std::string result;for(std::size_t i=0;i<value.nameUnits;++i){std::uint32_t c=value.name[i];if(c>=0xd800&&c<=0xdbff){auto low=value.name[++i];c=0x10000+((c-0xd800)<<10)+(low-0xdc00);}Utf8(result,c);}return result;}
void SetName(AppearanceValue& value,const std::string& text){std::size_t p=0;while(p<text.size()){auto cp=Codepoint(text,p);if(cp>0xffff){Require(value.nameUnits+2<=64,"Stored name exceeds native DTO");cp-=0x10000;value.name[value.nameUnits++]=static_cast<char16_t>(0xd800+(cp>>10));value.name[value.nameUnits++]=static_cast<char16_t>(0xdc00+(cp&1023));}else{Require(value.nameUnits<64,"Stored name exceeds native DTO");value.name[value.nameUnits++]=static_cast<char16_t>(cp);}}}
std::optional<AppearanceValue> Stored(const appearance::Snapshot& snap,std::string& character){
    auto root=Parser(snap.json).Parse();const auto& slot=Field(root,"slots").array[0];if(slot.kind==Json::Null)return std::nullopt;
    const auto& c=Field(slot,"character");character=Dump(c);const auto& a=Field(c,"appearance");if(a.kind==Json::Null)return std::nullopt;
    AppearanceValue v{};auto hex=Text(Field(a,"face_hex"));Require(LowerHex(hex,576),"Stored FACE size invalid");auto n=[](char x){return x<='9'?x-'0':x-'a'+10;};for(std::size_t i=0;i<288;++i)v.face[i]=static_cast<std::uint8_t>((n(hex[2*i])<<4)|n(hex[2*i+1]));v.bodyType=Text(Field(a,"body_type"))=="A"?0u:1u;SetName(v,Text(Field(c,"name")));Require(Valid(v),"Stored appearance DTO invalid");return v;
}
}
bool Qualified(const Owner& o)noexcept{return o.local&&chr::world::hero::IsCustom(o.hero,o.preset)&&o.actor&&o.actorGeneration&&o.worldData&&o.sourceData==o.worldData&&o.resourceGeneration;}
bool Valid(const AppearanceValue& v)noexcept{
    if(v.bodyType>1||v.nameUnits==0||v.nameUnits>64||v.name[v.nameUnits]!=0)return false;
    constexpr std::uint8_t header[]{'F','A','C','E',4,0,0,0,32,1,0,0};if(std::memcmp(v.face.data(),header,12))return false;
    std::size_t scalars=0;bool visible=false;for(std::size_t i=0;i<v.nameUnits;++i){std::uint32_t c=v.name[i];if(c<32||c==127)return false;if(c>=0xd800&&c<=0xdbff){if(++i>=v.nameUnits||v.name[i]<0xdc00||v.name[i]>0xdfff)return false;c=0x10000+((c-0xd800)<<10)+(v.name[i]-0xdc00);}else if(c>=0xdc00&&c<=0xdfff)return false;if(!Space(c))visible=true;if(++scalars>32)return false;}for(std::size_t i=v.nameUnits;i<v.name.size();++i)if(v.name[i])return false;return visible;
}
bool Equal(const AppearanceValue& a,const AppearanceValue& b)noexcept{return a.face==b.face&&a.bodyType==b.bodyType&&a.nameUnits==b.nameUnits&&a.name==b.name;}
SaveController::SaveController(appearance::Store& store,std::string seed):store_(store),seed_(std::move(seed)){}
void SaveController::Adopt(const appearance::Snapshot& snapshot){
    std::string character=seed_;auto value=Stored(snapshot,character);saved_=snapshot;characterJson_=std::move(character);
    {std::int32_t armor[4]{-1,-1,-1,-1};
     try{auto parsed=Parser(characterJson_).Parse();const auto& chosen=Field(parsed,"armor");
         if(chosen.kind==Json::Object){std::size_t i=0;for(auto key:{"head","body","arms","legs"}){const auto& v=Field(chosen,key);
             if(v.kind==Json::Integer&&v.integer>=0&&v.integer<=INT32_MAX)armor[i]=static_cast<std::int32_t>(v.integer);++i;}}
     }catch(...){for(auto& v:armor)v=-1;}
     for(std::size_t i=0;i<4;++i)armor_[i].store(armor[i],std::memory_order_release);}
    std::lock_guard<std::mutex> lock(mutex_);committed_=value;status_.hasCommittedAppearance=value.has_value();status_.revision=snapshot.revision;
}
bool SaveController::GetArmor(std::int32_t (&output)[4]) const noexcept{
    bool any=false;for(std::size_t i=0;i<4;++i){output[i]=armor_[i].load(std::memory_order_acquire);any=any||output[i]>=0;}return any;
}
bool SaveController::WorkerLoad(){
    std::lock_guard<std::mutex> worker(workerMutex_);{std::lock_guard<std::mutex> lock(mutex_);if(status_.phase!=Phase::Unloaded)return false;}
    try{Adopt(store_.Read());std::lock_guard<std::mutex> lock(mutex_);status_.phase=world_&&committed_?Phase::RestoreQueued:Phase::Idle;return true;}
    catch(...){std::lock_guard<std::mutex> lock(mutex_);status_.phase=Phase::Fault;status_.failure=Failure::Load;return false;}
}
bool SaveController::ObserveWorld(const Owner& owner,const AppearanceValue& value)noexcept{
    std::lock_guard<std::mutex> lock(mutex_);
    if(!Qualified(owner)||!Valid(value)){
        // This entry point represents the adapter's current LOCAL actor, not
        // arbitrary scene actors. Refusing a native role must retire old custom
        // admission rather than leave its last mailbox eligible.
        if(owner.local&&owner.actor&&status_.phase!=Phase::Fault){world_.reset();status_.worldPresent=false;request_.reset();ack_.reset();status_.requestId=0;status_.requestDelivered=false;
            if(status_.phase!=Phase::Committing&&status_.phase!=Phase::Unloaded)status_.phase=dirtyEditor_?Phase::CancelQueued:Phase::Idle;}
        return false;
    }
    if(status_.phase==Phase::Fault)return false;const bool changed=!world_||!SameOwner(*world_,owner);
    if(world_&&!changed&&owner.resourceGeneration<world_->resourceGeneration)return false;
    if(changed&&world_&&status_.phase!=Phase::Committing){request_.reset();ack_.reset();status_.requestId=0;status_.requestDelivered=false;
        if(dirtyEditor_)status_.phase=Phase::CancelQueued;else if(status_.phase!=Phase::Unloaded)status_.phase=committed_?Phase::RestoreQueued:Phase::Idle;}
    world_=owner;observed_=value;status_.worldPresent=true;
    if(changed&&status_.phase==Phase::Idle&&committed_)status_.phase=Phase::RestoreQueued;
    return true;
}
bool SaveController::RetireWorld(std::uint64_t actor,std::uint64_t generation)noexcept{
    std::lock_guard<std::mutex> lock(mutex_);if(!world_||world_->actor!=actor||world_->actorGeneration!=generation)return false;
    world_.reset();status_.worldPresent=false;request_.reset();ack_.reset();status_.requestId=0;status_.requestDelivered=false;
    if(status_.phase!=Phase::Committing&&status_.phase!=Phase::Fault&&status_.phase!=Phase::Unloaded)status_.phase=dirtyEditor_?Phase::CancelQueued:Phase::Idle;return true;
}
bool SaveController::RememberNativeBaseline(const Owner& owner,const AppearanceValue& value)noexcept{
    if(!NativeOwner(owner)||!Valid(value))return false;std::lock_guard<std::mutex> lock(mutex_);
    if(world_||dirtyEditor_||status_.phase!=Phase::Idle)return false;nativeBaselineOwner_=owner;nativeBaseline_=value;return true;
}
bool SaveController::ReadNativeBaseline(const Owner& owner,AppearanceValue& output)const noexcept{
    if(!NativeOwner(owner))return false;std::lock_guard<std::mutex> lock(mutex_);
    if(!nativeBaselineOwner_||nativeBaselineOwner_->hero!=owner.hero||nativeBaselineOwner_->preset!=owner.preset)return false;output=nativeBaseline_;return true;
}
bool SaveController::OpenEditor(std::uint64_t epoch,const Owner& owner,const AppearanceValue& value)noexcept{
    if(!epoch||!Qualified(owner)||!Valid(value))return false;std::lock_guard<std::mutex> lock(mutex_);
    if(status_.phase!=Phase::Idle||epoch<=lastEditorEpoch_||!world_||!SameCurrent(owner,*world_))return false;
    lastEditorEpoch_=epoch;status_.editorEpoch=epoch;status_.phase=Phase::Editing;status_.failure=Failure::None;entry_=value;final_=value;dirtyEditor_=true;return true;
}
bool SaveController::CancelLocked(std::uint64_t epoch)noexcept{
    if(!dirtyEditor_||epoch!=status_.editorEpoch||status_.phase==Phase::Committing||status_.phase==Phase::Fault)return false;
    request_.reset();ack_.reset();status_.requestId=0;status_.requestDelivered=false;status_.phase=Phase::CancelQueued;return true;
}
bool SaveController::Cancel(std::uint64_t epoch)noexcept{std::lock_guard<std::mutex> lock(mutex_);return CancelLocked(epoch);}
bool SaveController::CloseEditor(std::uint64_t epoch,std::uint32_t result,const Owner& owner,const AppearanceValue& value)noexcept{
    if(result!=2&&result!=3)return false;std::lock_guard<std::mutex> lock(mutex_);
    if(epoch!=status_.editorEpoch||status_.phase!=Phase::Editing||!world_||!Qualified(owner)||!SameCurrent(owner,*world_))return false;
    if(result==3)return CancelLocked(epoch);if(!Valid(value))return false;final_=value;status_.phase=Phase::FinishQueued;return true;
}
bool SaveController::PublishLocked(Purpose purpose,std::uint64_t epoch,const AppearanceValue& value)noexcept{
    if(!world_)return false;if(nextRequest_==UINT64_MAX){status_.phase=Phase::Fault;status_.failure=Failure::CounterExhausted;return false;}
    request_=ApplyRequest{++nextRequest_,epoch,purpose,*world_,value};ack_.reset();status_.requestId=nextRequest_;status_.requestDelivered=false;status_.phase=Phase::AwaitingApply;return true;
}
bool SaveController::TakeApply(const Owner& owner,ApplyRequest& output)noexcept{
    std::lock_guard<std::mutex> lock(mutex_);if(status_.phase!=Phase::AwaitingApply||!request_||status_.requestDelivered||!world_||!Qualified(owner)||!SameCurrent(owner,*world_)||!SameOwner(owner,request_->target))return false;
    request_->target=owner;output=*request_;status_.requestDelivered=true;return true;
}
bool SaveController::Acknowledge(const ApplyAck& ack)noexcept{
    std::lock_guard<std::mutex> lock(mutex_);if(status_.phase!=Phase::AwaitingApply||!request_||!status_.requestDelivered||!world_||!Qualified(ack.current)||!SameCurrent(ack.current,*world_)||!SameOwner(ack.current,request_->target)||ack.current.resourceGeneration<request_->target.resourceGeneration||ack.requestId!=request_->requestId||ack.editorEpoch!=request_->editorEpoch||!ack.resourcesReady||!ack.geometryReady||!ack.geometryGeneration||ack.geometryRequestId!=request_->requestId||ack.geometryActorGeneration!=ack.current.actorGeneration||ack.geometryResourceGeneration!=ack.current.resourceGeneration||!Valid(ack.applied)||!Equal(ack.applied,request_->appearance))return false;
    ack_=ack;observed_=ack.applied;if(request_->purpose==Purpose::Confirm)status_.phase=Phase::ApplyAccepted;
    else{request_.reset();ack_.reset();status_.requestId=0;status_.requestDelivered=false;status_.phase=Phase::Idle;dirtyEditor_=false;}
    return true;
}
bool SaveController::FailApply(std::uint64_t requestId)noexcept{
    std::lock_guard<std::mutex> lock(mutex_);if(status_.phase!=Phase::AwaitingApply||!request_||requestId!=request_->requestId)return false;auto purpose=request_->purpose;request_.reset();ack_.reset();status_.requestId=0;status_.requestDelivered=false;status_.failure=Failure::Apply;
    status_.phase=purpose==Purpose::Confirm?Phase::CancelQueued:Phase::Fault;return true;
}
Status SaveController::GetStatus()const noexcept{std::lock_guard<std::mutex> lock(mutex_);return status_;}
void SaveController::CancelPrepared()noexcept{if(prepared_){try{store_.Cancel(prepared_->draft);}catch(...){}prepared_.reset();}}
bool SaveController::WorkerStep(){
    std::lock_guard<std::mutex> worker(workerMutex_);Phase phase;std::uint64_t epoch;AppearanceValue value{};std::optional<ApplyAck> accepted;
    {std::lock_guard<std::mutex> lock(mutex_);phase=status_.phase;epoch=status_.editorEpoch;
        if(phase==Phase::FinishQueued){value=final_;status_.phase=Phase::Preparing;}
        else if(phase==Phase::CancelQueued){value=committed_.value_or(entry_);}
        else if(phase==Phase::RestoreQueued){if(!world_||!committed_){status_.phase=Phase::Idle;return false;}return PublishLocked(Purpose::SavedRestore,0,*committed_);}
        else if(phase==Phase::ApplyAccepted){if(!ack_||!world_||!SameCurrent(ack_->current,*world_)){status_.phase=Phase::CancelQueued;return false;}accepted=ack_;status_.phase=Phase::Committing;}
        else return false;
    }
    if(phase==Phase::FinishQueued){
        try{auto character=Parser(characterJson_).Parse();character.object["name"]=Json::Text(Name(value));auto draft=store_.Begin(Dump(character),value.face,value.bodyType?'B':'A',saved_.revision);prepared_=appearance::Prepared{draft,{}};BOUNDARY(PrepareAfterBegin);prepared_=store_.Prepare(draft);BOUNDARY(PrepareBeforePublish);
            bool stale=false;{std::lock_guard<std::mutex> lock(mutex_);stale=status_.phase!=Phase::Preparing||status_.editorEpoch!=epoch;if(!stale&&!PublishLocked(Purpose::Confirm,epoch,value)){if(status_.phase!=Phase::Fault)status_.phase=Phase::CancelQueued;stale=true;}}
            if(stale)CancelPrepared();return !stale;
        }catch(...){CancelPrepared();bool readable=true;try{Adopt(store_.Read());}catch(...){readable=false;}std::lock_guard<std::mutex> lock(mutex_);status_.failure=Failure::Prepare;if(!readable)status_.phase=Phase::Fault;else if(status_.phase==Phase::Preparing)status_.phase=Phase::CancelQueued;return false;}
    }
    if(phase==Phase::CancelQueued){CancelPrepared();std::lock_guard<std::mutex> lock(mutex_);if(status_.phase!=Phase::CancelQueued||status_.editorEpoch!=epoch)return false;
        if(!world_){status_.phase=Phase::Idle;dirtyEditor_=false;return true;}return PublishLocked(Purpose::CancelRestore,epoch,value);
    }
    // Confirm decision is linearized before I/O. Cancel now returns false/Busy;
    // later world retirement does not erase a previously verified confirmation.
    if(phase==Phase::ApplyAccepted){
        bool committed=false;try{
            BOUNDARY(CommitDecision);
            Require(prepared_.has_value()&&accepted.has_value(),"Missing prepared application");auto& p=*prepared_;
            appearance::ApplyAcknowledgement ack{p.draft.transactionId,p.recordHash,p.draft.bindingHash,
                std::to_string(accepted->current.actorGeneration)+":"+std::to_string(accepted->current.resourceGeneration)+":"+std::to_string(accepted->geometryGeneration),p.draft.expectedRevision,true};
            auto current=store_.CommitAfterApply(p,ack);BOUNDARY(CommitAfterStore);prepared_.reset();Adopt(current);committed=true;
        }catch(...){
            // Determine actual disk authority after any ambiguous replacement.
            // Never silently restore stale state when the sidecar is unreadable.
            try{auto current=store_.Read();if(prepared_&&current.revision==prepared_->draft.expectedRevision+1){auto root=Parser(current.json).Parse();const auto& slot=Field(root,"slots").array[0];committed=slot.kind!=Json::Null&&Text(Field(slot,"record_sha256"))==prepared_->recordHash;}Adopt(current);CancelPrepared();}
            catch(...){CancelPrepared();std::lock_guard<std::mutex> lock(mutex_);status_.phase=Phase::Fault;status_.failure=Failure::CommitUncertain;request_.reset();ack_.reset();status_.requestId=0;status_.requestDelivered=false;return false;}
        }
        std::lock_guard<std::mutex> lock(mutex_);request_.reset();ack_.reset();status_.requestId=0;status_.requestDelivered=false;
        if(committed){dirtyEditor_=false;status_.phase=world_&&accepted&&!SameOwner(*world_,accepted->current)?Phase::RestoreQueued:Phase::Idle;status_.failure=Failure::None;}
        else{status_.phase=Phase::CancelQueued;status_.failure=Failure::Commit;}
        return committed;
    }
    return false;
}
#undef BOUNDARY
}
