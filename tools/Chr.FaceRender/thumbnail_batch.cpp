#include "thumbnail_batch.h"

namespace chr::render::thumbnail {
namespace {
std::uint32_t Dword(const std::uint8_t* p) noexcept {
    return std::uint32_t(p[0])|(std::uint32_t(p[1])<<8)|(std::uint32_t(p[2])<<16)|(std::uint32_t(p[3])<<24);
}
}
bool Batch::ValidOwners(const std::array<OwnerDraft,SlotCount>& owners) noexcept {
    for(std::size_t i=0;i<SlotCount;i++){
        const auto& o=owners[i];const auto* f=o.draft.data();
        if(!o.actor||!o.model||!o.resource||!o.context||o.nativeBodyType>1||
            f[0]!='F'||f[1]!='A'||f[2]!='C'||f[3]!='E'||Dword(f+4)!=4||Dword(f+8)!=DraftBytes||
            Dword(f+12)!=o.appearanceSelector)return false;
        for(std::size_t j=0;j<i;j++)if(o.actor==owners[j].actor||o.model==owners[j].model)return false;
    }
    return true;
}
bool Batch::ActiveLocked() const noexcept {return status_.phase==Phase::Building||status_.phase==Phase::Ready;}
bool Batch::MatchesLocked(Ticket t) const noexcept {
    return ActiveLocked()&&bool(t)&&t.epoch==status_.epoch&&
        slots_[t.index].ticket.bindingSerial==t.bindingSerial&&slots_[t.index].state!=SlotState::Retired;
}
void Batch::CloseLocked(Phase phase) noexcept {
    status_.phase=phase;
    for(auto& slot:slots_){slot.state=SlotState::Retired;slot.patch=nullptr;}
    // The count tracks logical retirements, not owned memory destruction.
    status_.retired=status_.epoch?static_cast<std::uint32_t>(SlotCount):0;
}
bool Batch::Begin(const std::array<OwnerDraft,SlotCount>& owners,std::uint64_t& epoch) noexcept {
    // Caller must keep its copied input unchanged for this bounded call.
    if(!ValidOwners(owners))return false;
    std::lock_guard<std::mutex> guard(mutex_);
    if(status_.phase==Phase::Exhausted)return false;
    if(!CanAdvance(status_.batchesBegun,1,limits_.maximumBatches)||
        !CanAdvance(status_.bindingsIssued,SlotCount,limits_.maximumBindings)){
        CloseLocked(Phase::Exhausted);return false;
    }
    ++status_.batchesBegun;status_.epoch=status_.batchesBegun;
    status_.acquired=0;status_.published=0;status_.retired=0;
    for(std::size_t i=0;i<SlotCount;i++){
        auto& slot=slots_[i];slot.owner=owners[i];slot.patch=nullptr;slot.state=SlotState::Pending;
        slot.ticket={status_.epoch,++status_.bindingsIssued,static_cast<std::uint32_t>(i)};
    }
    status_.phase=Phase::Building;epoch=status_.epoch;return true;
}
bool Batch::Acquire(Work& out) noexcept {
    std::lock_guard<std::mutex> guard(mutex_);
    if(status_.phase!=Phase::Building)return false;
    for(auto& slot:slots_)if(slot.state==SlotState::Pending){
        slot.state=SlotState::Working;++status_.acquired;out={slot.ticket,slot.owner};return true;
    }
    return false;
}
PublishResult Batch::Publish(Ticket t,const void* patch) noexcept {
    std::lock_guard<std::mutex> guard(mutex_);
    if(!MatchesLocked(t))return PublishResult::Stale;
    auto& slot=slots_[t.index];
    if(slot.state!=SlotState::Working)return PublishResult::NotAcquired;
    if(!patch)return PublishResult::InvalidPatch;
    slot.patch=patch;slot.state=SlotState::Published;++status_.published;
    if(status_.published==SlotCount){status_.phase=Phase::Ready;return PublishResult::BatchReady;}
    return PublishResult::Accepted;
}
const void* Batch::Select(std::uintptr_t model,std::uintptr_t resource,std::uintptr_t context) const noexcept {
    std::lock_guard<std::mutex> guard(mutex_);
    if(status_.phase!=Phase::Ready||!model||!resource||!context)return nullptr;
    for(const auto& slot:slots_)if(slot.state==SlotState::Published&&slot.owner.model==model&&
        slot.owner.resource==resource&&slot.owner.context==context)return slot.patch;
    return nullptr;
}
const void* Batch::Select(Ticket expected,std::uintptr_t model,std::uintptr_t resource,std::uintptr_t context) const noexcept {
    std::lock_guard<std::mutex> guard(mutex_);
    if(status_.phase!=Phase::Ready||!MatchesLocked(expected)||!model||!resource||!context)return nullptr;
    const auto& slot=slots_[expected.index];
    if(slot.state!=SlotState::Published||slot.owner.model!=model||slot.owner.resource!=resource||slot.owner.context!=context)return nullptr;
    return slot.patch;
}
bool Batch::FindOwner(std::uintptr_t actor,Ticket& out) const noexcept {
    std::lock_guard<std::mutex> guard(mutex_);
    if(!ActiveLocked()||!actor)return false;
    for(const auto& slot:slots_)if(slot.state!=SlotState::Retired&&slot.owner.actor==actor){out=slot.ticket;return true;}
    return false;
}
bool Batch::RetireLocked(std::uintptr_t actor) noexcept {
    if(!ActiveLocked()||!actor)return false;
    for(auto& slot:slots_)if(slot.state!=SlotState::Retired&&slot.owner.actor==actor){
        if(status_.phase==Phase::Building)CloseLocked(Phase::Closed);
        else {slot.state=SlotState::Retired;slot.patch=nullptr;++status_.retired;if(status_.retired==SlotCount)CloseLocked(Phase::Closed);}
        return true;
    }
    return false;
}
bool Batch::RetireOwner(std::uintptr_t actor) noexcept {
    std::lock_guard<std::mutex> guard(mutex_);return RetireLocked(actor);
}
bool Batch::RetireOwner(std::uintptr_t actor,Ticket expected) noexcept {
    std::lock_guard<std::mutex> guard(mutex_);
    if(!MatchesLocked(expected)||slots_[expected.index].owner.actor!=actor)return false;
    return RetireLocked(actor);
}
bool Batch::Cancel(Ticket t) noexcept {
    std::lock_guard<std::mutex> guard(mutex_);
    if(!MatchesLocked(t)||slots_[t.index].state==SlotState::Published)return false;
    CloseLocked(Phase::Closed);return true;
}
void Batch::Close() noexcept {
    std::lock_guard<std::mutex> guard(mutex_);
    if(status_.phase!=Phase::Exhausted)CloseLocked(Phase::Closed);
}
Status Batch::Inspect() const noexcept {std::lock_guard<std::mutex> guard(mutex_);return status_;}
bool Batch::Active() const noexcept {std::lock_guard<std::mutex> guard(mutex_);return ActiveLocked();}
bool Batch::Closed() const noexcept {return !Active();}
bool Batch::AllReady() const noexcept {std::lock_guard<std::mutex> guard(mutex_);return status_.phase==Phase::Ready;}
std::uint64_t Batch::CurrentEpoch() const noexcept {std::lock_guard<std::mutex> guard(mutex_);return status_.epoch;}
} // namespace chr::render::thumbnail
