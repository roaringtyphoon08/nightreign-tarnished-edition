#pragma once
// Original CPU work coordination. No engine pointer, GPU resource or file access.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace chr::render {
constexpr std::size_t FaceWorkSlots = 4;
constexpr std::size_t FaceDraftBytes = 0x120;
constexpr std::size_t MaxFaceResultBytes = 256 * 1024;
using FaceDraft = std::array<std::uint8_t, FaceDraftBytes>;
using FaceResultBytes = std::vector<std::uint8_t>;
using FaceOwnedResult = std::shared_ptr<const FaceResultBytes>;

struct FaceOwnerKey {
    std::uint64_t editorEpoch{}, previewRevision{}, generationOrdinal{};
};
struct FaceWorkTicket {
    FaceOwnerKey owner{};
    std::uint64_t bindingSerial{}, draftSerial{}, attemptSerial{};
    std::uint32_t slot{};
    explicit operator bool() const noexcept { return bindingSerial && draftSerial; }
};
struct FaceWorkItem {
    FaceWorkTicket ticket{};
    FaceDraft draft{}; // Owned complete snapshot; worker must not read the engine.
};
struct FaceCompletedWork {
    FaceWorkTicket ticket{};
    FaceOwnedResult bytes{};
    explicit operator bool() const noexcept { return bool(bytes); }
};
enum class FacePublishResult { Accepted, Stale, InvalidResult };

// Methods allocate nothing. The worker constructs a bounded result outside this
// object and must never mutate it after publication (including through aliases).
// All shared_ptr releases that may destroy a result occur outside the SRW lock.
// The queue does not launch/cancel worker threads. Retired computations may finish
// but cannot publish. Stop/join callers before destroying the queue itself.
class FaceWorkQueue final {
public:
    FaceWorkQueue() noexcept = default;
    FaceWorkQueue(const FaceWorkQueue&) = delete;
    FaceWorkQueue& operator=(const FaceWorkQueue&) = delete;
    // Binding a different owner requires Retire first. Rebinding the same active
    // owner is idempotent. Each fresh binding receives an internal serial so even
    // a repeated caller key cannot revive a stale worker completion.
    bool Bind(std::uint32_t slot, FaceOwnerKey) noexcept;
    bool Retire(std::uint32_t slot, FaceOwnerKey) noexcept;
    bool Cancel(std::uint32_t slot, FaceOwnerKey) noexcept;
    // Equal full drafts coalesce without replacing their ticket. Cancel permits
    // an identical draft to be submitted anew. Changed drafts discard old results
    // and replace only pending work; an active worker keeps its private snapshot.
    bool Enqueue(std::uint32_t slot, FaceOwnerKey, const FaceDraft&, FaceWorkTicket& out) noexcept;
    bool Acquire(FaceWorkItem& out) noexcept;
    // InvalidResult leaves the active ticket available for a corrected result or
    // Abandon. Stale matching completion releases that worker slot without losing
    // a newer pending draft. Other/retired completions cannot touch a current job.
    FacePublishResult Publish(FaceWorkTicket, FaceOwnedResult) noexcept;
    // A failed/cancelled worker releases its active ticket and requeues the latest
    // draft (including an unchanged one). Caller controls retry/backoff policy.
    bool Abandon(FaceWorkTicket) noexcept;
    // Drop a resource-limited draft without disabling other slots or retrying
    // forever. A newer pending draft is preserved; a future change can enqueue.
    bool Reject(FaceWorkTicket) noexcept;
    FaceCompletedWork ReadResult(std::uint32_t slot, FaceOwnerKey) noexcept;
    void Disable() noexcept;
    bool Disabled() noexcept;
private:
    struct Slot {
        FaceOwnerKey owner{};
        std::uint64_t binding{}, latest{};
        FaceDraft draft{};
        FaceWorkTicket active{};
        FaceWorkTicket completed{};
        FaceOwnedResult result{};
        bool bound{}, hasDraft{}, pending{};
    };
    struct Guard {
        SRWLOCK& lock;
        explicit Guard(SRWLOCK& value) noexcept : lock(value) { AcquireSRWLockExclusive(&lock); }
        ~Guard() noexcept { ReleaseSRWLockExclusive(&lock); }
        Guard(const Guard&) = delete;
    };
    bool Current(std::uint32_t, FaceOwnerKey) const noexcept;
    bool Active(FaceWorkTicket) const noexcept;
    FaceWorkTicket Ticket(std::uint32_t) const noexcept;
    void Clear(Slot&, FaceOwnedResult& released) noexcept;
    void DisableLocked(std::array<FaceOwnedResult, FaceWorkSlots>& released) noexcept;
    SRWLOCK lock_ = SRWLOCK_INIT;
    Slot slots_[FaceWorkSlots]{};
    std::uint64_t bindingSerial_{}, draftSerial_{}, attemptSerial_{};
    std::uint32_t nextSlot_{};
    bool disabled_{};
};
} // namespace chr::render
