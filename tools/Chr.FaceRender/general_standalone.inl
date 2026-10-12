// Original general CPU-draft integration. Include inside runtime's namespace
// instead of standalone.inl, after the face queue/evaluator/arena headers.
// Worker evaluation and append use owned memory only; no engine call is made.
using StandaloneEditorUpdateFn = void(*)(void*, float, void*);
using StandaloneEditorDestroyFn = void*(*)(void*, unsigned);
using StandalonePreviewUpdateFn = void(*)(void*, void*);
using StandalonePreviewMutationFn = void(*)(void*);
StandaloneEditorUpdateFn originalStandaloneEditorUpdate = nullptr;
StandaloneEditorDestroyFn originalStandaloneEditorDestroy = nullptr;
StandalonePreviewUpdateFn originalStandalonePreviewUpdate = nullptr;
StandalonePreviewMutationFn originalStandaloneReset = nullptr, originalStandalonePreFree = nullptr;
EditorLifecycle lifecycle;
FaceWorkQueue generalFaceQueue;
EditorEpoch editorEpoch{};
uint64_t standaloneEditorSerial = 0;
uintptr_t editorPreviews[EditorPreviewSlots]{};
uint64_t standaloneUpdateSerial[EditorPreviewSlots]{};
uint32_t generalUpdatesInProgress[EditorPreviewSlots]{}; // Guarded, including nested callbacks.
constexpr size_t GeneralPatchLimit = 4096;
constexpr uint64_t GeneralDraftSettleMs = 200;
#ifdef CHR_FACE_RENDER_LASHES
constexpr size_t GeneralLashOffset=FacePacketV1::SelectedBytes+ChrFaceGenBrowPositionBytesV1;
constexpr size_t GeneralBundleBytes=GeneralLashOffset+ChrFaceGenLashPositionBytesV1
#ifdef CHR_FACE_RENDER_EYES
    +13856
#endif
    ;
uint64_t generalLashContext=0;
#elif defined(CHR_FACE_RENDER_BROWS)
constexpr size_t GeneralBundleBytes=FacePacketV1::SelectedBytes+ChrFaceGenBrowPositionBytesV1;
#else
constexpr size_t GeneralBundleBytes=FacePacketV1::SelectedBytes;
#endif
#ifdef CHR_FACE_RENDER_BROWS
uint64_t generalBrowContext=0; // Immutable CPU context retained with the pinned module.
#endif
#ifdef CHR_FACE_RENDER_STYLE_VARIANTS
#ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
constexpr size_t GeneralBundleCapacity=FaceTemplatePacketV1::MaximumSelectedBytes+18704+38496
#else
constexpr size_t GeneralBundleCapacity=FacePacketV1::SelectedBytes+18704+38496
#endif
#ifdef CHR_FACE_RENDER_EYES
    +13856
#endif
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
    +10784
#endif
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
    +101696
#endif
    ;
uint64_t generalBrowStyles[17]{},generalLashStyles[4]{};
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
uint64_t generalBeardStyles[12]{};
#endif
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
uint64_t generalAccessoryStyles[11]{}; // Only0,1,2,10 are admitted;0 is empty.
#endif
#ifdef CHR_FACE_RENDER_EYES
uint64_t generalEyeContext=0;
#endif
uint64_t StyleContext(uint32_t family,uint32_t selector) noexcept {
    if(!IsVerifiedStyleSelector(family,selector)) return 0;
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
    if(family==4)return generalBeardStyles[selector];
#endif
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
    if(family==5) return generalAccessoryStyles[selector];
#endif
#ifdef CHR_FACE_RENDER_EYES
    if(family==2) return generalEyeContext;
#endif
    if(family==2) return 0;
    if(family!=3 && family!=7) return 0;
    return family==3 ? generalBrowStyles[selector] : generalLashStyles[selector];
}
#else
constexpr size_t GeneralBundleCapacity=GeneralBundleBytes;
#endif
struct GeneralPatchNode { Patch patch; GeneralPatchNode* next = nullptr; FaceWorkTicket work{}; FaceDraft draft{};
#ifdef CHR_FACE_RENDER_EYE_SUBMISSION
    EyeBindingMetadata eyeObservation{};
#endif
};
struct StandalonePayload {
    Identity identity{}; // Written once at generation admission; never rewritten.
    uintptr_t resourceContext{};
    GenerationTicket owner{};
    FaceWorkTicket desired{}; // All mutable publication fields under lifecycle guard.
    bool snapshotCurrent = false; // Only a verified post-update copy may enable worker publication.
    uint64_t changedAt = 0;
    GeneralPatchNode* patches = nullptr;
    GeneralPatchNode* selected = nullptr;
    std::atomic<bool> prepared{false};
};
StandalonePayload retainedGenerations[RetainedEditorGenerations];
GeneralPatchNode* generalPatchNodes = nullptr; // Retain until process exit, including failure.
size_t generalPatchUsed = 0; // Lifecycle guard; no node reuse.
std::shared_ptr<const FaceCpuContext> generalCpuContext; // Set once before pool Ready.
#ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
std::shared_ptr<const FaceTemplateCpuContext> generalFaceTemplates[18]; // Startup-only, immutable thereafter.
size_t FaceTemplateIndex(uint32_t selector) noexcept { return (selector/10)*3+selector%10; }
#endif
FaceOwnedResult generalCompletionMarker; // Permanent reference; releases under guards cannot destroy it.
std::atomic<bool> standalonePoolReady{false};
std::atomic_flag generalWorking = ATOMIC_FLAG_INIT;
std::atomic<uint32_t> editorVisits{0}, previewUpdates{0}, previewSnapshots{0}, previewMutations{0};
std::atomic<uint32_t> lifecycleRefusals{0}, lifecycleRetirements{0};
std::atomic<uint32_t> generalEvaluations{0}, generalPublished{0}, generalStale{0}, generalFailures{0};
std::atomic<uint32_t> generalCapacityRejected{0};
std::atomic<uint32_t> generalCoalesced{0}, generalReused{0};
enum class GeneralFailureReason : uint32_t { None, CpuResult, ArenaAppend, HelperCapacity, HelperValidation, BrowCpuResult, LashCpuResult, EyeCpuResult, AccessoryCpuResult };
std::atomic<GeneralFailureReason> generalFailureReason{GeneralFailureReason::None};
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
using GeneralEvaluationTestFn = FaceEvaluationStatus(*)(std::shared_ptr<const FaceCpuContext>,
    const FaceWorkItem&, const FaceEvaluationEligibility&, FaceCompletedWork&) noexcept;
