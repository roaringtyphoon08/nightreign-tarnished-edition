// Original single-local-character bridge. Native reads/setters stay on the
// verified player update/editor callbacks. Worker owns all CPU work and I/O.
namespace wrld=chr::render::world;
namespace saveworld=chr::world;
#include "world_default_appearance.inl"
bool WorldFrozenInstaller(void*,bool(*)(void*) noexcept,uintptr_t,size_t) noexcept;
constexpr size_t WorldPatchLimit=512;
struct WorldPayload {
    Patch patch{PatchRetention::ProcessRetainedThumbnail};
    WorldSnapshot snapshot{};
    wrld::WorkTicket ticket{};
    saveworld::Owner owner{};
    uint64_t requestId{};
    std::atomic<bool> published{false};
    std::atomic<uint32_t> selections{0},binds{0},faceMask{0};
    std::atomic<uint32_t> attemptedRoles{0},selectedRoles{0};
    std::atomic<uint64_t> boundMask{0};
#ifdef CHR_FACE_RENDER_EYE_SUBMISSION
    EyeBindingMetadata eyeObservation{};
#endif
#ifdef CHR_FACE_RENDER_WORLD_EYE_TRANSFORM
    std::vector<float> eyeSource[2];
#endif
};
// All callbacks/workers terminate with this process. These allocations and
// immutable patches are deliberately retained, including after actor retirement.
wrld::Lifecycle* worldLifecycle=nullptr;
saveworld::SaveController* worldController=nullptr;
WorldPayload* worldPayloads=nullptr;
size_t worldUsed=0;
SRWLOCK worldLock=SRWLOCK_INIT;
struct WorldGuard {WorldGuard(){AcquireSRWLockExclusive(&worldLock);}~WorldGuard(){ReleaseSRWLockExclusive(&worldLock);}};
WorldSnapshot worldFresh{};
saveworld::Owner worldOwner{};
saveworld::AppearanceValue worldAppearance{};
wrld::OwnerTicket worldTicket{};
WorldPayload* worldSelected=nullptr;
bool worldHasSource=false,worldHasGeometry=false,worldEverGeometry=false,worldEditing=false,worldOpened=false;
uint64_t worldActorSerial=0,worldResourceSerial=0,worldEditorSerial=0;
saveworld::ApplyRequest worldApplying{};
bool worldHasApply=false;
uint64_t worldApplyStarted=0;
std::atomic<uint32_t> worldStateDirty{0},worldReadRefused{0},worldSnapshotRefused{0},worldApplyCount{0},worldAckCount{0},worldCpuFailed{0};
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
bool (*worldReadInputsTest)(void*,WorldOwner&) noexcept=nullptr;
bool (*worldReadAppearanceTest)(void*,WorldOwner&,saveworld::AppearanceValue&) noexcept=nullptr;
bool (*worldApplyAppearanceTest)(void*,uint32_t,const uint8_t*,const char16_t*,uint32_t) noexcept=nullptr;
bool (*worldAppendTest)(const void*,uint32_t,ArenaSlice&) noexcept=nullptr;
#endif

bool WorldSourceHeader(const WorldOwner& value) noexcept {
    // Ownership/storage admission does not require that a native starting FACE
    // already selects imported ER resources. The WORLD renderer independently
    // enforces its complete resource/stream/selector contract before any bind.
    constexpr uint8_t header[]{'F','A','C','E',4,0,0,0,32,1,0,0};
    return value.exactPlayerIns&&value.stable&&value.actor&&value.actor==value.localActor&&value.data&&value.data==value.currentData&&
        value.assembly&&value.equipment&&value.loader&&value.parentModel&&chr::world::hero::IsCustom(value.heroId,value.presetId)&&
        value.nativeGender<=1&&value.bodyType==(value.nativeGender?0u:1u)&&!memcmp(value.face.data(),header,sizeof(header));
}

