#pragma once
// Original portable WORLD owner/work registry. No engine pointer dereferences,
// file IO, GPU calls, preview membership or native field offsets.
#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>

namespace chr::render::world {
inline constexpr std::size_t DraftBytes=288;
using Draft=std::array<std::uint8_t,DraftBytes>;
enum class Role:std::uint32_t {Body,Face,Brow,Lash,Eye,Accessory,Hair,Beard,Count};
inline constexpr std::size_t BindingCount=static_cast<std::size_t>(Role::Count);
struct Binding {std::uintptr_t part{},model{},resource{},context{};};
struct Snapshot {
    std::uintptr_t localActor{},currentData{},actor{},data{},assembly{},equipment{},loader{},parentModel{};
    std::uint32_t heroId{},presetId{},nativeGender{},bodyType{},appearanceSelector{};
    std::array<Binding,BindingCount> bindings{};
    Draft face{};
    // Caller assertions, never a substitute for the pending native source/
    // stream and lifetime proof. Defaults refuse all native admission.
    bool exactPlayerIns=false,stable=false,sourcesQualified=false,streamsQualified=false;
    // Shared native player data is also the editor draft source. This FACE must
    // be a separately captured committed value, never an in-progress draft.
    bool editorActive=false,committedSource=false;
};
struct OwnerTicket {
    std::uint64_t epoch{},bindingSerial{};
    explicit operator bool() const noexcept {return epoch&&bindingSerial;}
};
struct WorkTicket {
    OwnerTicket owner{};
    std::uint64_t draftSerial{},attemptSerial{};
    explicit operator bool() const noexcept {return bool(owner)&&draftSerial&&attemptSerial;}
};
struct Work {WorkTicket ticket{};Snapshot snapshot{};};
struct Limits {std::uint64_t owners=64,drafts=4096,attempts=8192;};
enum class PublishResult {Accepted,Stale,InvalidPayload};
struct Status {
    std::uint64_t ownersIssued{},draftsIssued{},attemptsIssued{};
    OwnerTicket owner{};WorkTicket active{},published{};
    bool bound=false,pending=false,disabled=false;
    bool editorActive=false,awaitingCommittedSource=false;
};
bool Qualified(const Snapshot&) noexcept;
bool SameOwner(const Snapshot&,const Snapshot&) noexcept;
bool SameTicket(OwnerTicket,OwnerTicket) noexcept;
bool SameTicket(WorkTicket,WorkTicket) noexcept;

class Lifecycle final {
public:
    explicit Lifecycle(Limits limits={}) noexcept:limits_(limits){}
    Lifecycle(const Lifecycle&)=delete;
    Lifecycle& operator=(const Lifecycle&)=delete;
    // Qualified new identity atomically retires old lookup, issuing a fresh
    // internal epoch/binding. Same owner is idempotent. Input FACE is queued.
    // Invalid snapshots preserve current state and output; caller must Retire
    // on its independently proved native replacement/destruction boundary.
    bool Observe(const Snapshot&,OwnerTicket& output) noexcept;
    // Invoke before native editing starts. Entering cancels unpublished work;
    // the last published immutable payload stays retained. On exit, Observe
    // must acknowledge a fresh committed source before Acquire/Publish resume.
    // No value in shared native player data can implicitly clear this barrier.
    // Cancel is job cancellation, not the native editor's Cancel event; on that
    // event exit editing and Observe its separately owned restored commit.
    void SetEditorActive(bool active) noexcept;
    bool Acquire(Work& output) noexcept;
    // Opaque immutable patch/bundle must stay alive through all deferred native
    // uses. Neither replacement nor retirement frees/disables borrowed helpers.
    PublishResult Publish(WorkTicket,const void* processRetainedPayload) noexcept;
    bool Abandon(WorkTicket) noexcept;
    // Only exact current ticket + freshly qualified owner/full FACE can admit a
    // draw. Body/hair/beard remain native; CPU selection covers face and its
    // brow/lash/eye/accessory attachments. Zero-context bindings are legal.
    const void* Select(WorkTicket,const Snapshot& fresh,Role,
                       std::uintptr_t model,std::uintptr_t resource,std::uintptr_t context) const noexcept;
    bool Retire(OwnerTicket expected) noexcept;
    bool Cancel(OwnerTicket expected) noexcept;
    Status Inspect() const noexcept;
    void Disable() noexcept;
private:
    bool Current(OwnerTicket) const noexcept;
    bool Queue(const Snapshot&) noexcept;
    void Clear(bool unbind) noexcept;
    void Exhaust() noexcept;
    const Limits limits_;
    mutable std::mutex mutex_;
    Snapshot snapshot_{};
    Status status_{};
    std::uint64_t latestDraft_{};
    bool hasDraft_=false;
    const void* payload_=nullptr;
};
} // namespace chr::render::world
