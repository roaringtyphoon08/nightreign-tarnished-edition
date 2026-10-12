// Original startup integration for the verified single-control palette.
// Included inside runtime.cpp's private namespace. No engine implementation.
using StandaloneEditorUpdateFn = void(*)(void*, float, void*);
using StandaloneEditorDestroyFn = void*(*)(void*, unsigned);
using StandalonePreviewUpdateFn = void(*)(void*, void*);
using StandalonePreviewMutationFn = void(*)(void*);
StandaloneEditorUpdateFn originalStandaloneEditorUpdate = nullptr;
StandaloneEditorDestroyFn originalStandaloneEditorDestroy = nullptr;
StandalonePreviewUpdateFn originalStandalonePreviewUpdate = nullptr;
StandalonePreviewMutationFn originalStandaloneReset = nullptr, originalStandalonePreFree = nullptr;
EditorLifecycle lifecycle;
EditorEpoch editorEpoch{}; // All access under lifecycle.Guard.
uint64_t standaloneEditorSerial = 0;
uintptr_t editorPreviews[EditorPreviewSlots]{};
uint64_t standaloneUpdateSerial[EditorPreviewSlots]{}; // Guarded; monotonic across editor visits.
struct StandalonePayload {
    Identity identity{};
    uintptr_t resourceContext{};
    PaletteSelection* selection{};
    std::atomic<bool> prepared{false};
};
StandalonePayload retainedGenerations[RetainedEditorGenerations];
std::atomic<bool> standalonePoolReady{false};
std::atomic<uint32_t> editorVisits{0}, previewUpdates{0}, previewSnapshots{0}, previewMutations{0};
std::atomic<uint32_t> lifecycleRefusals{0}, lifecycleRetirements{0};
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
void (*standaloneBeforePublishTestHook)() = nullptr;
#endif