GeneralEvaluationTestFn generalEvaluationTestHook = nullptr;
#ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
using GeneralTemplateEvaluationTestFn = FaceEvaluationStatus(*)(std::shared_ptr<const FaceTemplateCpuContext>,
    const FaceWorkItem&,const FaceEvaluationEligibility&,uint32_t,size_t,FaceCompletedWork&) noexcept;
GeneralTemplateEvaluationTestFn generalTemplateEvaluationTestHook = nullptr;
#endif
#ifdef CHR_FACE_RENDER_BROWS
int (*generalBrowEvaluationTestHook)(uint64_t,const float*,size_t,uint32_t,uint8_t*,size_t) noexcept=nullptr;
#endif
#ifdef CHR_FACE_RENDER_LASHES
int (*generalLashEvaluationTestHook)(uint64_t,const float*,size_t,uint32_t,uint8_t*,size_t) noexcept=nullptr;
#endif
#ifdef CHR_FACE_RENDER_EYES
int (*generalEyeEvaluationTestHook)(uint64_t,const float*,size_t,uint32_t,uint8_t*,size_t) noexcept=nullptr;
#endif
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
int (*generalAccessoryEvaluationTestHook)(uint64_t,const float*,size_t,uint32_t,uint8_t*,size_t) noexcept=nullptr;
#endif
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
int (*generalBeardEvaluationTestHook)(uint64_t,const float*,size_t,uint32_t,uint8_t*,size_t) noexcept=nullptr;
#endif
bool (*generalAppendTestHook)(const void*, uint32_t, ArenaSlice&) noexcept = nullptr;
void (*generalAfterEvaluateTestHook)() = nullptr;
void (*generalAfterAppendTestHook)() = nullptr;
void (*generalBeforePublishTestHook)() = nullptr;
bool generalArenaReadyTest = false;
uint32_t generalArenaBytesTest = 64u*1024u*1024u;
uint64_t generalClockTest = 1;
#endif
uint64_t GeneralNow() noexcept {
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
    return generalClockTest;
#else
    return GetTickCount64();
#endif
}
bool StandaloneActive() noexcept {
    return installed.load(std::memory_order_acquire) && !terminalDisabled.load(std::memory_order_acquire);
}
FaceOwnerKey GeneralOwner(GenerationTicket owner) noexcept {
    return {owner.preview.editor.epoch, owner.preview.revision, owner.ordinal};
}
bool SameGeneralDraft(FaceWorkTicket a, FaceWorkTicket b) noexcept {
    return a && b && a.slot==b.slot && a.bindingSerial==b.bindingSerial && a.draftSerial==b.draftSerial &&
        a.owner.editorEpoch==b.owner.editorEpoch && a.owner.previewRevision==b.owner.previewRevision &&
        a.owner.generationOrdinal==b.owner.generationOrdinal;
}
void DisableRetired(const RetiredGenerations& retired) noexcept {
    for(size_t i=0;i<retired.count;++i) {
        auto* payload=const_cast<StandalonePayload*>(static_cast<const StandalonePayload*>(retired.records[i]->payload));
        if(payload) {
            generalFaceQueue.Retire(payload->owner.preview.slot,GeneralOwner(payload->owner));
            for(auto* node=payload->patches;node;node=node->next) node->patch.enabled.store(false,std::memory_order_release);
            payload->selected=nullptr; payload->desired={}; payload->snapshotCurrent=false;
        }
        lifecycleRetirements.fetch_add(1,std::memory_order_relaxed);
    }
}
void StandaloneDisable() noexcept {
    EditorLifecycle::Guard guard(lifecycle);
    RetiredGenerations retired{}; lifecycle.Disable(guard,retired); DisableRetired(retired);
    generalFaceQueue.Disable(); editorEpoch={};
}
bool GeneralArenaReady() noexcept {
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
    if(generalArenaReadyTest) return true;
#endif
    return mappedArena.state()==ArenaState::Ready;
}
uint32_t GeneralArenaBytes() noexcept {
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
    if(generalArenaReadyTest) return generalArenaBytesTest;
#endif
    return mappedArena.diagnostics().requestedBytes;
}
bool PrepareGeneralContext(const uint8_t* bytes, size_t size) noexcept {
    if(generalCpuContext || standalonePoolReady.load(std::memory_order_acquire)) return false;
    generalCpuContext=FaceCpuContext::Create(bytes,size);
    return bool(generalCpuContext);
}
bool PrepareStandalonePool() noexcept {
    if(generalPatchNodes || standalonePoolReady.load(std::memory_order_acquire) || !GeneralArenaReady()) return false;
    #ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
    bool cpuReady=true;for(const auto& context:generalFaceTemplates) cpuReady=cpuReady && bool(context);
#else
    bool cpuReady=bool(generalCpuContext);
#endif
#ifdef CHR_FACE_RENDER_BROWS
    cpuReady=cpuReady && generalBrowContext;
#endif
#ifdef CHR_FACE_RENDER_LASHES
    cpuReady=cpuReady && generalLashContext;
#endif
#ifdef CHR_FACE_RENDER_EYES
    cpuReady=cpuReady && generalEyeContext;
#endif
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
    for(uint32_t selector:{1u,2u,10u}) cpuReady=cpuReady && generalAccessoryStyles[selector];
#endif
#if defined(CHR_FACE_RENDER_RUNTIME_TEST) && !defined(CHR_FACE_RENDER_APPEARANCE_VARIANTS)
    cpuReady=cpuReady || generalEvaluationTestHook;
#endif
    if(!cpuReady) return false;
    generalPatchNodes=new(std::nothrow) GeneralPatchNode[GeneralPatchLimit];
    if(!generalPatchNodes) return false;
    try { generalCompletionMarker=std::make_shared<const FaceResultBytes>(1,uint8_t{1}); }
    catch(...) { return false; }
    standalonePoolReady.store(true,std::memory_order_release);
    return true;
}
bool ReadEditorMembers(void* editor, uintptr_t (&members)[EditorPreviewSlots]) noexcept {
    __try {
        const auto address=reinterpret_cast<uintptr_t>(editor);
        if(!address || Read<uintptr_t>(address)!=base+0x2c52ea8) return false;
        for(size_t i=0;i<EditorPreviewSlots;++i) {
            members[i]=Read<uintptr_t>(address,0xe48+8*i); if(!members[i]) return false;
            for(size_t j=0;j<i;++j) if(members[j]==members[i]) return false;
        }
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
uintptr_t ReadPreviewInterface(void* pointer) noexcept {
    __try {
        const auto address=reinterpret_cast<uintptr_t>(pointer);
        if(!address || Read<uintptr_t>(address)!=base+0x2c97788 || Read<uintptr_t>(address,0x28)!=base+0xcfbca0) return 0;
        const auto avatar=Read<uintptr_t>(address,0x20);
        return avatar && address==avatar+0xb0 ? avatar : 0;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
PreviewEpoch FindPreview(const EditorLifecycle::Guard& guard, uintptr_t avatar) noexcept {
    for(uint32_t i=0;i<EditorPreviewSlots;++i)
        if(editorPreviews[i]==avatar) return lifecycle.CurrentPreview(guard,editorEpoch,i,avatar);
    return {};
}
void StandaloneEditorUpdate(void* editor,float delta,void* flags) {
    uint64_t serial;
    { EditorLifecycle::Guard guard(lifecycle); serial=standaloneEditorSerial; }
    originalStandaloneEditorUpdate(editor,delta,flags);
    if(!StandaloneActive()) return;
    EditorLifecycle::Guard guard(lifecycle);
    if(serial!=standaloneEditorSerial) return;
    uintptr_t members[EditorPreviewSlots]{};
    if(!ReadEditorMembers(editor,members)) {
        if(editorEpoch.editor==reinterpret_cast<uintptr_t>(editor)) {
            RetiredGenerations retired{}; lifecycle.EndEditor(guard,editorEpoch,retired); DisableRetired(retired); editorEpoch={};
        }
        lifecycleRefusals.fetch_add(1,std::memory_order_relaxed); return;
    }
    if(editorEpoch) {
        if(editorEpoch.editor==reinterpret_cast<uintptr_t>(editor) && !memcmp(editorPreviews,members,sizeof(members))) return;
        RetiredGenerations retired{}; lifecycle.Disable(guard,retired); DisableRetired(retired);
        generalFaceQueue.Disable(); editorEpoch={}; lifecycleRefusals.fetch_add(1,std::memory_order_relaxed); return;
    }
    editorEpoch=lifecycle.BeginEditor(guard,reinterpret_cast<uintptr_t>(editor),members);
    if(editorEpoch) { ++standaloneEditorSerial; memcpy(editorPreviews,members,sizeof(members)); editorVisits.fetch_add(1); }
}
void* StandaloneEditorDestroy(void* editor,unsigned flags) {
    { EditorLifecycle::Guard guard(lifecycle);
      ++standaloneEditorSerial;
      const auto epoch=lifecycle.CurrentEditor(guard,reinterpret_cast<uintptr_t>(editor));
      if(epoch) { RetiredGenerations retired{}; lifecycle.EndEditor(guard,epoch,retired); DisableRetired(retired); editorEpoch={}; } }
    return originalStandaloneEditorDestroy(editor,flags);
}
PreviewMutation BeginStandaloneMutation(void* avatar,PreviewChange change) noexcept {
#ifdef CHR_FACE_RENDER_THUMBNAILS
    ThumbnailRetire(avatar);
#endif
#ifdef CHR_FACE_RENDER_THUMBNAIL_OBSERVE
    thumbnailObserver.Retire(reinterpret_cast<uintptr_t>(avatar));
#endif
    EditorLifecycle::Guard guard(lifecycle); RetiredGenerations retired{};
    auto token=lifecycle.BeginMutation(guard,editorEpoch,reinterpret_cast<uintptr_t>(avatar),change,retired);
    DisableRetired(retired); if(token) previewMutations.fetch_add(1); return token;
}
void EndStandaloneMutation(PreviewMutation token) noexcept {
    if(token) { EditorLifecycle::Guard guard(lifecycle); lifecycle.EndMutation(guard,token); }
}
void StandaloneReset(void* avatar) { auto token=BeginStandaloneMutation(avatar,PreviewChange::Reset); originalStandaloneReset(avatar); EndStandaloneMutation(token); }
void StandalonePreFree(void* avatar) { auto token=BeginStandaloneMutation(avatar,PreviewChange::PreFree); originalStandalonePreFree(avatar); EndStandaloneMutation(token); }
bool SnapshotStandalone(uintptr_t avatar,Identity& identity,uintptr_t& resourceContext) noexcept {
    __try {
        if(Read<uint32_t>(avatar,0xa9c)!=0 || !Snapshot(reinterpret_cast<void*>(avatar),0,identity)) return false;
#ifdef CHR_FACE_RENDER_STYLE_VARIANTS
        if(!SnapshotStyle(identity,3,identity.brow) || !SnapshotStyle(identity,7,identity.lash)) return false;
#ifdef CHR_FACE_RENDER_EYES
        if(!SnapshotStyle(identity,2,identity.eye)) return false;
#endif
#else
#ifdef CHR_FACE_RENDER_BROWS
        if(!SnapshotBrow(identity,identity.brow)) return false;
#endif
#ifdef CHR_FACE_RENDER_LASHES
        if(!SnapshotLash(identity,identity.lash)) return false;
#endif
#endif
#ifdef CHR_FACE_RENDER_HAIR_STYLES
        if(!SnapshotHair(identity,identity.hair)) return false;
#endif
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
        if(!SnapshotCosmetics(identity)) return false;
#endif
        resourceContext=Read<uintptr_t>(identity.model,0x78); return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
InputResult ReadGeneralInput(uintptr_t avatar,FaceDraft& out) noexcept {
    __try {
        if(!avatar || Read<uintptr_t>(avatar)!=base+0x2c98210) return InputResult::Fault;
        FaceDraft first{},descriptor{},again{},descriptorAgain{};
        CopyControlBytes(first.data(),avatar+0x258); CopyControlBytes(descriptor.data(),avatar+0x870);
        CopyControlBytes(again.data(),avatar+0x258); CopyControlBytes(descriptorAgain.data(),avatar+0x870);
        if(Read<uintptr_t>(avatar)!=base+0x2c98210) return InputResult::Fault;
        if(first!=descriptor || first!=again || first!=descriptorAgain) return InputResult::Unstable;
        uint32_t version,size; memcpy(&version,first.data()+4,4); memcpy(&size,first.data()+8,4);
        if(memcmp(first.data(),"FACE",4) || version!=4 || size!=FaceDraftBytes) return InputResult::Fingerprint;
#ifdef CHR_FACE_RENDER_HAIR_STYLES
        constexpr bool verifiedHairStyles=true;
#else
        constexpr bool verifiedHairStyles=false;
#endif
#ifdef CHR_FACE_RENDER_STYLE_VARIANTS
        constexpr bool verifiedStyleVariants=true;
#else
        constexpr bool verifiedStyleVariants=false;
#endif
        #ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
        constexpr bool verifiedAppearanceVariants=true;
#else
        constexpr bool verifiedAppearanceVariants=false;
#endif
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
        constexpr bool verifiedCosmeticVariants=true;
#else
        constexpr bool verifiedCosmeticVariants=false;
#endif
        if(!CompatibleGeneralFaceDraft(first.data(),chr_face_source::kReferenceFaceBytes,verifiedHairStyles,
            verifiedStyleVariants,verifiedAppearanceVariants,verifiedCosmeticVariants)) return InputResult::Fingerprint;
        out=first; return InputResult::Ok;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return InputResult::Fault; }
}
void InvalidateGeneralInput(const EditorLifecycle::Guard& guard,GenerationTicket ticket) noexcept {
    if(!ticket) return;
    auto& payload=retainedGenerations[ticket.ordinal-1];
    generalFaceQueue.Cancel(ticket.preview.slot,GeneralOwner(ticket));
    for(auto* node=payload.patches;node;node=node->next) node->patch.enabled.store(false,std::memory_order_release);
    payload.selected=nullptr; payload.desired={}; payload.snapshotCurrent=false; lifecycle.SetInput(guard,ticket,0,false);
}
void StandalonePreviewUpdate(void* interfacePointer,void* context) {
    if(!StandaloneActive()) { originalStandalonePreviewUpdate(interfacePointer,context); return; }
#ifdef CHR_FACE_RENDER_THUMBNAIL_OBSERVE
    ObserveThumbnailBefore(interfacePointer);
#endif
    const auto avatar=ReadPreviewInterface(interfacePointer); PreviewEpoch before{}; uint64_t serial=0;
    if(avatar) { EditorLifecycle::Guard guard(lifecycle); before=FindPreview(guard,avatar);
        if(before) { serial=++standaloneUpdateSerial[before.slot]; ++generalUpdatesInProgress[before.slot];
            const auto ticket=lifecycle.CurrentGeneration(guard,before);
            if(ticket) retainedGenerations[ticket.ordinal-1].snapshotCurrent=false;
            lifecycle.SetInput(guard,ticket,0,false); } }
    originalStandalonePreviewUpdate(interfacePointer,context);
    if(!before) return;
    EditorLifecycle::Guard guard(lifecycle);
    --generalUpdatesInProgress[before.slot];
    if(!StandaloneActive() || !standalonePoolReady.load(std::memory_order_acquire) || generalUpdatesInProgress[before.slot]) return;
    previewUpdates.fetch_add(1);
    auto current=FindPreview(guard,avatar);
    if(!current || current.editor.epoch!=before.editor.epoch || current.revision!=before.revision || standaloneUpdateSerial[current.slot]!=serial) return;
    Identity identity{},recheck{}; uintptr_t resourceContext=0,recheckContext=0; FaceDraft draft{};
    const bool valid=SnapshotStandalone(avatar,identity,resourceContext);
    auto input=valid ? ReadGeneralInput(avatar,draft) : InputResult::Fault;
#ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
    if(input==InputResult::Ok) {
        uint32_t copiedBeard=~0u;memcpy(&copiedBeard,draft.data()+0x1c,sizeof(copiedBeard));
        if(AppearanceSelector(draft.data())!=identity.appearanceSelector || copiedBeard!=identity.beard.selector) input=InputResult::Unstable;
    }
#endif
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
    if(input==InputResult::Ok && (CosmeticSelector(draft.data(),false)!=identity.accessory.selector ||
        CosmeticSelector(draft.data(),true)!=identity.decal.selector)) input=InputResult::Unstable;
#endif
    if(!valid || !SnapshotStandalone(avatar,recheck,recheckContext) || !Equal(identity,recheck) || resourceContext!=recheckContext) {
        RetiredGenerations retired{}; lifecycle.RetirePreview(guard,current,retired); DisableRetired(retired); return;
    }
    previewSnapshots.fetch_add(1);
    auto ticket=lifecycle.CurrentGeneration(guard,current);
    if(input!=InputResult::Ok) {
        if(input==InputResult::Unstable) inputUnstable.fetch_add(1);
        if(input==InputResult::Fingerprint) inputFingerprintRejected.fetch_add(1);
        if(input==InputResult::Fault) inputFaults.fetch_add(1);
        InvalidateGeneralInput(guard,ticket); return;
    }
    if(ticket) {
        auto& payload=retainedGenerations[ticket.ordinal-1];
        if(!Equal(payload.identity,identity) || payload.resourceContext!=resourceContext) {
            RetiredGenerations retired{}; lifecycle.RetirePreview(guard,current,retired); DisableRetired(retired); ticket={};
        }
    }
    if(!ticket) {
        current=FindPreview(guard,avatar); RetiredGenerations retired{};
        ticket=lifecycle.Reserve(guard,current,{identity.assembly,identity.part,identity.model,identity.resource,resourceContext},retired);
        DisableRetired(retired);
        if(!ticket) { lifecycleRefusals.fetch_add(1); return; }
        auto& payload=retainedGenerations[ticket.ordinal-1];
        payload.identity=identity; payload.resourceContext=resourceContext; payload.owner=ticket;
        if(!generalFaceQueue.Bind(ticket.preview.slot,GeneralOwner(ticket)) || !lifecycle.Publish(guard,ticket,&payload)) {
            generalFaceQueue.Retire(ticket.preview.slot,GeneralOwner(ticket));
            lifecycle.RetirePreview(guard,current,retired); DisableRetired(retired); lifecycleRefusals.fetch_add(1); return;
        }
        payload.prepared.store(true,std::memory_order_release); registered.fetch_add(1);
    }
    auto& payload=retainedGenerations[ticket.ordinal-1]; FaceWorkTicket desired{};
    if(!generalFaceQueue.Enqueue(ticket.preview.slot,GeneralOwner(ticket),draft,desired)) {
        InvalidateGeneralInput(guard,ticket); lifecycleRefusals.fetch_add(1); return;
    }
    if(!SameGeneralDraft(payload.desired,desired)) {
        payload.changedAt=GeneralNow();
    }
    payload.desired=desired; payload.snapshotCurrent=true;
    // A completed immutable shape remains valid for this exact resource owner
    // while a newer compatible draft settles or computes. Report the displayed
    // scalar, not a requested scalar that has not reached the GPU yet.
    lifecycle.SetInput(guard,ticket,payload.selected ? payload.selected->draft[0x30] : 0,payload.selected!=nullptr);
}
bool ReadIncomingResource(void* pointer,uintptr_t& resource,uintptr_t& context) noexcept {
    __try { const auto address=reinterpret_cast<uintptr_t>(pointer);
      if(!address || Read<uintptr_t>(address)!=base+0x2c93388) return false;
      resource=Read<uintptr_t>(address,8); context=Read<uintptr_t>(address,16); return resource!=0;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
Patch* StandaloneSelect(void* model,void* interfacePointer
#ifdef CHR_FACE_RENDER_EYE_SUBMISSION
    ,EyeSubmissionOwner* eyeOwner=nullptr
#endif
) noexcept {
    uintptr_t resource=0,context=0; if(!ReadIncomingResource(interfacePointer,resource,context)) return nullptr;
    EditorLifecycle::Guard guard(lifecycle);
    if(!editorEpoch||lifecycle.CurrentEditor(guard,editorEpoch.editor).epoch!=editorEpoch.epoch)return nullptr;
    auto selected=lifecycle.Select(guard,reinterpret_cast<uintptr_t>(model),resource,context);
#ifdef CHR_FACE_RENDER_BROWS
    if(!selected) {
      const StandalonePayload* child=nullptr;
      // Retention is for borrowed deferred helpers, not lookup authority. Only
      // four current preview generations can admit a new child submission.
      for(uint32_t slot=0;slot<EditorPreviewSlots;++slot) {
        const auto preview=lifecycle.CurrentPreview(guard,editorEpoch,slot,editorPreviews[slot]);
        const auto current=lifecycle.CurrentGeneration(guard,preview);
        if(!current||current.ordinal>RetainedEditorGenerations)continue;
        const auto& candidate=retainedGenerations[current.ordinal-1];
        if(candidate.owner.ordinal!=current.ordinal)continue;
        const auto& b=candidate.identity.brow;
        bool matches=b.model==reinterpret_cast<uintptr_t>(model) && b.resource==resource && b.context==context;
#ifdef CHR_FACE_RENDER_LASHES
        const auto& lash=candidate.identity.lash;
        matches=matches || (lash.model==reinterpret_cast<uintptr_t>(model) && lash.resource==resource && lash.context==context);
#endif
#ifdef CHR_FACE_RENDER_EYES
        const auto& eye=candidate.identity.eye;
        matches=matches || (eye.model==reinterpret_cast<uintptr_t>(model) && eye.resource==resource && eye.context==context);
#endif
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
        const auto& accessory=candidate.identity.accessory;
        matches=matches || (accessory.model==reinterpret_cast<uintptr_t>(model) && accessory.resource==resource && accessory.context==context);
#endif
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
        const auto& beard=candidate.identity.beard;
        matches=matches||(beard.model==reinterpret_cast<uintptr_t>(model)&&beard.resource==resource&&beard.context==context);
#endif
        if(!matches) continue;
        if(lifecycle.CurrentGeneration(guard,candidate.owner.preview).ordinal==current.ordinal) {
            if(child) return nullptr; // Ambiguous child ownership cannot pick an arbitrary draft.
            child=&candidate;
        }
      }
      if(child) {
          selected=lifecycle.Select(guard,child->identity.model,child->identity.resource,child->resourceContext);
          if(selected && (selected.generation->ticket.ordinal!=child->owner.ordinal || selected.generation->payload!=child)) return nullptr;
      }
    }
#endif
    if(!selected) return nullptr;
    const auto& payload=*static_cast<const StandalonePayload*>(selected.generation->payload);
    auto* node=payload.selected;
    if(!node || !node->patch.enabled.load(std::memory_order_acquire)) return nullptr;
#ifdef CHR_FACE_RENDER_EYE_SUBMISSION
    if(eyeOwner){const auto& eye=payload.identity.eye;
        StampEyeOwner(*eyeOwner,{1,selected.generation->ticket.preview.slot,selected.generation->ticket.ordinal,0,
            eye.model,eye.resource,eye.context},reinterpret_cast<uintptr_t>(model),resource,context);}
#endif
    eligibleDraws.fetch_add(1); selectedValues[selected.generation->ticket.preview.slot].store(selected.scalar);
    selectionCounts[selected.generation->ticket.preview.slot].fetch_add(1); return &node->patch;
}
bool CurrentGeneralWork(const EditorLifecycle::Guard& guard,FaceWorkTicket work,GenerationTicket& owner) noexcept {
    if(work.slot>=EditorPreviewSlots || generalUpdatesInProgress[work.slot]) return false;
    owner=lifecycle.CurrentGeneration(guard,FindPreview(guard,editorPreviews[work.slot]));
    return owner && retainedGenerations[owner.ordinal-1].snapshotCurrent &&
        SameGeneralDraft(retainedGenerations[owner.ordinal-1].desired,work);
}
void GeneralWorkerFailure(GeneralFailureReason reason) noexcept {
    auto empty=GeneralFailureReason::None;
    generalFailureReason.compare_exchange_strong(empty,reason,std::memory_order_release);
    generalFailures.fetch_add(1); terminalDisabled.store(true,std::memory_order_release); StandaloneDisable();
}
// One bounded worker step. Caller schedules outside engine callbacks; no waits
// here. Context/packet allocation, evaluator and append all run without lifecycle
// guard. Only a permanent marker is ever stored in the queue under that guard.
bool RejectFullGeneralArena(FaceWorkTicket ticket,uint32_t bytes,const ArenaDiagnostics& arena) noexcept {
    const auto aligned=(uint64_t(arena.usedBytes)+15u)&~uint64_t(15);
    if(arena.state!=ArenaState::Ready || aligned+bytes<=arena.requestedBytes)return false;
    // A resource limit must not disable unrelated face/eye/pose/save work.
    generalFaceQueue.Reject(ticket);
    generalCapacityRejected.fetch_add(1,std::memory_order_relaxed);return true;
}
bool ProcessGeneralFaceWork() noexcept {
    if(!StandaloneActive() || !standalonePoolReady.load(std::memory_order_acquire) ||
        generalWorking.test_and_set(std::memory_order_acquire)) return false;
    struct Release { ~Release() { generalWorking.clear(std::memory_order_release); } } release;
    FaceWorkItem work{}; if(!generalFaceQueue.Acquire(work)) return false;
    Identity identity{}; GenerationTicket owner{}; bool current=false,settled=false,badCache=false;
    { EditorLifecycle::Guard guard(lifecycle); current=CurrentGeneralWork(guard,work.ticket,owner);
      if(current) {
          auto& payload=retainedGenerations[owner.ordinal-1]; identity=payload.identity;
          settled=GeneralNow()-payload.changedAt>=GeneralDraftSettleMs;
          if(settled) for(auto* node=payload.patches;node;node=node->next) {
              if(node->draft!=work.draft) continue;
              if(!ValidatePlan(node->patch)) { badCache=true; break; }
              if(generalFaceQueue.Publish(work.ticket,generalCompletionMarker)!=FacePublishResult::Accepted) {
                  generalFaceQueue.Abandon(work.ticket); generalStale.fetch_add(1); return true;
              }
              // Only owned immutable fields are accessed; no engine call.
              if(!Enable(node->patch)) { badCache=true; break; }
              payload.selected=node; lifecycle.SetInput(guard,owner,node->draft[0x30],true);
              generalReused.fetch_add(1); generalPublished.fetch_add(1); return true;
          }
      } }
    if(badCache) { GeneralWorkerFailure(GeneralFailureReason::HelperValidation); return true; }
    if(!current) { generalFaceQueue.Abandon(work.ticket); generalStale.fetch_add(1); return true; }
    if(!settled) { generalFaceQueue.Abandon(work.ticket); generalCoalesced.fetch_add(1); return true; }
    #ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
    const auto* faceRecord=FindFaceTemplate(FaceTemplateSelector(identity.appearanceSelector));
    const auto* bodyRecord=FindBodyShape(identity.bodyType,identity.bodySelector);
    if(!faceRecord || !bodyRecord) { GeneralWorkerFailure(GeneralFailureReason::CpuResult);return true; }
    const auto faceSelectedBytes=faceRecord->positionBytes;
    constexpr auto facePositionsOffset=FaceTemplatePacketV1::SelectedPositions;
    const auto facePacketBytes=facePositionsOffset+faceSelectedBytes;
    FaceEvaluationEligibility eligibility{work.ticket.owner,work.ticket.slot,bodyRecord->narrowName,faceRecord->narrowName,{}};
    eligibility.verifiedAppearanceVariants=true;
#else
    constexpr auto faceSelectedBytes=FacePacketV1::SelectedBytes;
    constexpr auto facePositionsOffset=FacePacketV1::SelectedPositions;
    constexpr auto facePacketBytes=FacePacketV1::Bytes;
    FaceEvaluationEligibility eligibility{work.ticket.owner,work.ticket.slot,"fc_m_0000","FG_A_0100",{}};
#endif
    memcpy(eligibility.resourceReference.data(),chr_face_source::kReferenceFaceBytes,FaceDraftBytes);
#ifdef CHR_FACE_RENDER_HAIR_STYLES
    eligibility.verifiedHairStyles=true;
#endif
#ifdef CHR_FACE_RENDER_STYLE_VARIANTS
    eligibility.verifiedStyleVariants=true;
#endif
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
    eligibility.verifiedCosmeticVariants=true;
#endif
    FaceCompletedWork output{}; FaceEvaluationStatus status;
#ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
    if(generalTemplateEvaluationTestHook) status=generalTemplateEvaluationTestHook(
        generalFaceTemplates[FaceTemplateIndex(faceRecord->selector)],work,eligibility,identity.bodyType,faceSelectedBytes,output);
    else
#endif
    status=EvaluateFaceTemplateWork(generalFaceTemplates[FaceTemplateIndex(faceRecord->selector)],work,eligibility,
        identity.bodyType,faceSelectedBytes,output);
#else
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
    if(generalEvaluationTestHook) status=generalEvaluationTestHook(generalCpuContext,work,eligibility,output);
    else
#endif
    status=EvaluateFaceWork(generalCpuContext,work,eligibility,output);
#endif
    generalEvaluations.fetch_add(1);
    if(status!=FaceEvaluationStatus::Success || !output.bytes || output.bytes->size()!=facePacketBytes ||
        !SameGeneralDraft(output.ticket,work.ticket) || output.ticket.attemptSerial!=work.ticket.attemptSerial) {
        GeneralWorkerFailure(GeneralFailureReason::CpuResult); return true;
    }
#ifdef CHR_FACE_RENDER_BROWS
    // Both resources use exactly this completed face's coefficients. One owned
    // append and one ticket publication admit only completed resource pairs.
    // Separate draw submissions are not a proven whole-frame publication fence.
    struct BundleScratch { std::array<float,130> coefficients{};std::array<uint8_t,GeneralBundleCapacity> bytes{}; };
    auto bundle=std::unique_ptr<BundleScratch>(new(std::nothrow) BundleScratch);
    if(!bundle) { GeneralWorkerFailure(GeneralFailureReason::BrowCpuResult);return true; }
    memcpy(bundle->coefficients.data(),output.bytes->data()+FacePacketV1::Coefficients,sizeof(bundle->coefficients));
    memcpy(bundle->bytes.data(),output.bytes->data()+facePositionsOffset,faceSelectedBytes);
#ifdef CHR_FACE_RENDER_STYLE_VARIANTS
    const auto* browRecord=FindStyle(3,identity.brow.selector);
    const auto* lashRecord=FindStyle(7,identity.lash.selector);
    if(!browRecord || !lashRecord) { GeneralWorkerFailure(GeneralFailureReason::BrowCpuResult);return true; }
    const uint32_t lashOffset=static_cast<uint32_t>(faceSelectedBytes)+browRecord->positionBytes;
    const uint32_t eyeOffset=lashOffset+lashRecord->positionBytes;
#ifdef CHR_FACE_RENDER_EYES
    const auto* eyeRecord=FindStyle(2,identity.eye.selector);
    if(!eyeRecord || eyeRecord->meshCount!=2) { GeneralWorkerFailure(GeneralFailureReason::EyeCpuResult);return true; }
    const uint32_t accessoryOffset=eyeOffset+eyeRecord->positionBytes;
    int eyeStatus;
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
    if(generalEyeEvaluationTestHook) eyeStatus=generalEyeEvaluationTestHook(StyleContext(2,identity.eye.selector),
        bundle->coefficients.data(),130,0,bundle->bytes.data()+eyeOffset,eyeRecord->positionBytes);
    else
#endif
    eyeStatus=ChrFaceGenStyleEvaluateV1(StyleContext(2,identity.eye.selector),bundle->coefficients.data(),130,0,
        bundle->bytes.data()+eyeOffset,eyeRecord->positionBytes);
    if(eyeStatus) { GeneralWorkerFailure(GeneralFailureReason::EyeCpuResult);return true; }
#else
    const uint32_t accessoryOffset=eyeOffset;
#endif
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
    const auto* accessoryRecord=FindStyle(5,identity.accessory.selector);
    if(!accessoryRecord || accessoryRecord->meshCount>1 || accessoryRecord->positionBytes>10784) {
        GeneralWorkerFailure(GeneralFailureReason::AccessoryCpuResult);return true;
    }
    uint32_t uploadCount=accessoryOffset+accessoryRecord->positionBytes;
    if(uploadCount>GeneralBundleCapacity) { GeneralWorkerFailure(GeneralFailureReason::AccessoryCpuResult);return true; }
    if(accessoryRecord->meshCount) {
        int accessoryStatus;
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
        if(generalAccessoryEvaluationTestHook) accessoryStatus=generalAccessoryEvaluationTestHook(
            StyleContext(5,identity.accessory.selector),bundle->coefficients.data(),130,0,
            bundle->bytes.data()+accessoryOffset,accessoryRecord->positionBytes);
        else
#endif
        accessoryStatus=ChrFaceGenStyleEvaluateV1(StyleContext(5,identity.accessory.selector),
            bundle->coefficients.data(),130,0,bundle->bytes.data()+accessoryOffset,accessoryRecord->positionBytes);
        if(accessoryStatus) { GeneralWorkerFailure(GeneralFailureReason::AccessoryCpuResult);return true; }
    }
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
    const uint32_t beardOffset=uploadCount;
    const auto* beardRecord=FindStyle(4,identity.beard.selector);
    if(!beardRecord||beardRecord->meshCount>4||beardRecord->positionBytes>101696||uploadCount+beardRecord->positionBytes>GeneralBundleCapacity){
        GeneralWorkerFailure(GeneralFailureReason::AccessoryCpuResult);return true;
    }
    uploadCount+=beardRecord->positionBytes;
    if(beardRecord->meshCount){
        int beardStatus;
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
        if(generalBeardEvaluationTestHook)beardStatus=generalBeardEvaluationTestHook(StyleContext(4,identity.beard.selector),
            bundle->coefficients.data(),130,0,bundle->bytes.data()+beardOffset,beardRecord->positionBytes);
        else
#endif
        beardStatus=ChrFaceGenStyleEvaluateV1(StyleContext(4,identity.beard.selector),bundle->coefficients.data(),130,0,
            bundle->bytes.data()+beardOffset,beardRecord->positionBytes);
        if(beardStatus){GeneralWorkerFailure(GeneralFailureReason::AccessoryCpuResult);return true;}
    }
#endif
#else
    const uint32_t uploadCount=accessoryOffset;
#endif
    for(const auto* record:{browRecord,lashRecord}) {
        if(!record->meshCount) continue;
        const auto offset=record->family==3?static_cast<uint32_t>(faceSelectedBytes):lashOffset;
        int styleStatus;
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
        auto hook=record->family==3?generalBrowEvaluationTestHook:generalLashEvaluationTestHook;
        if(hook) styleStatus=hook(StyleContext(record->family,record->selector),bundle->coefficients.data(),130,0,
            bundle->bytes.data()+offset,record->positionBytes);
        else
#endif
        styleStatus=ChrFaceGenStyleEvaluateV1(StyleContext(record->family,record->selector),bundle->coefficients.data(),130,0,
            bundle->bytes.data()+offset,record->positionBytes);
        if(styleStatus) { GeneralWorkerFailure(record->family==3?GeneralFailureReason::BrowCpuResult:GeneralFailureReason::LashCpuResult);return true; }
    }
#else
    int browStatus;
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
    if(generalBrowEvaluationTestHook) browStatus=generalBrowEvaluationTestHook(generalBrowContext,bundle->coefficients.data(),130,
        ChrFaceGenBrowTypeA,bundle->bytes.data()+faceSelectedBytes,ChrFaceGenBrowPositionBytesV1);
    else
#endif
    browStatus=ChrFaceGenBrowEvaluateV1(generalBrowContext,bundle->coefficients.data(),130,ChrFaceGenBrowTypeA,
        bundle->bytes.data()+faceSelectedBytes,ChrFaceGenBrowPositionBytesV1);
    if(browStatus) { GeneralWorkerFailure(GeneralFailureReason::BrowCpuResult);return true; }
#ifdef CHR_FACE_RENDER_LASHES
    int lashStatus;
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
    if(generalLashEvaluationTestHook) lashStatus=generalLashEvaluationTestHook(generalLashContext,bundle->coefficients.data(),130,
        ChrFaceGenLashTypeA,bundle->bytes.data()+GeneralLashOffset,ChrFaceGenLashPositionBytesV1);
    else
#endif
    lashStatus=ChrFaceGenLashEvaluateV1(generalLashContext,bundle->coefficients.data(),130,ChrFaceGenLashTypeA,
        bundle->bytes.data()+GeneralLashOffset,ChrFaceGenLashPositionBytesV1);
    if(lashStatus) { GeneralWorkerFailure(GeneralFailureReason::LashCpuResult);return true; }
#endif
    constexpr auto uploadCount=static_cast<uint32_t>(GeneralBundleBytes);
#endif
    const auto* uploadBytes=bundle->bytes.data();
#else
    const auto* uploadBytes=output.bytes->data()+facePositionsOffset;
    constexpr auto uploadCount=static_cast<uint32_t>(GeneralBundleBytes);
#endif
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
    if(generalAfterEvaluateTestHook) generalAfterEvaluateTestHook();
#endif
    { EditorLifecycle::Guard guard(lifecycle); current=CurrentGeneralWork(guard,work.ticket,owner); }
    if(!current) { generalFaceQueue.Abandon(work.ticket); generalStale.fetch_add(1); return true; }
    ArenaSlice slice{}; bool appended;
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
    if(generalAppendTestHook) appended=generalAppendTestHook(uploadBytes,uploadCount,slice);
    else
#endif
    appended=immutableGeometry.Upload(uploadBytes,uploadCount,slice,
        [](const void* bytes,uint32_t count,ArenaSlice& result){return mappedArena.append(bytes,count,result);});
    const auto capacity=GeneralArenaBytes();
    if(!appended && RejectFullGeneralArena(work.ticket,uploadCount,mappedArena.diagnostics()))return true;
    if(!appended || !slice.wrapper || slice.byteCount!=uploadCount || slice.byteOffset%16 ||
        uint64_t(slice.byteOffset)+slice.byteCount>capacity) {
        GeneralWorkerFailure(GeneralFailureReason::ArenaAppend); return true; }
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
    if(generalAfterAppendTestHook) generalAfterAppendTestHook();
#endif
    GeneralPatchNode* node=nullptr;
    { EditorLifecycle::Guard guard(lifecycle);
      current=CurrentGeneralWork(guard,work.ticket,owner);
      if(current && generalPatchUsed<GeneralPatchLimit) node=&generalPatchNodes[generalPatchUsed++]; }
    if(!current) { generalFaceQueue.Abandon(work.ticket); generalStale.fetch_add(1); return true; }
    if(!node) { GeneralWorkerFailure(GeneralFailureReason::HelperCapacity); return true; }
#ifndef CHR_FACE_RENDER_APPEARANCE_VARIANTS
    constexpr uint32_t offsets[]{0,9872,17648,23856};
#endif
    node->work=work.ticket; node->draft=work.draft; node->patch.bind=&BindingHook; node->patch.count=4;
    for(size_t i=0;i<4;++i) {
#ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
        const auto index=faceRecord->selectedMesh[i];const auto& mesh=identity.meshes[index];const auto& source=faceRecord->meshes[index];
        node->patch.bindings[i]=Binding{reinterpret_cast<void*>(mesh.mesh),reinterpret_cast<void*>(mesh.streams[0].record),
            source.offset[0],0,slice.wrapper,capacity,slice.byteOffset+faceRecord->targetOffsets[i],source.vertexCount};
#else
        const auto& mesh=identity.meshes[13+i]; const auto& source=SourceMeshes[13+i];
        node->patch.bindings[i]=Binding{reinterpret_cast<void*>(mesh.mesh),reinterpret_cast<void*>(mesh.streams[0].record),
            source.sourceByteOffset,0,slice.wrapper,capacity,slice.byteOffset+offsets[i],source.vertexCount};
#endif
    }
#ifdef CHR_FACE_RENDER_STYLE_VARIANTS
    for(const auto* record:{browRecord,lashRecord}) {
        const auto& child=record->family==3?identity.brow:identity.lash;
        const auto childOffset=record->family==3?static_cast<uint32_t>(faceSelectedBytes):lashOffset;
        for(size_t i=0;i<record->meshCount;++i) {
            const auto& mesh=child.meshes[i];const auto& spec=record->meshes[i];
            node->patch.bindings[node->patch.count++]=Binding{reinterpret_cast<void*>(mesh.mesh),reinterpret_cast<void*>(mesh.streams[0].record),
                spec.sourceOffset,0,slice.wrapper,capacity,slice.byteOffset+childOffset+spec.targetOffset,spec.vertexCount};
        }
    }
#ifdef CHR_FACE_RENDER_EYES
    for(size_t i=0;i<eyeRecord->meshCount;++i) {
        const auto& mesh=identity.eye.meshes[i];const auto& spec=eyeRecord->meshes[i];
        node->patch.bindings[node->patch.count++]=Binding{reinterpret_cast<void*>(mesh.mesh),reinterpret_cast<void*>(mesh.streams[0].record),
            spec.sourceOffset,0,slice.wrapper,capacity,slice.byteOffset+eyeOffset+spec.targetOffset,spec.vertexCount};
    }
#endif
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
    for(size_t i=0;i<accessoryRecord->meshCount;++i) {
        const auto& mesh=identity.accessory.meshes[i];const auto& spec=accessoryRecord->meshes[i];
        node->patch.bindings[node->patch.count++]=Binding{reinterpret_cast<void*>(mesh.mesh),reinterpret_cast<void*>(mesh.streams[0].record),
            spec.sourceOffset,0,slice.wrapper,capacity,slice.byteOffset+accessoryOffset+spec.targetOffset,spec.vertexCount};
    }
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
    for(size_t i=0;i<beardRecord->meshCount;++i){const auto& mesh=identity.beard.meshes[i];const auto& spec=beardRecord->meshes[i];
        if(node->patch.count==MaxMeshes){GeneralWorkerFailure(GeneralFailureReason::HelperValidation);return true;}
        node->patch.bindings[node->patch.count++]={reinterpret_cast<void*>(mesh.mesh),reinterpret_cast<void*>(mesh.streams[0].record),spec.sourceOffset,0,
            slice.wrapper,capacity,slice.byteOffset+beardOffset+spec.targetOffset,spec.vertexCount};
    }
#endif
#endif
#else
#ifdef CHR_FACE_RENDER_BROWS
    node->patch.count=6;
    for(size_t i=0;i<2;++i) {
        const auto& mesh=identity.brow.meshes[i];
        node->patch.bindings[4+i]=Binding{reinterpret_cast<void*>(mesh.mesh),reinterpret_cast<void*>(mesh.streams[0].record),
            BrowSourceOffsets[i],0,slice.wrapper,capacity,
            slice.byteOffset+static_cast<uint32_t>(faceSelectedBytes)+BrowTargetOffsets[i],BrowVertices[i]};
    }
#endif
#ifdef CHR_FACE_RENDER_LASHES
    node->patch.count=7;
    const auto& lashMesh=identity.lash.meshes[0];
    node->patch.bindings[6]=Binding{reinterpret_cast<void*>(lashMesh.mesh),reinterpret_cast<void*>(lashMesh.streams[0].record),
        LashSourceOffset,0,slice.wrapper,capacity,slice.byteOffset+static_cast<uint32_t>(GeneralLashOffset),LashVertices};
#endif
#endif
#ifdef CHR_FACE_RENDER_EYE_SUBMISSION
    node->eyeObservation={{1,owner.preview.slot,owner.ordinal,0,identity.eye.model,identity.eye.resource,identity.eye.context},
        {reinterpret_cast<void*>(identity.eye.meshes[0].mesh),reinterpret_cast<void*>(identity.eye.meshes[1].mesh)}};
    node->patch.observationData=&node->eyeObservation;node->patch.observe=ObserveEyeRaster;
#endif
    if(!Enable(node->patch)) { GeneralWorkerFailure(GeneralFailureReason::HelperValidation); return true; }
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
    if(generalBeforePublishTestHook) generalBeforePublishTestHook();
#endif
    { EditorLifecycle::Guard guard(lifecycle);
      if(!CurrentGeneralWork(guard,work.ticket,owner) ||
          generalFaceQueue.Publish(work.ticket,generalCompletionMarker)!=FacePublishResult::Accepted) {
          node->patch.enabled.store(false,std::memory_order_release); generalFaceQueue.Abandon(work.ticket);
          generalStale.fetch_add(1); return true;
      }
      auto& payload=retainedGenerations[owner.ordinal-1];
      node->next=payload.patches; payload.patches=node; payload.selected=node;
      lifecycle.SetInput(guard,owner,work.draft[0x30],true); generalPublished.fetch_add(1);
    }
    return true;
}
