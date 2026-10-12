#include "face_work_queue.h"
#include <limits>
#include <utility>

namespace chr::render {
namespace {
bool Equal(FaceOwnerKey a, FaceOwnerKey b) noexcept {
    return a.editorEpoch==b.editorEpoch && a.previewRevision==b.previewRevision && a.generationOrdinal==b.generationOrdinal;
}
bool Valid(FaceOwnerKey key) noexcept { return key.editorEpoch && key.previewRevision && key.generationOrdinal; }
bool Equal(FaceWorkTicket a, FaceWorkTicket b) noexcept {
    return a.slot==b.slot && a.bindingSerial==b.bindingSerial && a.draftSerial==b.draftSerial &&
        a.attemptSerial==b.attemptSerial && Equal(a.owner,b.owner);
}
}
bool FaceWorkQueue::Current(std::uint32_t slot, FaceOwnerKey owner) const noexcept {
    return !disabled_ && slot<FaceWorkSlots && slots_[slot].bound && Equal(slots_[slot].owner,owner);
}
bool FaceWorkQueue::Active(FaceWorkTicket ticket) const noexcept {
    return ticket && ticket.attemptSerial && Current(ticket.slot,ticket.owner) && Equal(slots_[ticket.slot].active,ticket);
}
FaceWorkTicket FaceWorkQueue::Ticket(std::uint32_t slot) const noexcept {
    const auto& state=slots_[slot];
    return {state.owner,state.binding,state.latest,0,slot};
}
void FaceWorkQueue::Clear(Slot& state, FaceOwnedResult& released) noexcept {
    released.swap(state.result);
    state.hasDraft=false; state.pending=false; state.active={}; state.completed={}; state.latest=0;
}
void FaceWorkQueue::DisableLocked(std::array<FaceOwnedResult,FaceWorkSlots>& released) noexcept {
    disabled_=true;
    for(std::size_t i=0;i<FaceWorkSlots;++i) { Clear(slots_[i],released[i]); slots_[i].bound=false; }
}
bool FaceWorkQueue::Bind(std::uint32_t slot, FaceOwnerKey owner) noexcept {
    std::array<FaceOwnedResult,FaceWorkSlots> released{};
    Guard guard(lock_);
    if(disabled_ || slot>=FaceWorkSlots || !Valid(owner)) return false;
    auto& state=slots_[slot];
    if(state.bound) return Equal(state.owner,owner);
    if(bindingSerial_==(std::numeric_limits<std::uint64_t>::max)()) { DisableLocked(released); return false; }
    state.owner=owner; state.binding=++bindingSerial_; state.bound=true;
    return true;
}
bool FaceWorkQueue::Retire(std::uint32_t slot, FaceOwnerKey owner) noexcept {
    FaceOwnedResult released;
    Guard guard(lock_);
    if(!Current(slot,owner)) return false;
    Clear(slots_[slot],released); slots_[slot].bound=false;
    return true;
}
bool FaceWorkQueue::Cancel(std::uint32_t slot, FaceOwnerKey owner) noexcept {
    FaceOwnedResult released;
    Guard guard(lock_);
    if(!Current(slot,owner)) return false;
    Clear(slots_[slot],released);
    return true;
}
bool FaceWorkQueue::Enqueue(std::uint32_t slot, FaceOwnerKey owner, const FaceDraft& draft, FaceWorkTicket& out) noexcept {
    std::array<FaceOwnedResult,FaceWorkSlots> released{};
    Guard guard(lock_);
    out={};
    if(!Current(slot,owner)) return false;
    auto& state=slots_[slot];
    if(state.hasDraft && state.draft==draft) { out=Ticket(slot); return true; }
    if(draftSerial_==(std::numeric_limits<std::uint64_t>::max)()) { DisableLocked(released); return false; }
    released[slot].swap(state.result);
    state.draft=draft; state.latest=++draftSerial_; state.hasDraft=true; state.pending=true;
    out=Ticket(slot);
    return true;
}
bool FaceWorkQueue::Acquire(FaceWorkItem& out) noexcept {
    std::array<FaceOwnedResult,FaceWorkSlots> released{};
    Guard guard(lock_);
    out={};
    if(disabled_) return false;
    for(std::uint32_t i=0;i<FaceWorkSlots;++i) {
        const auto slot=(nextSlot_+i)%static_cast<std::uint32_t>(FaceWorkSlots);
        auto& state=slots_[slot];
        if(!state.bound || !state.pending || state.active) continue;
        if(attemptSerial_==(std::numeric_limits<std::uint64_t>::max)()) { DisableLocked(released); return false; }
        state.active=Ticket(slot); state.active.attemptSerial=++attemptSerial_; state.pending=false;
        out.ticket=state.active; out.draft=state.draft;
        nextSlot_=(slot+1)%static_cast<std::uint32_t>(FaceWorkSlots);
        return true;
    }
    return false;
}
FacePublishResult FaceWorkQueue::Publish(FaceWorkTicket ticket, FaceOwnedResult result) noexcept {
    if(!result || result->empty() || result->size()>MaxFaceResultBytes) return FacePublishResult::InvalidResult;
    FaceOwnedResult released;
    Guard guard(lock_);
    if(!Active(ticket)) return FacePublishResult::Stale;
    auto& state=slots_[ticket.slot];
    state.active={};
    if(!state.hasDraft || state.latest!=ticket.draftSerial) return FacePublishResult::Stale;
    released.swap(state.result); state.result=std::move(result); state.completed=ticket;
    return FacePublishResult::Accepted;
}
bool FaceWorkQueue::Reject(FaceWorkTicket ticket) noexcept {
    Guard guard(lock_);
    if(!Active(ticket)) return false;
    auto& state=slots_[ticket.slot];state.active={};
    state.pending=state.hasDraft && state.latest!=ticket.draftSerial;
    return true;
}
bool FaceWorkQueue::Abandon(FaceWorkTicket ticket) noexcept {
    Guard guard(lock_);
    if(!Active(ticket)) return false;
    auto& state=slots_[ticket.slot]; state.active={}; state.pending=state.hasDraft;
    return true;
}
FaceCompletedWork FaceWorkQueue::ReadResult(std::uint32_t slot, FaceOwnerKey owner) noexcept {
    Guard guard(lock_);
    if(!Current(slot,owner) || !slots_[slot].result) return {};
    return {slots_[slot].completed,slots_[slot].result};
}
void FaceWorkQueue::Disable() noexcept {
    std::array<FaceOwnedResult,FaceWorkSlots> released{};
    Guard guard(lock_); DisableLocked(released);
}
bool FaceWorkQueue::Disabled() noexcept { Guard guard(lock_); return disabled_; }
} // namespace chr::render