bool StandaloneActive() noexcept {
    return installed.load(std::memory_order_acquire) && !terminalDisabled.load(std::memory_order_acquire);
}
void DisableRetired(const RetiredGenerations& retired) noexcept {
    for (size_t i = 0; i < retired.count; ++i) {
        const auto* payload = static_cast<const StandalonePayload*>(retired.records[i]->payload);
        if (payload && payload->selection) payload->selection->Disable();
        lifecycleRetirements.fetch_add(1, std::memory_order_relaxed);
    }
}
void StandaloneDisable() noexcept {
    EditorLifecycle::Guard guard(lifecycle);
    RetiredGenerations retired{};
    lifecycle.Disable(guard, retired); DisableRetired(retired);
    editorEpoch = {};
}
// Worker only. All allocations and patch construction happen before admission.
// Partial allocation is retained too; no callback can observe it until Ready.
bool PrepareStandalonePool() noexcept {
    void* buffer = uploads.publishedBuffer(0);
    if (!PrivateBufferReady(buffer)) return false;
    for (auto& payload : retainedGenerations) {
        payload.selection = new(std::nothrow) PaletteSelection(buffer, PaletteBytes, &BindingHook, 1);
        if (!payload.selection) return false;
    }
    standalonePoolReady.store(true, std::memory_order_release);
    return true;
}
bool ReadEditorMembers(void* editor, uintptr_t (&members)[EditorPreviewSlots]) noexcept {
    __try {
        const auto address = reinterpret_cast<uintptr_t>(editor);
        if (!address || Read<uintptr_t>(address) != base + 0x2c52ea8) return false;
        for (size_t i = 0; i < EditorPreviewSlots; ++i) {
            members[i] = Read<uintptr_t>(address, 0xe48 + 8 * i);
            if (!members[i]) return false;
            for (size_t j = 0; j < i; ++j) if (members[j] == members[i]) return false;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
uintptr_t ReadPreviewInterface(void* interfacePointer) noexcept {
    __try {
        const auto address = reinterpret_cast<uintptr_t>(interfacePointer);
        if (!address || Read<uintptr_t>(address) != base + 0x2c97788 ||
            Read<uintptr_t>(address, 0x28) != base + 0xcfbca0) return 0;
        const auto avatar = Read<uintptr_t>(address, 0x20);
        return avatar && address == avatar + 0xb0 ? avatar : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
PreviewEpoch FindPreview(const EditorLifecycle::Guard& guard, uintptr_t avatar) noexcept {
    for (uint32_t i = 0; i < EditorPreviewSlots; ++i)
        if (editorPreviews[i] == avatar) return lifecycle.CurrentPreview(guard, editorEpoch, i, avatar);
    return {};
}
void StandaloneEditorUpdate(void* editor, float delta, void* flags) {
    uint64_t entrySerial = 0;
    {
        EditorLifecycle::Guard guard(lifecycle); entrySerial = standaloneEditorSerial;
    }
    originalStandaloneEditorUpdate(editor, delta, flags);
    if (!StandaloneActive()) return;
    EditorLifecycle::Guard guard(lifecycle);
    if (entrySerial != standaloneEditorSerial) return;
    uintptr_t members[EditorPreviewSlots]{};
    if (!ReadEditorMembers(editor, members)) {
        RetiredGenerations retired{};
        if (editorEpoch.editor == reinterpret_cast<uintptr_t>(editor)) {
            lifecycle.EndEditor(guard, editorEpoch, retired); editorEpoch = {};
            DisableRetired(retired);
        }
        lifecycleRefusals.fetch_add(1, std::memory_order_relaxed); return;
    }
    if (editorEpoch) {
        if (editorEpoch.editor == reinterpret_cast<uintptr_t>(editor) &&
            !memcmp(editorPreviews, members, sizeof(members))) return;
        // Unexpected simultaneous editor or changed membership: no guessed ownership.
        RetiredGenerations retired{}; lifecycle.Disable(guard, retired); DisableRetired(retired);
        editorEpoch = {}; lifecycleRefusals.fetch_add(1, std::memory_order_relaxed); return;
    }
    editorEpoch = lifecycle.BeginEditor(guard, reinterpret_cast<uintptr_t>(editor), members);
    if (editorEpoch) {
        ++standaloneEditorSerial;
        memcpy(editorPreviews, members, sizeof(members)); editorVisits.fetch_add(1, std::memory_order_relaxed);
    }
}
void* StandaloneEditorDestroy(void* editor, unsigned flags) {
    {
        EditorLifecycle::Guard guard(lifecycle);
        ++standaloneEditorSerial; // Invalidates any update completion, including an unadmitted editor.
        const auto epoch = lifecycle.CurrentEditor(guard, reinterpret_cast<uintptr_t>(editor));
        if (epoch) {
            RetiredGenerations retired{}; lifecycle.EndEditor(guard, epoch, retired); DisableRetired(retired);
            editorEpoch = {};
        }
    }
    return originalStandaloneEditorDestroy(editor, flags);
}
PreviewMutation BeginStandaloneMutation(void* avatar, PreviewChange change) noexcept {
    EditorLifecycle::Guard guard(lifecycle);
    RetiredGenerations retired{};
    const auto token = lifecycle.BeginMutation(guard, editorEpoch, reinterpret_cast<uintptr_t>(avatar), change, retired);
    DisableRetired(retired);
    if (token) previewMutations.fetch_add(1, std::memory_order_relaxed);
    return token;
}
void EndStandaloneMutation(PreviewMutation token) noexcept {
    if (!token) return;
    EditorLifecycle::Guard guard(lifecycle); lifecycle.EndMutation(guard, token);
}
void StandaloneReset(void* avatar) {
    const auto token = BeginStandaloneMutation(avatar, PreviewChange::Reset);
    originalStandaloneReset(avatar);
    EndStandaloneMutation(token);
}
void StandalonePreFree(void* avatar) {
    const auto token = BeginStandaloneMutation(avatar, PreviewChange::PreFree);
    originalStandalonePreFree(avatar);
    EndStandaloneMutation(token);
}
bool SnapshotStandalone(uintptr_t avatar, Identity& identity, uintptr_t& resourceContext) noexcept {
    __try {
        // Native reset is incremental. A callback return during its six passes
        // is not permission to re-admit parts that are still being dismantled.
        if (Read<uint32_t>(avatar, 0xa9c) != 0 || !Snapshot(reinterpret_cast<void*>(avatar), 0, identity)) return false;
        resourceContext = Read<uintptr_t>(identity.model, 0x78);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void StandalonePreviewUpdate(void* interfacePointer, void* context) {
    if (!StandaloneActive()) { originalStandalonePreviewUpdate(interfacePointer, context); return; }
    const auto avatar = ReadPreviewInterface(interfacePointer);
    PreviewEpoch before{};
    uint64_t updateSerial = 0;
    if (avatar && StandaloneActive()) {
        EditorLifecycle::Guard guard(lifecycle);
        before = FindPreview(guard, avatar);
        // The original callback may rebuild parts. New submissions cannot use
        // the prior cached input until the post-update snapshot succeeds.
        if (before) {
            updateSerial = ++standaloneUpdateSerial[before.slot];
            lifecycle.SetInput(guard, lifecycle.CurrentGeneration(guard, before), 0, false);
        }
    }
    originalStandalonePreviewUpdate(interfacePointer, context);
    if (!before || !StandaloneActive() || !standalonePoolReady.load(std::memory_order_acquire)) return;
    previewUpdates.fetch_add(1, std::memory_order_relaxed);
    GenerationTicket ticket{};
    uint8_t scalar = 0;
    bool fingerprint = false;
    {
        EditorLifecycle::Guard guard(lifecycle);
        const auto current = FindPreview(guard, avatar);
        if (!current || current.editor.epoch != before.editor.epoch || current.revision != before.revision ||
            standaloneUpdateSerial[current.slot] != updateSerial) return;
        Identity identity{}, recheck{}; uintptr_t resourceContext = 0, recheckContext = 0;
        const bool valid = SnapshotStandalone(avatar, identity, resourceContext);
        fingerprint = valid && ObservePaletteInput(avatar, scalar);
        if (!valid || !SnapshotStandalone(avatar, recheck, recheckContext) ||
            !Equal(identity, recheck) || resourceContext != recheckContext) {
            RetiredGenerations retired{}; lifecycle.RetirePreview(guard, current, retired); DisableRetired(retired);
            return;
        }
        previewSnapshots.fetch_add(1, std::memory_order_relaxed);
        ticket = lifecycle.CurrentGeneration(guard, current);
        if (ticket) {
            const auto& payload = retainedGenerations[ticket.ordinal - 1];
            if (Equal(payload.identity, identity) && payload.resourceContext == resourceContext) {
                if (payload.prepared.load(std::memory_order_acquire)) lifecycle.SetInput(guard, ticket, scalar, fingerprint);
                return;
            }
            RetiredGenerations retired{}; lifecycle.RetirePreview(guard, current, retired); DisableRetired(retired);
        }
        const auto refreshed = FindPreview(guard, avatar);
        RetiredGenerations retired{};
        ticket = lifecycle.Reserve(guard, refreshed,
            {identity.assembly, identity.part, identity.model, identity.resource, resourceContext}, retired);
        DisableRetired(retired);
        if (!ticket) { lifecycleRefusals.fetch_add(1, std::memory_order_relaxed); return; }
        auto& payload = retainedGenerations[ticket.ordinal - 1];
        payload.identity = identity; payload.resourceContext = resourceContext;
    }
    // Owned snapshot only from here. Preparation has no native reads/calls/IO.
    auto& payload = retainedGenerations[ticket.ordinal - 1];
    SourceBinding sources[PaletteMeshes];
    for (size_t i = 0; i < PaletteMeshes; ++i) {
        const auto& source = SourceMeshes[13 + i]; const auto& mesh = payload.identity.meshes[13 + i];
        sources[i] = {source.meshIndex, source.vertexCount, source.sourceByteOffset, 0,
            reinterpret_cast<void*>(mesh.mesh), reinterpret_cast<void*>(mesh.streams[0].record)};
    }
    const auto key = PaletteKey(payload.identity, ticket.ordinal - 1);
    const bool prepared = payload.selection->PrepareOwner(0, key, sources);
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
    if (standaloneBeforePublishTestHook) standaloneBeforePublishTestHook();
#endif
    {
        EditorLifecycle::Guard guard(lifecycle);
        if (!prepared || !lifecycle.Publish(guard, ticket, &payload)) {
            payload.selection->Disable(); lifecycleRefusals.fetch_add(1, std::memory_order_relaxed); return;
        }
        payload.prepared.store(true, std::memory_order_release);
        lifecycle.SetInput(guard, ticket, scalar,
            fingerprint && standaloneUpdateSerial[ticket.preview.slot] == updateSerial);
        registered.fetch_add(1, std::memory_order_relaxed);
    }
}
bool ReadIncomingResource(void* interfacePointer, uintptr_t& resource, uintptr_t& resourceContext) noexcept {
    // The native call supplies this stack aggregate. No cached engine object is dereferenced.
    __try {
        const auto pointer = reinterpret_cast<uintptr_t>(interfacePointer);
        if (!pointer || Read<uintptr_t>(pointer) != base + 0x2c93388) return false;
        resource = Read<uintptr_t>(pointer, 8); resourceContext = Read<uintptr_t>(pointer, 16);
        return resource != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
Patch* StandaloneSelect(void* model, void* interfacePointer) noexcept {
    uintptr_t resource = 0, resourceContext = 0;
    if (!ReadIncomingResource(interfacePointer, resource, resourceContext)) return nullptr;
    EditorLifecycle::Guard guard(lifecycle);
    const auto selection = lifecycle.Select(guard, reinterpret_cast<uintptr_t>(model), resource, resourceContext);
    if (!selection) return nullptr;
    const auto& record = *selection.generation;
    const auto& payload = *static_cast<const StandalonePayload*>(record.payload);
    auto* patch = payload.selection->Select(0, PaletteKey(payload.identity, record.ticket.ordinal - 1), selection.scalar, true);
    if (patch) {
        eligibleDraws.fetch_add(1, std::memory_order_relaxed);
        selectedValues[record.ticket.preview.slot].store(selection.scalar, std::memory_order_relaxed);
        selectionCounts[record.ticket.preview.slot].fetch_add(1, std::memory_order_relaxed);
    }
    return patch;
}