bool ReadWorldInputs(void* expected,WorldOwner& output) noexcept {
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
    if(worldReadInputsTest)return worldReadInputsTest(expected,output);
#endif
    __try {
        WorldOwner value{};
        const auto manager=Read<uintptr_t>(base+0x3c0f0a8);
        value.localActor=manager?Read<uintptr_t>(manager,0x174e8):0;
        value.actor=reinterpret_cast<uintptr_t>(expected);
        if(!value.actor||value.actor!=value.localActor||Read<uintptr_t>(value.actor)!=base+0x2c307f8)return false;
        value.data=Read<uintptr_t>(value.actor,0x5a0);
        const auto source=Read<uintptr_t>(base+0x3c078d0);
        value.currentData=source?Read<uintptr_t>(source,8):0;
        if(!value.data||value.data!=value.currentData)return false;
        value.heroId=Read<uint8_t>(value.data,0xc7);value.presetId=Read<uint32_t>(value.data,0xe8);
        value.nativeGender=Read<uint8_t>(value.data,0xbe);
        if(!chr::world::hero::IsCustom(value.heroId,value.presetId)||value.nativeGender>1)return false;
        value.bodyType=value.nativeGender?0u:1u;
        value.assembly=Read<uintptr_t>(value.actor,0x680);value.equipment=Read<uintptr_t>(value.actor,0x670);
        value.loader=Read<uintptr_t>(value.actor,0x678);value.parentModel=Read<uintptr_t>(value.actor,0x58);
        memcpy(value.face.data(),reinterpret_cast<void*>(value.data+0x590),value.face.size());
        value.exactPlayerIns=value.stable=value.committedSource=true;
        if(!WorldSourceHeader(value)||!WorldOwnerLiveMatches(value))return false;
        if(Read<uintptr_t>(manager,0x174e8)!=value.actor||Read<uintptr_t>(source,8)!=value.data)return false;
        output=value;return true;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool ReadWorldAppearance(void* actor,WorldOwner& input,saveworld::AppearanceValue& output) noexcept {
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
    if(worldReadAppearanceTest)return worldReadAppearanceTest(actor,input,output);
#endif
    __try {
        WorldOwner before{},after{};saveworld::AppearanceValue value{};
        if(!ReadWorldInputs(actor,before))return false;
        // The native getter selects the owning UTF16 record. data+708 is a
        // pointer to its manager, not an inline name or a writable buffer.
        using NameGetter=const char16_t*(*)(void*);
        const auto name=reinterpret_cast<NameGetter>(base+0x20be00)(reinterpret_cast<void*>(before.data));
        if(!name)return false;
        while(value.nameUnits<16&&name[value.nameUnits]){value.name[value.nameUnits]=name[value.nameUnits];++value.nameUnits;}
        if(name[value.nameUnits])return false;
        value.face=before.face;value.bodyType=before.bodyType;
        if(!saveworld::Valid(value)||!ReadWorldInputs(actor,after)||before.data!=after.data||before.face!=after.face||before.bodyType!=after.bodyType)return false;
        input=after;output=value;return true;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool ApplyWorldAppearance(void* actor,const saveworld::AppearanceValue& value) noexcept {
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
    if(worldApplyAppearanceTest)return worldApplyAppearanceTest(actor,value.bodyType,value.face.data(),value.name.data(),value.nameUnits);
#endif
    return chr::world::native::ApplyAppearance(actor,value.bodyType,value.face.data(),value.name.data(),value.nameUnits);
}
#ifdef CHR_FACE_RENDER_WORLD_FACIAL_POSE
#include "world_facial_pose.inl"
#endif
bool WorldLegacyPartsAbsent(const WorldOwner& input) noexcept {
    __try {
        for(size_t i=0;i<4;++i){
            if(Read<int32_t>(input.equipment,0xdc+4*i)==6000000+static_cast<int32_t>(100*i))return false;
            const auto part=Read<uintptr_t>(input.assembly,0x38+8*i);
            const auto model=part?Read<uintptr_t>(part,0x10):0;
            if(model&&WorldResourceName(model,L"BD_M_9100"))return false;
        }
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
void WorldRetireLocked() noexcept {
    if(worldHasSource)worldController->RetireWorld(worldOwner.actor,worldOwner.actorGeneration);
    if(worldTicket)worldLifecycle->Retire(worldTicket);
    worldHasSource=worldHasGeometry=worldEverGeometry=worldHasApply=false;
    worldOwner={};worldTicket={};worldSelected=nullptr;
    worldStateDirty.store(1,std::memory_order_release);
}
void WorldRetire(void* actor) noexcept {
    if(!worldController)return;WorldGuard guard;
    if(worldHasSource&&worldOwner.actor==reinterpret_cast<uintptr_t>(actor))WorldRetireLocked();
}
saveworld::Owner WorldSourceOwner(const WorldOwner& input) noexcept {
    return {input.actor,worldActorSerial,input.data,input.currentData,worldResourceSerial,input.heroId,input.presetId,true};
}
uint32_t worldSlot=0;
bool worldSlotReady=false;
void WorldPresetTick(const WorldOwner&,const saveworld::AppearanceValue&) noexcept;
void WorldDefaultAppearanceTick(const WorldOwner& input,const saveworld::AppearanceValue& actual) noexcept {
    WorldGuard guard;
    // Wait for the native save identity's controller; never seed the shared
    // pre-load controller or an outgoing character during a save switch.
    if(!worldSlotReady||!worldSlot||chr::world::slot::Current()!=worldSlot||!worldHasSource||worldEditing||worldHasApply||
       input.actor!=worldOwner.actor||input.data!=worldOwner.worldData||!chr::world::hero::InHub())return;
    const auto status=worldController->GetStatus();
    if(status.phase!=saveworld::Phase::Idle||status.hasCommittedAppearance||status.failure!=saveworld::Failure::None||worldEditorSerial==UINT64_MAX)return;
    auto fallback=actual;fallback.face=WorldWarriorFace;fallback.bodyType=0;
    const auto epoch=++worldEditorSerial;
    if(!worldController->OpenEditor(epoch,worldOwner,actual))return;
    if(!worldController->CloseEditor(epoch,2,worldOwner,fallback)){worldController->Cancel(epoch);return;}
    worldStateDirty.store(1,std::memory_order_release);
}
void WorldBeforeUpdate(void* actor) noexcept {
    if(!StandaloneActive()||!worldController)return;
    {WorldGuard guard;if(worldEditing)return;}
    WorldOwner input{};saveworld::AppearanceValue actual{};
    if(!ReadWorldAppearance(actor,input,actual))return;
    WorldPresetTick(input,actual);
    WorldDefaultAppearanceTick(input,actual);
    saveworld::ApplyRequest request{};saveworld::Owner owner{};
    {
        WorldGuard guard;if(worldEditing||!worldHasSource||worldOwner.actor!=input.actor||worldOwner.worldData!=input.data)return;
        owner=worldOwner;
        if(worldHasApply){
            if(GetTickCount64()-worldApplyStarted>30000){worldController->FailApply(worldApplying.requestId);worldHasApply=false;worldStateDirty.store(1,std::memory_order_release);}
            return;
        }
        if(!worldController->TakeApply(owner,request))return;
        worldApplying=request;worldHasApply=true;worldApplyStarted=GetTickCount64();
        // A native Finish may already have copied this exact FACE. Still issue
        // a fresh WORLD job owned by this request; never relabel an old bind.
        if(worldTicket)worldLifecycle->Cancel(worldTicket);
        worldSelected=nullptr;
    }
    // No locks or filesystem work across native calls. The hook independently
    // revalidates local PlayerIns/current data before invoking these setters.
    if(!ApplyWorldAppearance(actor,request.appearance)) {
        WorldGuard guard;worldController->FailApply(request.requestId);worldHasApply=false;worldStateDirty.store(1,std::memory_order_release);return;
    }
    worldApplyCount.fetch_add(1,std::memory_order_relaxed);worldStateDirty.store(1,std::memory_order_release);
}
void WorldAfterUpdate(void* actor) noexcept {
    if(!StandaloneActive()||!worldController||!standalonePoolReady.load(std::memory_order_acquire))return;
    // Shared world data is the UI draft while editing. Resource/selector changes
    // there are not a world retirement or a newly committed appearance.
    {WorldGuard guard;if(worldEditing)return;}
    WorldOwner input{};saveworld::AppearanceValue actual{};
    if(!ReadWorldAppearance(actor,input,actual)){
        worldReadRefused.fetch_add(1,std::memory_order_relaxed);
        WorldGuard guard;if(worldHasSource&&worldOwner.actor==reinterpret_cast<uintptr_t>(actor))WorldRetireLocked();return;
    }
    WorldGuard guard;if(worldEditing)return;
    if(!worldHasSource||worldOwner.actor!=input.actor||worldOwner.worldData!=input.data){
        WorldRetireLocked();if(worldActorSerial==UINT64_MAX||worldResourceSerial==UINT64_MAX)return;
        ++worldActorSerial;++worldResourceSerial;worldHasSource=true;
    }
    worldAppearance=actual;worldOwner=WorldSourceOwner(input);
    worldController->ObserveWorld(worldOwner,actual);
    WorldSnapshot snapshot{};
    if(!WorldLegacyPartsAbsent(input)||!SnapshotWorld(input,snapshot)){worldHasGeometry=false;worldSnapshotRefused.fetch_add(1,std::memory_order_relaxed);return;}
    if(worldEverGeometry&&!wrld::SameOwner(worldFresh.lifecycle,snapshot.lifecycle)){
        if(worldResourceSerial==UINT64_MAX){WorldRetireLocked();return;}++worldResourceSerial;worldOwner=WorldSourceOwner(input);
        worldController->ObserveWorld(worldOwner,actual);
    }
    worldFresh=snapshot;worldHasGeometry=worldEverGeometry=true;
    if(!worldLifecycle->Observe(snapshot.lifecycle,worldTicket)){worldHasGeometry=false;return;}
    if(!worldHasApply||!saveworld::Equal(actual,worldApplying.appearance)||!worldSelected)return;
    const auto& p=*worldSelected;
    if(!p.published.load(std::memory_order_acquire)||p.requestId!=worldApplying.requestId||
       p.owner.actorGeneration!=worldOwner.actorGeneration||p.owner.resourceGeneration!=worldOwner.resourceGeneration||
       p.snapshot.owner.face!=actual.face||p.snapshot.owner.bodyType!=actual.bodyType||
       !wrld::SameTicket(p.ticket,worldLifecycle->Inspect().published)||!p.selections.load(std::memory_order_acquire)||!p.faceMask.load(std::memory_order_acquire))return;
    // Actual current world resource admission AND a returned native position
    // bind of this immutable payload are required, never CPU completion alone.
    saveworld::ApplyAck ack{worldApplying.requestId,worldApplying.editorEpoch,p.ticket.attemptSerial,worldOwner,actual,true,true,
                           p.requestId,p.owner.actorGeneration,p.owner.resourceGeneration};
    if(worldController->Acknowledge(ack)){worldHasApply=false;worldAckCount.fetch_add(1,std::memory_order_relaxed);worldStateDirty.store(1,std::memory_order_release);}
}
void WorldEditorOpen() noexcept {
    if(!StandaloneActive()||!worldController)return;
    WorldGuard guard;if(worldEditing)return;
    worldEditing=true;worldLifecycle->SetEditorActive(true);worldOpened=false;
    if(!worldHasSource||worldEditorSerial==UINT64_MAX)return;
    WorldOwner input{};saveworld::AppearanceValue actual{};
    if(!ReadWorldAppearance(reinterpret_cast<void*>(worldOwner.actor),input,actual))return;
    ++worldEditorSerial;worldOpened=worldController->OpenEditor(worldEditorSerial,worldOwner,actual);
    worldStateDirty.store(1,std::memory_order_release);
}
void WorldEditorClose(uint32_t result) noexcept {
    if(!worldController)return;WorldGuard guard;if(!worldEditing)return;
    if(worldOpened&&worldHasSource){
        WorldOwner input{};saveworld::AppearanceValue actual{};
        if(ReadWorldAppearance(reinterpret_cast<void*>(worldOwner.actor),input,actual))
            worldController->CloseEditor(worldEditorSerial,result,worldOwner,actual);
        else worldController->Cancel(worldEditorSerial);
    }
    worldEditing=worldOpened=false;worldHasGeometry=false;worldSelected=nullptr;
    worldLifecycle->SetEditorActive(false);worldStateDirty.store(1,std::memory_order_release);
}
void WorldBindingHook(void* cache,uint32_t slot,uint32_t count,void* const* buffers,const uint32_t* strides,const uint32_t* offsets) {
    originalBind(cache,slot,count,buffers,strides,offsets);
    if(count!=1||!buffers||!strides||!offsets||strides[0]!=12)return;
    WorldGuard guard;
    for(size_t n=0;n<worldUsed;++n){auto& p=worldPayloads[n];if(!p.published.load(std::memory_order_acquire))continue;
        for(size_t k=0;k<p.patch.count;++k){const auto& b=p.patch.bindings[k];
            if(buffers[0]==b.buffer&&offsets[0]==b.targetByteOffset){
                p.binds.fetch_add(1,std::memory_order_relaxed);if(k<4)p.faceMask.fetch_or(1u<<k,std::memory_order_release);
                const auto bit=uint64_t{1}<<k;
                if(!(p.boundMask.fetch_or(bit,std::memory_order_release)&bit))worldStateDirty.store(1,std::memory_order_release);
                return;
            }
        }
    }
}
Patch* WorldSelect(void* model,void* interfacePointer
#ifdef CHR_FACE_RENDER_EYE_SUBMISSION
    ,EyeSubmissionOwner* eyeOwner=nullptr
#endif
) noexcept {
    uintptr_t resource=0,context=0;if(!ReadIncomingResource(interfacePointer,resource,context))return nullptr;
    if(!StandaloneActive()||!worldController)return nullptr;
    WorldGuard guard;if(worldEditing||!worldHasSource||!worldHasGeometry||!worldSelected)return nullptr;
    auto& p=*worldSelected;
    const auto modelValue=reinterpret_cast<uintptr_t>(model);
    bool candidate=false;
    for(auto role:{wrld::Role::Face,wrld::Role::Brow,wrld::Role::Lash,wrld::Role::Eye,wrld::Role::Accessory
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
        ,wrld::Role::Beard
#endif
    }){
        const auto& binding=p.snapshot.lifecycle.bindings[static_cast<size_t>(role)];
        if(binding.model==modelValue){const auto bit=1u<<static_cast<unsigned>(role);
            if(!(p.attemptedRoles.fetch_or(bit,std::memory_order_release)&bit))worldStateDirty.store(1,std::memory_order_release);}
        candidate=candidate||(binding.model==modelValue&&binding.resource==resource&&binding.context==context);
    }
    if(!candidate)return nullptr;
    WorldOwner input{};WorldSnapshot fresh{};
    if(!ReadWorldInputs(reinterpret_cast<void*>(worldOwner.actor),input)||!SnapshotWorld(input,fresh))return nullptr;
    for(auto role:{wrld::Role::Face,wrld::Role::Brow,wrld::Role::Lash,wrld::Role::Eye,wrld::Role::Accessory
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
        ,wrld::Role::Beard
#endif
    }){
        if(worldLifecycle->Select(p.ticket,fresh.lifecycle,role,modelValue,resource,context)==&p){
#ifdef CHR_FACE_RENDER_EYE_SUBMISSION
            if(eyeOwner&&role==wrld::Role::Eye){const auto& eye=p.snapshot.lifecycle.bindings[static_cast<size_t>(role)];
                StampEyeOwner(*eyeOwner,{2,0,p.ticket.owner.epoch,p.ticket.owner.bindingSerial,eye.model,eye.resource,eye.context},
                    modelValue,resource,context);}
#endif
            const auto bit=1u<<static_cast<unsigned>(role);
            if(!(p.selectedRoles.fetch_or(bit,std::memory_order_release)&bit))worldStateDirty.store(1,std::memory_order_release);
            p.selections.fetch_add(1,std::memory_order_release);return &p.patch;
        }
    }
    return nullptr;
}
bool ProcessWorldWork() noexcept {
    if(!StandaloneActive()||!worldController||!GeneralArenaReady())return false;
    wrld::Work work{};WorldSnapshot snapshot{};saveworld::Owner owner{};uint64_t request=0;
    {WorldGuard guard;if(worldEditing||!worldHasGeometry||!worldLifecycle->Acquire(work))return false;
        snapshot=worldFresh;owner=worldOwner;request=worldHasApply?worldApplying.requestId:0;
        if(!wrld::SameOwner(work.snapshot,snapshot.lifecycle)||work.snapshot.face!=snapshot.owner.face){worldLifecycle->Abandon(work.ticket);return false;}
    }
    std::vector<uint8_t> bytes;
    if(!EvaluateWorldBundle(snapshot,work.ticket,bytes)){worldCpuFailed.fetch_add(1,std::memory_order_relaxed);worldLifecycle->Cancel(work.ticket.owner);return false;}
    // Only this worker appends; preview/thumbnail work runs on the same worker.
    ArenaSlice slice{};
    bool appended;
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
    if(worldAppendTest)appended=worldAppendTest(bytes.data(),static_cast<uint32_t>(bytes.size()),slice);
    else
#endif
    appended=mappedArena.append(bytes.data(),static_cast<uint32_t>(bytes.size()),slice);
    if(!appended){worldCpuFailed.fetch_add(1,std::memory_order_relaxed);worldLifecycle->Cancel(work.ticket.owner);return false;}
    WorldGuard guard;
    if(worldEditing||!worldHasGeometry||!wrld::SameTicket(worldTicket,work.ticket.owner))return false;
    if(worldUsed==WorldPatchLimit){worldLifecycle->Disable();worldStateDirty.store(1,std::memory_order_release);return false;}
    auto& p=worldPayloads[worldUsed++];p.snapshot=snapshot;p.ticket=work.ticket;p.owner=owner;p.requestId=request;
    if(!BuildWorldPatch(snapshot,slice,p.patch)){worldCpuFailed.fetch_add(1,std::memory_order_relaxed);worldLifecycle->Cancel(work.ticket.owner);return false;}
    p.patch.bind=&WorldBindingHook;
#ifdef CHR_FACE_RENDER_EYE_SUBMISSION
    const auto& eye=snapshot.geometry.eye;
    p.eyeObservation={{2,0,work.ticket.owner.epoch,work.ticket.owner.bindingSerial,eye.model,eye.resource,eye.context},
        {reinterpret_cast<void*>(eye.meshes[0].mesh),reinterpret_cast<void*>(eye.meshes[1].mesh)}};
    p.patch.observationData=&p.eyeObservation;p.patch.observe=ObserveEyeRaster;
#ifdef CHR_FACE_RENDER_WORLD_EYE_TRANSFORM
    // Copy the model-space eye positions into process memory: the mapped arena is write-combined and never read back.
    for(size_t m=0;m<2&&m<p.patch.count;++m){
        for(size_t i=0;i<p.patch.count;++i){const auto& bound=p.patch.bindings[i];
            if(bound.mesh!=reinterpret_cast<void*>(eye.meshes[m].mesh)||!bound.ringSlots)continue;
            const uint64_t offset=uint64_t(bound.targetByteOffset)-slice.byteOffset,bytesNeeded=uint64_t(bound.vertexCount)*12;
            if(offset+bytesNeeded>bytes.size())break;
            p.eyeSource[m].resize(bound.vertexCount*3);memcpy(p.eyeSource[m].data(),bytes.data()+offset,static_cast<size_t>(bytesNeeded));
            p.eyeObservation.source[m]=p.eyeSource[m].data();p.eyeObservation.sourceVertices[m]=bound.vertexCount;}}
    p.patch.prepare=PrepareWorldEye;
#endif
#endif
    if(!Enable(p.patch)||worldLifecycle->Publish(work.ticket,&p)!=wrld::PublishResult::Accepted)return false;
    p.published.store(true,std::memory_order_release);worldSelected=&p;worldStateDirty.store(1,std::memory_order_release);return true;
}
// Per-slot appearance (build 189): characters-slot-<id>.json beside the shared characters.json. The worker switches controllers when the
// game thread reports another slot, only while nothing is being edited or applied; the first slot ever seen inherits the shared file (the
// look everyone had so far), other slots start from the seed. Old stores/controllers stay allocated (pointers may still be in use).
std::atomic<uint32_t> worldSlotSwitches{0};
void WorldSlotStep() noexcept {
    const uint32_t slot=chr::world::slot::Current();
    if(!slot||slot==worldSlot||!worldController)return;
    auto idle=[]{
        if(worldEditing||worldHasApply)return false;
        const auto phase=worldController->GetStatus().phase;
        return phase==saveworld::Phase::Idle||phase==saveworld::Phase::RestoreQueued||phase==saveworld::Phase::Fault;
    };
    {WorldGuard guard;if(!idle())return;worldSlotReady=false;}
    try {
        const std::filesystem::path shared(chr::storage::Data().sidecar);
        wchar_t name[64];swprintf_s(name,L"characters-slot-%04x.json",slot);
        const auto own=shared.parent_path()/name,marker=shared.parent_path()/L"slot-migration.txt";
        if(!std::filesystem::exists(own)&&!std::filesystem::exists(marker)&&std::filesystem::exists(shared)){
            std::filesystem::copy_file(shared,own);
            FILE* note=nullptr;if(!_wfopen_s(&note,marker.c_str(),L"w")&&note){fprintf(note,"shared characters.json adopted by slot %04x\n",slot);fclose(note);}
        }
        auto* store=new chr::appearance::Store(own,chr_world_config::MakeCatalog(),{chr::storage::Data().save,chr::storage::Data().account,std::nullopt});
        auto* controller=new saveworld::SaveController(*store,chr_world_config::SeedCharacter);
        if(!controller->WorkerLoad()){char text[160];sprintf_s(text,"World slot %04x: appearance file refused; keeping the previous one",slot);Log(text);worldSlot=slot;return;}
        WorldGuard guard;
        if(!idle())return;
        WorldRetireLocked();
        worldController=controller;worldSlot=slot;worldSlotReady=true;worldSlotSwitches.fetch_add(1);
        worldStateDirty.store(1,std::memory_order_release);
        char text[200];sprintf_s(text,"World slot %04x: appearance file %ls",slot,name);Log(text);
    }catch(...){char text[120];sprintf_s(text,"World slot %04x: switch failed",slot);Log(text);worldSlot=slot;}
}
#include "world_presets.inl"
bool PrepareWorldController() noexcept {
    if(!chr::storage::Initialize()){Log("Player storage unavailable or ambiguous; select a valid account in the launcher");return false;}
    try {
        auto* store=new chr::appearance::Store(chr::storage::Data().sidecar,chr_world_config::MakeCatalog(),
                                             {chr::storage::Data().save,chr::storage::Data().account,std::nullopt});
        worldController=new saveworld::SaveController(*store,chr_world_config::SeedCharacter);
        worldLifecycle=new wrld::Lifecycle({512,4096,8192});
        worldPayloads=new WorldPayload[WorldPatchLimit];
        if(!worldController->WorkerLoad()){Log("World save load refused: preserve profile; check version, integrity and isolated save binding");return false;}
        worldStateDirty.store(1,std::memory_order_release);return true;
    }catch(...){Log("World appearance allocation/configuration failed");return false;}
}
// A restore/confirm is acknowledged only after the face geometry is actually drawn and bound. A head piece can hide the
// face entirely (invisibility flags), so hold the head slot empty while an appearance is being applied. Not while the editor is
// open: changing equipment then makes the engine reload the head part while the garb screen builds its preview (crash).
bool WorldArmorProvider(int32_t (&rows)[4]) noexcept {
    rows[0]=rows[1]=rows[2]=rows[3]=-1;
    // Timeline for crash analysis: every change of the suppress flag or of the chosen rows is logged with a tick count.
    static bool previousSuppressed=false;static int32_t previousRows[4]{-2,-2,-2,-2};
    const bool suppressed=chr::world::native::MenuArmorSuppressed();
    if(suppressed!=previousSuppressed){previousSuppressed=suppressed;char text[96];sprintf_s(text,"Armor timeline t=%llu suppress=%d editing=%d",static_cast<unsigned long long>(GetTickCount64()),suppressed?1:0,chr::world::native::EditorActive()?1:0);Log(text);}
    if(suppressed)return false;
    // Armor lives only in the save's own menu flags (build 188). The appearance sidecar's armor (from the build-073 tests, shared by every save)
    // is ignored: a save that never chose armor wears none. The provider also answers when every slot is empty, so "Remove all" and "None"
    // take effect: since build 170 the runtime writes the chosen rows into the game's master equipment copy too, so falling back to the
    // game's own values ("no provider answer") kept the last pieces on.
    const bool menu=chr::world::native::MenuArmor(rows);
    if(std::memcmp(previousRows,rows,sizeof rows)){std::memcpy(previousRows,rows,sizeof rows);char text[160];sprintf_s(text,"Armor timeline t=%llu rows=%d,%d,%d,%d",static_cast<unsigned long long>(GetTickCount64()),rows[0],rows[1],rows[2],rows[3]);Log(text);}
    if(!menu||!worldController)return false;
    switch(worldController->GetStatus().phase){
    case saveworld::Phase::FinishQueued:case saveworld::Phase::Preparing:
    case saveworld::Phase::AwaitingApply:case saveworld::Phase::ApplyAccepted:case saveworld::Phase::RestoreQueued:
    case saveworld::Phase::CancelQueued:rows[0]=-1;break;
    default:break;}
    return true;
}
bool InstallWorldHooks() noexcept {
    chr::world::native::SetArmorProvider(WorldArmorProvider);
    const bool result=chr::world::native::Install(base,{WorldBeforeUpdate,WorldAfterUpdate,WorldEditorOpen,WorldEditorClose,WorldRetire
#ifdef CHR_FACE_RENDER_WORLD_FACIAL_POSE
        ,WorldFacialGet
#endif
    },WorldFrozenInstaller);
    if(!result){char text[96];sprintf_s(text,"World hook startup refused: stage=%u",chr::world::native::ReadStatus().refusal);Log(text);}
    return result;
}
void FlushWorldState() noexcept {
    static saveworld::Status previous{};
    const auto status=worldController->GetStatus();
    if(!worldStateDirty.exchange(0,std::memory_order_acq_rel)&&status.phase==previous.phase&&status.failure==previous.failure&&status.revision==previous.revision)return;
    previous=status;char text[1024];size_t used;saveworld::Owner owner;uint32_t mask=0,binds=0,selections=0,attempted=0,selected=0;
    uint64_t bound=0,eyeExpected=0;uint32_t eyeObserved=0;bool editing,geometry;
    {WorldGuard guard;used=worldUsed;owner=worldOwner;editing=worldEditing;geometry=worldHasGeometry;
        if(worldSelected){auto& p=*worldSelected;mask=p.faceMask.load();binds=p.binds.load();selections=p.selections.load();
            attempted=p.attemptedRoles.load();selected=p.selectedRoles.load();bound=p.boundMask.load();
            const auto firstEye=4+p.snapshot.geometry.brow.meshCount+p.snapshot.geometry.lash.meshCount;
            for(uint32_t i=0;i<p.snapshot.geometry.eye.meshCount&&firstEye+i<MaxMeshes;++i){const auto bit=uint64_t{1}<<(firstEye+i);
                eyeExpected|=bit;if(bound&bit)++eyeObserved;}
        }}
    sprintf_s(text,"WorldAppearance phase=%u failure=%u revision=%lld committed=%u actor=0x%llx actorGeneration=%llu resourceGeneration=%llu request=%llu editor=%u geometry=%u helpers=%llu selections=%u faceMask=%u binds=%u sourceRefused=%u snapshotRefused=%u cpuFailed=%u apply=%u ack=%u attemptedRoles=0x%x selectedRoles=0x%x bindingMask=0x%llx eyeExpected=0x%llx eyeMeshesBound=%u",
        unsigned(status.phase),unsigned(status.failure),static_cast<long long>(status.revision),unsigned(status.hasCommittedAppearance),
        static_cast<unsigned long long>(owner.actor),static_cast<unsigned long long>(owner.actorGeneration),static_cast<unsigned long long>(owner.resourceGeneration),
        static_cast<unsigned long long>(status.requestId),unsigned(editing),unsigned(geometry),static_cast<unsigned long long>(used),selections,mask,binds,
        worldReadRefused.load(),worldSnapshotRefused.load(),worldCpuFailed.load(),worldApplyCount.load(),worldAckCount.load(),attempted,selected,
        static_cast<unsigned long long>(bound),static_cast<unsigned long long>(eyeExpected),eyeObserved);
    Log(text);
    const auto hooks=chr::world::native::ReadStatus();
    sprintf_s(text,"WorldNative installed=%u refusal=%u editors=%u armorSlotsCleared=%u updates=%llu applications=%llu",
        hooks.installed,hooks.refusal,hooks.editors,hooks.legacySlotsCleared,static_cast<unsigned long long>(hooks.updates),static_cast<unsigned long long>(hooks.applications));
    Log(text);
#ifdef CHR_WORLD_HERO_STATS
    {char statsText[320];chr::world::stats::Describe(statsText,sizeof statsText);Log(statsText);}
#endif
    {char heroText[200];chr::world::native::DescribeEngineHero(heroText,sizeof heroText);Log(heroText);}
    {char slotText[200];chr::world::native::DescribeArmorSlots(slotText,sizeof slotText);Log(slotText);}
#ifdef CHR_WORLD_STARTER_WEAPONS
    {char starterText[480];chr::world::starter::Describe(starterText,sizeof starterText);Log(starterText);char mapText[300];chr::world::starter::DescribeMap(mapText,sizeof mapText);Log(mapText);char relicText[400];chr::world::starter::DescribeRelics(relicText,sizeof relicText);Log(relicText);}
#endif
#ifdef CHR_FACE_RENDER_WORLD_FACIAL_POSE
    sprintf_s(text,"WorldFacialPose corrected=%llu refused=%llu scope=parent-getter-C85-stack-output",
        static_cast<unsigned long long>(worldFacialCorrected.load()),static_cast<unsigned long long>(worldFacialRefused.load()));Log(text);
#endif
}
