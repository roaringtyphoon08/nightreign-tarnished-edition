#pragma once
#include "../Chr.AppearanceStore/appearance_store.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>

namespace chr::world {
// Owned DTOs only. Names allow32 Unicode scalar values (up to64UTF16 units).
// Native adapter must additionally enforce its verified native buffer capacity.
struct AppearanceValue {
    std::array<std::uint8_t,288> face{};
    std::uint32_t bodyType{}; // Normalized0=A,1=B; not native gender37C.
    std::array<char16_t,65> name{};
    std::uint32_t nameUnits{};
};
struct Owner {
    std::uint64_t actor{},actorGeneration{},worldData{},sourceData{},resourceGeneration{};
    std::uint32_t hero{},preset{};
    bool local{};
};
enum class Purpose:std::uint32_t {Confirm,CancelRestore,SavedRestore};
struct ApplyRequest {
    std::uint64_t requestId{},editorEpoch{};
    Purpose purpose=Purpose::SavedRestore;
    Owner target{};
    AppearanceValue appearance{};
};
struct ApplyAck {
    std::uint64_t requestId{},editorEpoch{},geometryGeneration{};
    Owner current{};
    AppearanceValue applied{};
    bool resourcesReady{},geometryReady{};
    std::uint64_t geometryRequestId{},geometryActorGeneration{},geometryResourceGeneration{};
};
enum class Phase:std::uint32_t {Unloaded,Idle,Editing,FinishQueued,Preparing,
    AwaitingApply,ApplyAccepted,Committing,CancelQueued,RestoreQueued,Fault};
enum class Failure:std::uint32_t {None,Load,Prepare,Apply,Commit,CommitUncertain,CounterExhausted};
#ifdef CHR_SAVE_CONTROLLER_TEST
enum class WorkerBoundary {PrepareAfterBegin,PrepareBeforePublish,CommitDecision,CommitAfterStore};
// Test-only deterministic concurrency seam, absent from production object.
extern void (*workerTestHook)(WorkerBoundary);
#endif
struct Status {
    Phase phase=Phase::Unloaded;Failure failure=Failure::None;
    std::uint64_t editorEpoch{},requestId{};
    std::int64_t revision{};
    bool hasCommittedAppearance{},worldPresent{},requestDelivered{};
};
bool Qualified(const Owner&) noexcept;
bool Valid(const AppearanceValue&) noexcept;
bool Equal(const AppearanceValue&,const AppearanceValue&) noexcept;

class SaveController final {
public:
    // Construction and destruction outside native callbacks. Store lifetime
    // encloses controller/worker. Seed build fields only used for missing slot1.
    SaveController(appearance::Store&,std::string seedCharacterJson);
    SaveController(const SaveController&)=delete;
    SaveController& operator=(const SaveController&)=delete;

    // Worker-only: all parsing/filesystem/Store operations happen here, outside
    // the callback mutex. Load failures refuse restoration/commit, never reset.
    bool WorkerLoad();
    bool WorkerStep();

    // Adapter-facing bounded copies/state only: no filesystem, JSON, hashing,
    // engine pointer reads/calls or dynamic allocation. Thread safe.
    bool ObserveWorld(const Owner&,const AppearanceValue&) noexcept;
    bool RetireWorld(std::uint64_t actor,std::uint64_t actorGeneration) noexcept;
    // Separate native-entry baseline, never populated from saved custom data.
    // Adapter calls Remember only after verified native initialization and
    // before entering custom role; it owns any later native restoration.
    bool RememberNativeBaseline(const Owner&,const AppearanceValue&) noexcept;
    bool ReadNativeBaseline(const Owner&,AppearanceValue& output) const noexcept;
    bool OpenEditor(std::uint64_t editorEpoch,const Owner&,const AppearanceValue&) noexcept;
    // Exact verified result2=Finish,3=Cancel. Other result values do nothing.
    bool CloseEditor(std::uint64_t editorEpoch,std::uint32_t result,
                     const Owner&,const AppearanceValue& finalValue) noexcept;
    bool Cancel(std::uint64_t editorEpoch) noexcept;
    bool TakeApply(const Owner& current,ApplyRequest& output) noexcept;
    bool Acknowledge(const ApplyAck&) noexcept;
    bool FailApply(std::uint64_t requestId) noexcept;
    Status GetStatus() const noexcept;
    // Saved armor row IDs (head, body, arms, legs); -1 = none chosen. Lock-free copy for the equipment adapter.
    // Returns true when at least one slot holds a chosen row.
    bool GetArmor(std::int32_t (&output)[4]) const noexcept;
private:
    std::atomic<std::int32_t> armor_[4]{{-1},{-1},{-1},{-1}};
    appearance::Store& store_;
    const std::string seed_;
    std::mutex workerMutex_;
    mutable std::mutex mutex_;
    Status status_{};
    std::optional<Owner> world_;
    AppearanceValue observed_{},entry_{},final_{};
    std::optional<AppearanceValue> committed_;
    std::optional<Owner> nativeBaselineOwner_;
    AppearanceValue nativeBaseline_{};
    std::optional<ApplyRequest> request_;
    std::optional<ApplyAck> ack_;
    std::uint64_t lastEditorEpoch_{},nextRequest_{};
    bool dirtyEditor_{};
    // Worker-owned fields, never read by adapter-facing methods.
    appearance::Snapshot saved_{};
    std::string characterJson_;
    std::optional<appearance::Prepared> prepared_;
    bool CancelLocked(std::uint64_t) noexcept;
    bool PublishLocked(Purpose,std::uint64_t,const AppearanceValue&) noexcept;
    void Adopt(const appearance::Snapshot&);
    void CancelPrepared() noexcept;
};
// Ack is not self-authenticating: adapter proves a freshly applied actual local
// Roundtable actor, rebuilt current resources and matching geometry completion.
// Queueing/reloading a file, preview-only rendering or byte-copy alone is not
// sufficient. No engine work is performed by this controller.
}
