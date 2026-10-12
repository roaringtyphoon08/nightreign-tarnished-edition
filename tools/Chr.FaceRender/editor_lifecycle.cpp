#include "editor_lifecycle.h"
#include <limits>

namespace chr::render {
EditorLifecycle::Guard::Guard(EditorLifecycle& owner) noexcept : owner_(owner) {
    AcquireSRWLockExclusive(&owner_.lock_);
}
EditorLifecycle::Guard::~Guard() noexcept { ReleaseSRWLockExclusive(&owner_.lock_); }
bool EditorLifecycle::HasGuard(const Guard& guard) const noexcept { return &guard.owner_ == this; }
bool EditorLifecycle::Matches(EditorEpoch token) const noexcept {
    return !disabled_ && token && token.editor == editor_.editor && token.epoch == editor_.epoch;
}
bool EditorLifecycle::Mutating(const Preview& preview) const noexcept {
    for (auto serial : preview.mutations) if (serial) return true;
    return false;
}
bool EditorLifecycle::Matches(PreviewEpoch token) const noexcept {
    if (!Matches(token.editor) || token.slot >= EditorPreviewSlots) return false;
    const auto& preview = previews_[token.slot];
    return preview.alive && !Mutating(preview) && preview.avatar == token.avatar &&
        preview.revision == token.revision;
}
bool EditorLifecycle::Matches(GenerationTicket token) const noexcept {
    if (!Matches(token.preview) || !token.ordinal || token.ordinal > used_) return false;
    return previews_[token.preview.slot].ordinal == token.ordinal;
}
EditorEpoch EditorLifecycle::BeginEditor(const Guard& guard, std::uintptr_t editor,
    const std::uintptr_t (&previews)[EditorPreviewSlots]) noexcept {
    if (!HasGuard(guard) || disabled_ || editor_ || !editor ||
        nextEditor_ == (std::numeric_limits<std::uint64_t>::max)()) return {};
    for (std::size_t i = 0; i < EditorPreviewSlots; ++i) {
        if (!previews[i]) return {};
        for (std::size_t j = 0; j < i; ++j) if (previews[j] == previews[i]) return {};
    }
    editor_ = {editor, ++nextEditor_};
    for (std::size_t i = 0; i < EditorPreviewSlots; ++i) {
        previews_[i] = {};
        previews_[i].avatar = previews[i];
        previews_[i].alive = true;
    }
    return editor_;
}
EditorEpoch EditorLifecycle::CurrentEditor(const Guard& guard, std::uintptr_t editor) const noexcept {
    return HasGuard(guard) && Matches(editor_) && editor_.editor == editor ? editor_ : EditorEpoch{};
}
void EditorLifecycle::Retire(Preview& preview, RetiredGenerations& retired) noexcept {
    preview.inputValid = false;
    if (!preview.ordinal) return;
    auto& record = records_[preview.ordinal - 1];
    if (record.state == State::Published) {
        // Each fixed retained record is emitted at most once. Caller must not
        // alter count/records except by clearing the whole batch after consuming.
        if (retired.count < RetainedEditorGenerations) retired.records[retired.count++] = &record.value;
    }
    record.state = State::Retired;
    preview.ordinal = 0;
}
bool EditorLifecycle::EndEditor(const Guard& guard, EditorEpoch token, RetiredGenerations& retired) noexcept {
    if (!HasGuard(guard) || !Matches(token)) return false;
    for (auto& preview : previews_) { Retire(preview, retired); preview.alive = false; }
    editor_ = {};
    return true;
}
PreviewEpoch EditorLifecycle::CurrentPreview(const Guard& guard, EditorEpoch editor,
    std::uint32_t slot, std::uintptr_t avatar) const noexcept {
    if (!HasGuard(guard) || slot >= EditorPreviewSlots) return {};
    PreviewEpoch token{editor, avatar, previews_[slot].revision, slot};
    return Matches(token) ? token : PreviewEpoch{};
}
PreviewMutation EditorLifecycle::BeginMutation(const Guard& guard, EditorEpoch editor,
    std::uintptr_t avatar, PreviewChange change, RetiredGenerations& retired) noexcept {
    if (!HasGuard(guard) || !Matches(editor) || !avatar) return {};
    for (std::uint32_t slot = 0; slot < EditorPreviewSlots; ++slot) {
        auto& preview = previews_[slot];
        if (preview.avatar != avatar) continue;
        if (nextMutation_ == (std::numeric_limits<std::uint64_t>::max)() ||
            preview.revision == (std::numeric_limits<std::uint64_t>::max)()) {
            DisableAll(retired); return {};
        }
        for (auto& serial : preview.mutations) {
            if (serial) continue;
            serial = ++nextMutation_;
            Retire(preview, retired);
            ++preview.revision;
            if (change == PreviewChange::Destroy) preview.alive = false;
            return {editor, avatar, serial, slot};
        }
        DisableAll(retired); return {}; // Broken/unbounded native nesting: fail closed.
    }
    return {};
}
bool EditorLifecycle::EndMutation(const Guard& guard, PreviewMutation token) noexcept {
    if (!HasGuard(guard) || !Matches(token.editor) || token.slot >= EditorPreviewSlots || !token.serial) return false;
    auto& preview = previews_[token.slot];
    if (preview.avatar != token.avatar) return false;
    for (auto& serial : preview.mutations) {
        if (serial == token.serial) { serial = 0; return true; }
    }
    return false;
}
bool EditorLifecycle::RetirePreview(const Guard& guard, PreviewEpoch token, RetiredGenerations& retired) noexcept {
    if (!HasGuard(guard) || !Matches(token)) return false;
    auto& preview = previews_[token.slot];
    if (preview.revision == (std::numeric_limits<std::uint64_t>::max)()) { DisableAll(retired); return false; }
    Retire(preview, retired);
    ++preview.revision;
    return true;
}
GenerationTicket EditorLifecycle::Reserve(const Guard& guard, PreviewEpoch token,
    PreviewIdentity identity, RetiredGenerations& retired) noexcept {
    if (!HasGuard(guard) || !Matches(token) || !identity.assembly || !identity.part || !identity.model || !identity.resource)
        return {};
    auto& preview = previews_[token.slot];
    if (preview.ordinal) return {};
    // Ambiguous currently owned models must never get a submission selection.
    for (const auto& other : previews_) if (other.ordinal &&
        records_[other.ordinal - 1].value.identity.model == identity.model) return {};
    if (used_ == RetainedEditorGenerations) { DisableAll(retired); return {}; }
    GenerationTicket ticket{token, ++used_};
    auto& record = records_[ticket.ordinal - 1];
    record.value = {ticket, identity, nullptr};
    record.state = State::Preparing;
    preview.ordinal = ticket.ordinal;
    preview.inputValid = false;
    return ticket;
}
GenerationTicket EditorLifecycle::CurrentGeneration(const Guard& guard, PreviewEpoch preview) const noexcept {
    if (!HasGuard(guard) || !Matches(preview)) return {};
    return {preview, previews_[preview.slot].ordinal};
}
bool EditorLifecycle::Publish(const Guard& guard, GenerationTicket ticket, const void* payload) noexcept {
    if (!HasGuard(guard) || !Matches(ticket) || !payload) return false;
    auto& record = records_[ticket.ordinal - 1];
    if (record.state != State::Preparing) return false;
    record.value.payload = payload;
    record.state = State::Published;
    return true;
}
bool EditorLifecycle::SetInput(const Guard& guard, GenerationTicket ticket, std::uint8_t scalar,
    bool fingerprintMatches) noexcept {
    if (!HasGuard(guard) || !Matches(ticket) || records_[ticket.ordinal - 1].state != State::Published) return false;
    auto& preview = previews_[ticket.preview.slot];
    preview.scalar = scalar;
    preview.inputValid = fingerprintMatches;
    return true;
}
EditorSelection EditorLifecycle::Select(const Guard& guard, std::uintptr_t model,
    std::uintptr_t resource, std::uintptr_t resourceContext) const noexcept {
    if (!HasGuard(guard) || !Matches(editor_) || !model || !resource) return {};
    for (const auto& preview : previews_) {
        if (!preview.alive || Mutating(preview) || !preview.ordinal || !preview.inputValid) continue;
        const auto& record = records_[preview.ordinal - 1];
        const auto& identity = record.value.identity;
        if (record.state == State::Published && identity.model == model && identity.resource == resource &&
            identity.resourceContext == resourceContext) return {&record.value, preview.scalar};
    }
    return {};
}
void EditorLifecycle::DisableAll(RetiredGenerations& retired) noexcept {
    disabled_ = true;
    for (auto& preview : previews_) { Retire(preview, retired); preview.alive = false; }
    editor_ = {};
}
void EditorLifecycle::Disable(const Guard& guard, RetiredGenerations& retired) noexcept {
    if (HasGuard(guard)) DisableAll(retired);
}
bool EditorLifecycle::Disabled(const Guard& guard) const noexcept { return !HasGuard(guard) || disabled_; }
std::uint32_t EditorLifecycle::UsedGenerations(const Guard& guard) const noexcept { return HasGuard(guard) ? used_ : 0; }
} // namespace chr::render
