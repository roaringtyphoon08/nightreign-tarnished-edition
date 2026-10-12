#pragma once
// Original, engine-independent metadata lifetime registry. No native addresses,
// pointer traversal, engine callbacks, allocation, or GPU ownership lives here.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cstddef>
#include <cstdint>

namespace chr::render {
constexpr std::size_t EditorPreviewSlots = 4;
#ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
constexpr std::size_t RetainedEditorGenerations = 2048;
#elif defined(CHR_FACE_RENDER_HAIR_STYLES)
constexpr std::size_t RetainedEditorGenerations = 512;
#else
constexpr std::size_t RetainedEditorGenerations = 32;
#endif
constexpr std::size_t MaxNestedPreviewMutations = 8;

struct EditorEpoch {
    std::uintptr_t editor{};
    std::uint64_t epoch{};
    explicit operator bool() const noexcept { return editor && epoch; }
};
struct PreviewEpoch {
    EditorEpoch editor{};
    std::uintptr_t avatar{};
    std::uint64_t revision{};
    std::uint32_t slot{};
    explicit operator bool() const noexcept { return bool(editor) && avatar && revision; }
};
struct GenerationTicket {
    PreviewEpoch preview{};
    std::uint32_t ordinal{}; // 1..RetainedEditorGenerations, never reused.
    explicit operator bool() const noexcept { return bool(preview) && ordinal; }
};
struct PreviewMutation {
    EditorEpoch editor{};
    std::uintptr_t avatar{};
    std::uint64_t serial{};
    std::uint32_t slot{};
    explicit operator bool() const noexcept { return bool(editor) && avatar && serial; }
};
enum class PreviewChange { Reset, PreFree, Destroy };

struct PreviewIdentity {
    std::uintptr_t assembly{}, part{}, model{}, resource{}, resourceContext{};
};
struct RetainedGeneration {
    GenerationTicket ticket{};
    PreviewIdentity identity{};
    const void* payload{}; // External immutable metadata/helpers; retain to process exit.
};
struct RetiredGenerations {
    const RetainedGeneration* records[RetainedEditorGenerations]{};
    std::size_t count{};
    // Append-only batch; consume then assign {}. A record is reported once only.
};
struct EditorSelection {
    const RetainedGeneration* generation{};
    std::uint8_t scalar{};
    explicit operator bool() const noexcept { return generation != nullptr; }
};

// Retain the registry, published payloads, helper code and GPU data until process
// exit. A Selection is a borrowed immutable generation, not a lease on an engine
// object. Retirement stops new Select calls but cannot revoke a previous borrow.
// Integration must atomically disable helpers in RetiredGenerations if needed;
// never destroy them, and never walk engine pointers via a deferred Selection.
class EditorLifecycle final {
public:
    // Every method requires this exclusive guard. No recursive acquisition.
    // Hold it only for bounded copies/metadata/atomic helper disables. Never call
    // engine functions, allocate, do IO, or wait for another callback under it.
    // It serializes MOD operations, not engine writes. Covering every destructive
    // native boundary and proving snapshot validity remain integration duties.
    class Guard final {
    public:
        explicit Guard(EditorLifecycle& owner) noexcept;
        ~Guard() noexcept;
        Guard(const Guard&) = delete;
        Guard& operator=(const Guard&) = delete;
    private:
        friend class EditorLifecycle;
        EditorLifecycle& owner_;
    };
    EditorLifecycle() noexcept = default;
    EditorLifecycle(const EditorLifecycle&) = delete;
    EditorLifecycle& operator=(const EditorLifecycle&) = delete;

    EditorEpoch BeginEditor(const Guard&, std::uintptr_t editor,
        const std::uintptr_t (&previews)[EditorPreviewSlots]) noexcept;
    EditorEpoch CurrentEditor(const Guard&, std::uintptr_t editor) const noexcept;
    bool EndEditor(const Guard&, EditorEpoch, RetiredGenerations&) noexcept;
    PreviewEpoch CurrentPreview(const Guard&, EditorEpoch, std::uint32_t slot,
        std::uintptr_t avatar) const noexcept;
    // Call before original reset/pre-free/dtor. Nesting is supported (reset may
    // invoke pre-free). Call EndMutation after original, with no guard held over
    // original. Destruction is permanent for that binding. Failed/unknown hooks
    // must not infer an engine object is safe to inspect from an empty result.
    PreviewMutation BeginMutation(const Guard&, EditorEpoch, std::uintptr_t avatar,
        PreviewChange, RetiredGenerations&) noexcept;
    bool EndMutation(const Guard&, PreviewMutation) noexcept;
    bool RetirePreview(const Guard&, PreviewEpoch, RetiredGenerations&) noexcept;

    // Reserve while the bounded source snapshot is valid. Prepare the external
    // helper payload with owned data only, then Publish. Stale tickets fail.
    // Capacity exhaustion is terminal; no ordinal, storage or helper is reused.
    GenerationTicket Reserve(const Guard&, PreviewEpoch, PreviewIdentity,
        RetiredGenerations&) noexcept;
    GenerationTicket CurrentGeneration(const Guard&, PreviewEpoch) const noexcept;
    bool Publish(const Guard&, GenerationTicket, const void* retainedPayload) noexcept;
    bool SetInput(const Guard&, GenerationTicket, std::uint8_t scalar,
        bool fingerprintMatches) noexcept;
    EditorSelection Select(const Guard&, std::uintptr_t incomingModel,
        std::uintptr_t resource, std::uintptr_t resourceContext) const noexcept;
    void Disable(const Guard&, RetiredGenerations&) noexcept;
    bool Disabled(const Guard&) const noexcept;
    std::uint32_t UsedGenerations(const Guard&) const noexcept;
private:
    enum class State { Empty, Preparing, Published, Retired };
    struct Record { RetainedGeneration value{}; State state{State::Empty}; };
    struct Preview {
        std::uintptr_t avatar{};
        std::uint64_t revision{1};
        std::uint64_t mutations[MaxNestedPreviewMutations]{};
        std::uint32_t ordinal{};
        std::uint8_t scalar{};
        bool alive{}, inputValid{};
    };
    bool HasGuard(const Guard&) const noexcept;
    bool Matches(EditorEpoch) const noexcept;
    bool Matches(PreviewEpoch) const noexcept;
    bool Matches(GenerationTicket) const noexcept;
    bool Mutating(const Preview&) const noexcept;
    void Retire(Preview&, RetiredGenerations&) noexcept;
    void DisableAll(RetiredGenerations&) noexcept;
    SRWLOCK lock_ = SRWLOCK_INIT;
    bool disabled_{};
    EditorEpoch editor_{};
    std::uint64_t nextEditor_{}, nextMutation_{};
    std::uint32_t used_{};
    Preview previews_[EditorPreviewSlots]{};
    Record records_[RetainedEditorGenerations]{};
};
} // namespace chr::render
