#include "world_lifecycle.h"
#include "../Chr.WorldAppearance/hero_identity.h"
#include "appearance_selection.h"

namespace chr::render::world {
namespace {
std::uint32_t Dword(const std::uint8_t* p) noexcept {
    return std::uint32_t(p[0])|(std::uint32_t(p[1])<<8)|(std::uint32_t(p[2])<<16)|(std::uint32_t(p[3])<<24);
}
bool Equal(Binding a,Binding b) noexcept{return a.part==b.part&&a.model==b.model&&a.resource==b.resource&&a.context==b.context;}
bool GeometryRole(Role role) noexcept{return role==Role::Face||role==Role::Brow||role==Role::Lash||role==Role::Eye||role==Role::Accessory
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
    ||role==Role::Beard
#endif
    ;}
}
bool SameTicket(OwnerTicket a,OwnerTicket b) noexcept{return a.epoch==b.epoch&&a.bindingSerial==b.bindingSerial;}
bool SameTicket(WorkTicket a,WorkTicket b) noexcept{return SameTicket(a.owner,b.owner)&&a.draftSerial==b.draftSerial&&a.attemptSerial==b.attemptSerial;}
bool Qualified(const Snapshot& s) noexcept {
    if(!s.exactPlayerIns||!s.stable||!s.sourcesQualified||!s.streamsQualified||s.editorActive||!s.committedSource||
       !s.actor||s.actor!=s.localActor||!s.data||s.data!=s.currentData||
       !s.assembly||!s.equipment||!s.loader||!s.parentModel||
       !chr::world::hero::IsCustom(s.heroId,s.presetId)||s.nativeGender>1||s.bodyType!=(s.nativeGender?0u:1u)||
       !chr::render::IsAppearanceSelector(s.appearanceSelector))return false;
    const auto* f=s.face.data();
    if(f[0]!='F'||f[1]!='A'||f[2]!='C'||f[3]!='E'||Dword(f+4)!=4||Dword(f+8)!=DraftBytes||Dword(f+12)!=s.appearanceSelector)return false;
    for(std::size_t i=0;i<BindingCount;++i){const auto& b=s.bindings[i];
        const bool required=i==std::size_t(Role::Body)||i==std::size_t(Role::Face);
        if(!b.model){if(required||b.part||b.resource||b.context)return false;continue;}
        if(!b.part||!b.resource)return false;
        for(std::size_t j=0;j<i;++j)if(s.bindings[j].model&&(b.model==s.bindings[j].model||b.part==s.bindings[j].part))return false;
    }
    return true;
}
bool SameOwner(const Snapshot& a,const Snapshot& b) noexcept {
    if(a.localActor!=b.localActor||a.currentData!=b.currentData||a.actor!=b.actor||a.data!=b.data||
       a.assembly!=b.assembly||a.equipment!=b.equipment||a.loader!=b.loader||a.parentModel!=b.parentModel||
       a.heroId!=b.heroId||a.presetId!=b.presetId||a.nativeGender!=b.nativeGender||
       a.bodyType!=b.bodyType||a.appearanceSelector!=b.appearanceSelector)return false;
    for(std::size_t i=0;i<BindingCount;++i)if(!Equal(a.bindings[i],b.bindings[i]))return false;
    return true;
}
bool Lifecycle::Current(OwnerTicket ticket) const noexcept{return !status_.disabled&&status_.bound&&bool(ticket)&&SameTicket(ticket,status_.owner);}
void Lifecycle::Clear(bool unbind) noexcept {
    status_.active={};status_.published={};status_.pending=false;hasDraft_=false;latestDraft_=0;payload_=nullptr;
    if(unbind){status_.bound=false;status_.owner={};}
}
void Lifecycle::Exhaust() noexcept {Clear(true);status_.disabled=true;}
bool Lifecycle::Queue(const Snapshot& s) noexcept {
    if(hasDraft_&&snapshot_.face==s.face)return true;
    if(status_.draftsIssued>=limits_.drafts){Exhaust();return false;}
    snapshot_=s;latestDraft_=++status_.draftsIssued;hasDraft_=true;status_.pending=true;
    return true;
}
bool Lifecycle::Observe(const Snapshot& s,OwnerTicket& output) noexcept {
    if(!Qualified(s))return false;
    std::lock_guard<std::mutex> guard(mutex_);
    if(status_.disabled||status_.editorActive)return false;
    if(status_.bound&&SameOwner(snapshot_,s)){
        if(!Queue(s))return false;
        status_.awaitingCommittedSource=false;
        if((!status_.published||status_.published.draftSerial!=latestDraft_)&&!status_.active)status_.pending=true;
        output=status_.owner;return true;
    }
    if(status_.ownersIssued>=limits_.owners||status_.draftsIssued>=limits_.drafts){Exhaust();return false;}
    Clear(true);snapshot_=s;const auto serial=++status_.ownersIssued;status_.owner={serial,serial};status_.bound=true;
    if(!Queue(s))return false;status_.awaitingCommittedSource=false;output=status_.owner;return true;
}
void Lifecycle::SetEditorActive(bool active) noexcept {
    std::lock_guard<std::mutex> guard(mutex_);
    if(status_.disabled||status_.editorActive==active)return;
    status_.editorActive=active;
    if(active){status_.awaitingCommittedSource=true;status_.active={};status_.pending=false;}
}
bool Lifecycle::Acquire(Work& output) noexcept {
    std::lock_guard<std::mutex> guard(mutex_);
    if(status_.disabled||status_.editorActive||status_.awaitingCommittedSource||!status_.bound||!status_.pending||status_.active)return false;
    if(status_.attemptsIssued>=limits_.attempts){Exhaust();return false;}
    status_.active={status_.owner,latestDraft_,++status_.attemptsIssued};status_.pending=false;
    output={status_.active,snapshot_};return true;
}
PublishResult Lifecycle::Publish(WorkTicket ticket,const void* payload) noexcept {
    if(!payload)return PublishResult::InvalidPayload;
    std::lock_guard<std::mutex> guard(mutex_);
    if(status_.editorActive||status_.awaitingCommittedSource||!Current(ticket.owner)||!ticket||!SameTicket(ticket,status_.active))return PublishResult::Stale;
    status_.active={};
    if(!hasDraft_||ticket.draftSerial!=latestDraft_)return PublishResult::Stale;
    status_.published=ticket;payload_=payload;return PublishResult::Accepted;
}
bool Lifecycle::Abandon(WorkTicket ticket) noexcept {
    std::lock_guard<std::mutex> guard(mutex_);
    if(!Current(ticket.owner)||!ticket||!SameTicket(ticket,status_.active))return false;
    status_.active={};status_.pending=hasDraft_;return true;
}
const void* Lifecycle::Select(WorkTicket ticket,const Snapshot& fresh,Role role,
    std::uintptr_t model,std::uintptr_t resource,std::uintptr_t context) const noexcept {
    if(!Qualified(fresh)||!GeometryRole(role)||!model||!resource)return nullptr;
    std::lock_guard<std::mutex> guard(mutex_);
    if(!Current(ticket.owner)||!ticket||!SameTicket(ticket,status_.published)||!payload_||
        !SameOwner(snapshot_,fresh)||snapshot_.face!=fresh.face||ticket.draftSerial!=latestDraft_)return nullptr;
    const auto& b=snapshot_.bindings[std::size_t(role)];
    return b.model==model&&b.resource==resource&&b.context==context?payload_:nullptr;
}
bool Lifecycle::Retire(OwnerTicket ticket) noexcept {
    std::lock_guard<std::mutex> guard(mutex_);if(!Current(ticket))return false;Clear(true);return true;
}
bool Lifecycle::Cancel(OwnerTicket ticket) noexcept {
    std::lock_guard<std::mutex> guard(mutex_);if(!Current(ticket))return false;Clear(false);return true;
}
Status Lifecycle::Inspect() const noexcept {std::lock_guard<std::mutex> guard(mutex_);return status_;}
void Lifecycle::Disable() noexcept {std::lock_guard<std::mutex> guard(mutex_);Exhaust();}
} // namespace chr::render::world
