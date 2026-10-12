#pragma once
// Original engine-independent coordinator. Opaque identities are never
// dereferenced. Callers retain immutable published patches until native use ends.
#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>

namespace chr::render::thumbnail {
inline constexpr std::size_t SlotCount=15;
inline constexpr std::size_t DraftBytes=288;
struct OwnerDraft {
    std::uintptr_t actor{},model{},resource{},context{};
    std::array<std::uint8_t,DraftBytes> draft{};
    std::uint32_t nativeBodyType{},appearanceSelector{};
};
struct Ticket {
    std::uint64_t epoch{},bindingSerial{};
    std::uint32_t index{};
    explicit operator bool() const noexcept {return epoch&&bindingSerial&&index<SlotCount;}
};
struct Work {Ticket ticket{};OwnerDraft owner{};};
struct Limits {std::uint64_t maximumBatches=512,maximumBindings=512*SlotCount;};
enum class Phase {Empty,Building,Ready,Closed,Exhausted};
enum class PublishResult {Accepted,BatchReady,Stale,NotAcquired,InvalidPatch};
struct Status {
    Phase phase=Phase::Empty;
    std::uint64_t epoch{},batchesBegun{},bindingsIssued{};
    std::uint32_t acquired{},published{},retired{};
};
constexpr bool CanAdvance(std::uint64_t current,std::uint64_t amount,std::uint64_t limit) noexcept {
    return current<=limit && amount<=limit-current;
}

class Batch final {
public:
    explicit Batch(Limits limits={}) noexcept:limits_(limits){}
    Batch(const Batch&)=delete;
    Batch& operator=(const Batch&)=delete;
    // Valid Begin replaces any older batch. Invalid input preserves it and the
    // output epoch. Exhaustion closes it permanently without wrapping counters.
    // Native eligibility/readiness and snapshot stability remain caller duties.
    bool Begin(const std::array<OwnerDraft,SlotCount>& owners,std::uint64_t& epoch) noexcept;
    // Copies one pending immutable candidate; each candidate is acquired once.
    // Perform CPU evaluation, upload, and patch preparation AFTER this returns.
    bool Acquire(Work& output) noexcept;
    PublishResult Publish(Ticket,const void* retainedPatch) noexcept;
    // A null result is native fallback. Shared resources/context are legal;
    // distinct model identity disambiguates candidates. No candidate is exposed
    // until every output has committed. A borrowed result is NOT a lifetime lease.
    const void* Select(std::uintptr_t model,std::uintptr_t resource,std::uintptr_t context) const noexcept;
    // Prefer this form for queued/delayed draws. The exact active binding must
    // match even when every native address is reused by a later batch.
    const void* Select(Ticket expected,std::uintptr_t model,std::uintptr_t resource,std::uintptr_t context) const noexcept;
    bool FindOwner(std::uintptr_t actor,Ticket& output) const noexcept;
    // Before Ready, retirement cancels the complete batch. After Ready it only
    // retires this candidate so later staggered candidates remain selectable.
    // The last retirement closes the batch. Never destroys a retained patch.
    bool RetireOwner(std::uintptr_t actor) noexcept;
    // Use this overload for deferred retirement notifications; an old epoch or
    // binding cannot retire an actor whose address has been reused in a new batch.
    bool RetireOwner(std::uintptr_t actor,Ticket expected) noexcept;
    // Failure/timeout cancellation must use its ticket, preventing a stale worker
    // from cancelling a newer batch. Explicit Close unconditionally closes current.
    bool Cancel(Ticket) noexcept;
    void Close() noexcept;
    Status Inspect() const noexcept;
    bool Active() const noexcept;
    bool Closed() const noexcept;
    // Means the15-output barrier was crossed and the batch is still active;
    // remains true while individual Ready candidates retire.
    bool AllReady() const noexcept;
    std::uint64_t CurrentEpoch() const noexcept;
private:
    enum class SlotState {Pending,Working,Published,Retired};
    struct Slot {OwnerDraft owner{};Ticket ticket{};const void* patch{};SlotState state=SlotState::Pending;};
    static bool ValidOwners(const std::array<OwnerDraft,SlotCount>&) noexcept;
    bool ActiveLocked() const noexcept;
    bool MatchesLocked(Ticket) const noexcept;
    bool RetireLocked(std::uintptr_t actor) noexcept;
    void CloseLocked(Phase) noexcept;
    const Limits limits_;
    mutable std::mutex mutex_;
    std::array<Slot,SlotCount> slots_{};
    Status status_{};
};
} // namespace chr::render::thumbnail
