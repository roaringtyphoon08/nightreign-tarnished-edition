// Original scoped thumbnail adapter. Main four-owner lifecycle/work slots are
// unchanged. All candidate GPU helpers/slices are retained through process exit.
using ThumbnailInitPlayFn=void(*)(void*,void*);
using ThumbnailGridDestroyFn=void*(*)(void*,unsigned);
ThumbnailInitPlayFn originalThumbnailInitPlay=nullptr;
ThumbnailGridDestroyFn originalThumbnailGridDestroy=nullptr;
namespace thumb=chr::render::thumbnail;
constexpr size_t ThumbnailBatchLimit=16;
constexpr uint32_t ThumbnailGateLimit=300; // Callback-work bound, not wall-clock duration.
struct ThumbnailPayload {
    Identity identity{};FaceDraft draft{};thumb::Ticket ticket{};uintptr_t context=0;
    Patch patch{PatchRetention::ProcessRetainedThumbnail};
    std::atomic<uint32_t> admitted{0},cpuReady{0},gateForward{0},selected{0},positionBinds{0};
#ifdef CHR_FACE_RENDER_THUMBNAIL_PROOF
    thumb::CpuProofV1 proof{};uintptr_t sliceWrapper=0;uint32_t sliceOffset=0,sliceBytes=0;
    std::atomic<uint32_t> faceBinds[4]{};
#endif
#ifdef CHR_FACE_RENDER_THUMBNAIL_MARKER
    bool markerApplied=false;
#endif
};
struct ThumbnailRetainedBatch {uint64_t epoch=0;ThumbnailPayload payloads[15];};
ThumbnailRetainedBatch thumbnailRetained[ThumbnailBatchLimit];
thumb::Batch thumbnailBatch{{ThumbnailBatchLimit,ThumbnailBatchLimit*15}};
SRWLOCK thumbnailLock=SRWLOCK_INIT;
struct ThumbnailGuard {ThumbnailGuard(){AcquireSRWLockExclusive(&thumbnailLock);}~ThumbnailGuard(){ReleaseSRWLockExclusive(&thumbnailLock);}};
enum class ThumbnailPhase {Empty,Collecting,Active,Failed,Closing};
ThumbnailPhase thumbnailPhase=ThumbnailPhase::Empty;
uintptr_t thumbnailOwners[15]{};
Identity thumbnailCollected[15]{};FaceDraft thumbnailDrafts[15]{};bool thumbnailValid[15]{};
uintptr_t thumbnailContexts[15]{};
uint32_t thumbnailGateCalls[15]{};
size_t thumbnailUsed=0;ThumbnailRetainedBatch* thumbnailCurrent=nullptr;
uint64_t thumbnailEditorEpoch=0;
uint64_t thumbnailClosingSerial=0;uint32_t thumbnailClosingDepth=0;
std::atomic<uint32_t> thumbnailRefusals{0},thumbnailAdmissions{0},thumbnailReadyBatches{0};
std::atomic<uint32_t> thumbnailStatsDirty{0};
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
void (*thumbnailAfterEvaluateTestHook)()=nullptr;
void (*thumbnailAfterAppendTestHook)()=nullptr;
void (*thumbnailBeforePublishTestHook)()=nullptr;
#endif

uint64_t ThumbnailEditorAuthority() noexcept {
    EditorLifecycle::Guard guard(lifecycle);
    return editorEpoch && lifecycle.CurrentEditor(guard,editorEpoch.editor).epoch==editorEpoch.epoch ? editorEpoch.epoch : 0;
}

bool ThumbnailTypedOwners(uintptr_t (&owners)[15]) noexcept {
    __try {
        memcpy(owners,reinterpret_cast<void*>(base+0x3c160a0),sizeof(owners));
        for(size_t i=0;i<15;i++){
            if(!owners[i]||Read<uintptr_t>(owners[i])!=base+0x2c97ee0||Read<uint32_t>(owners[i],0xaa0)!=i)return false;
            for(size_t j=0;j<i;j++)if(owners[i]==owners[j])return false;
        }
        return !memcmp(owners,reinterpret_cast<void*>(base+0x3c160a0),sizeof(owners));
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool ThumbnailScopedActor(void* pointer,uint32_t& index,bool& cancel) noexcept {
    __try {
        const auto actor=reinterpret_cast<uintptr_t>(pointer);
        if(!actor||Read<uintptr_t>(actor)!=base+0x2c97ee0)return false;
        index=Read<uint32_t>(actor,0xaa0);if(index>=15||Read<uintptr_t>(base+0x3c160a0+index*8)!=actor)return false;
        cancel=Read<uint8_t>(actor,0x832)!=0;return true;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool SnapshotThumbnailWhole(uintptr_t actor,Identity& out,FaceDraft& draft,uintptr_t& resourceContext,bool admission=true) noexcept {
    __try {
        Identity value{},again{};
        const auto state=Read<uint32_t>(actor,0x40),next=Read<uint32_t>(actor,0x44);
        if((admission?(state!=5||next!=5):((state!=5&&state!=6)||next!=state))||Read<uint32_t>(actor,0xa9c)||Read<uint8_t>(actor,0x832)||
            !SnapshotDomain(reinterpret_cast<void*>(actor),0,PreviewDomain::Thumbnail,value))return false;
        if(!SnapshotStyle(value,3,value.brow)||!SnapshotStyle(value,7,value.lash)||!SnapshotStyle(value,2,value.eye)||
            !SnapshotHair(value,value.hair)||!SnapshotCosmetics(value))return false;
        FaceDraft current{},descriptor{},pending{},currentAgain{},descriptorAgain{};
        CopyControlBytes(current.data(),actor+0x258);CopyControlBytes(descriptor.data(),actor+0x870);CopyControlBytes(pending.data(),actor+0x708);
        CopyControlBytes(currentAgain.data(),actor+0x258);CopyControlBytes(descriptorAgain.data(),actor+0x870);
        if(current!=descriptor||current!=pending||current!=currentAgain||current!=descriptorAgain||
            !CompatibleGeneralFaceDraft(current.data(),chr_face_source::kReferenceFaceBytes,true,true,true,true))return false;
        if(!SnapshotDomain(reinterpret_cast<void*>(actor),0,PreviewDomain::Thumbnail,again)||
            !SnapshotStyle(again,3,again.brow)||!SnapshotStyle(again,7,again.lash)||!SnapshotStyle(again,2,again.eye)||
            !SnapshotHair(again,again.hair)||!SnapshotCosmetics(again)||!Equal(value,again))return false;
        resourceContext=Read<uintptr_t>(value.model,0x78);
        if(resourceContext!=Read<uintptr_t>(again.model,0x78))return false;
        if(Read<uint32_t>(actor,0x40)!=state||Read<uint32_t>(actor,0x44)!=next||Read<uint32_t>(actor,0xa9c)||Read<uint8_t>(actor,0x832))return false;
        FaceDraft pendingAgain{};CopyControlBytes(pendingAgain.data(),actor+0x708);if(pendingAgain!=pending)return false;
        out=value;draft=current;return true;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool ThumbnailStillMatches(const ThumbnailPayload& payload,bool admission) noexcept {
    Identity identity{};FaceDraft draft{};uintptr_t context=0;
    return SnapshotThumbnailWhole(payload.identity.avatar,identity,draft,context,admission)&&
        Equal(identity,payload.identity)&&draft==payload.draft&&context==payload.context;
}
void ThumbnailCloseLocked(bool failed) noexcept {
    thumbnailBatch.Close();thumbnailCurrent=nullptr;
    // Never disable process-retained helpers: a deferred native descriptor may
    // have borrowed one already. Only future lookup/admission is removed.
    thumbnailPhase=thumbnailClosingDepth?ThumbnailPhase::Closing:failed?ThumbnailPhase::Failed:ThumbnailPhase::Empty;
    if(failed)thumbnailRefusals.fetch_add(1,std::memory_order_relaxed);
    thumbnailStatsDirty.store(1,std::memory_order_release);
}
void ThumbnailRetire(void* actor) noexcept {
    ThumbnailGuard guard;
    thumb::Ticket ticket{};
    if(thumbnailBatch.FindOwner(reinterpret_cast<uintptr_t>(actor),ticket)){
        thumbnailBatch.RetireOwner(reinterpret_cast<uintptr_t>(actor),ticket);
        thumbnailStatsDirty.store(1,std::memory_order_release);
        if(thumbnailBatch.Closed()){thumbnailCurrent=nullptr;thumbnailPhase=ThumbnailPhase::Failed;}
    }else if(thumbnailPhase==ThumbnailPhase::Collecting){
        for(auto owner:thumbnailOwners)if(owner==reinterpret_cast<uintptr_t>(actor)){ThumbnailCloseLocked(true);break;}
    }
}
bool ThumbnailBeginLocked() noexcept {
    if(thumbnailUsed==ThumbnailBatchLimit)return false;
    std::array<thumb::OwnerDraft,15> owners{};
    for(size_t i=0;i<15;i++){
        if(!thumbnailValid[i])return false;
        const auto& identity=thumbnailCollected[i];
        Identity current{};FaceDraft draft{};uintptr_t context=0;
        if(!SnapshotThumbnailWhole(identity.avatar,current,draft,context)||!Equal(current,identity)||
            draft!=thumbnailDrafts[i]||context!=thumbnailContexts[i])return false;
        owners[i]={identity.avatar,identity.model,identity.resource,thumbnailContexts[i],thumbnailDrafts[i],identity.bodyType,identity.appearanceSelector};
        for(size_t j=0;j<i;j++)if(identity.assembly==thumbnailCollected[j].assembly||identity.part==thumbnailCollected[j].part)return false;
    }
    uint64_t epoch=0;if(!thumbnailBatch.Begin(owners,epoch))return false;
    auto& retained=thumbnailRetained[thumbnailUsed++];retained.epoch=epoch;
    for(size_t i=0;i<15;i++){
        auto& p=retained.payloads[i];p.identity=thumbnailCollected[i];p.draft=thumbnailDrafts[i];
        p.context=thumbnailContexts[i];
        if(!thumbnailBatch.FindOwner(p.identity.avatar,p.ticket))return false;
        p.admitted.store(1,std::memory_order_release);
    }
    thumbnailCurrent=&retained;thumbnailPhase=ThumbnailPhase::Active;
    thumbnailAdmissions.fetch_add(15,std::memory_order_relaxed);thumbnailStatsDirty.store(1,std::memory_order_release);return true;
}
void ThumbnailInitPlay(void* actor,void* context) {
    bool closing=false;{ThumbnailGuard guard;closing=thumbnailClosingDepth!=0;}
    if(closing){originalThumbnailInitPlay(actor,context);return;}
    uint32_t index=0;bool cancel=false;
    if(!StandaloneActive()||!standalonePoolReady.load(std::memory_order_acquire)||!ThumbnailScopedActor(actor,index,cancel)){
        originalThumbnailInitPlay(actor,context);return;
    }
    // Cancellation has precedence over CPU preparation and always reaches the
    // native state machine immediately, outside every mod lock.
    if(cancel){{ThumbnailGuard guard;ThumbnailCloseLocked(true);}originalThumbnailInitPlay(actor,context);return;}
    const auto authority=ThumbnailEditorAuthority();
    if(!authority){{ThumbnailGuard guard;ThumbnailCloseLocked(true);}originalThumbnailInitPlay(actor,context);return;}
    bool hold=false;
    {ThumbnailGuard guard;
      if(!thumbnailClosingDepth){
        uintptr_t current[15]{};
        if(!ThumbnailTypedOwners(current)){ThumbnailCloseLocked(true);}
        else {
            if(thumbnailPhase==ThumbnailPhase::Empty){
                memcpy(thumbnailOwners,current,sizeof(current));memset(thumbnailValid,0,sizeof(thumbnailValid));
                thumbnailEditorEpoch=authority;
                memset(thumbnailGateCalls,0,sizeof(thumbnailGateCalls));thumbnailPhase=ThumbnailPhase::Collecting;
            }
            // A new grid normally reaches the exact native destructor first.
            // Unexpected table replacement is refusal, never guessed rearming.
            if(authority!=thumbnailEditorEpoch||memcmp(current,thumbnailOwners,sizeof(current)))ThumbnailCloseLocked(true);
            else if(thumbnailPhase==ThumbnailPhase::Collecting){
                if(!thumbnailValid[index])thumbnailValid[index]=SnapshotThumbnailWhole(reinterpret_cast<uintptr_t>(actor),thumbnailCollected[index],thumbnailDrafts[index],thumbnailContexts[index]);
                bool all=true;for(bool value:thumbnailValid)all=all&&value;
                if(all&&!ThumbnailBeginLocked())ThumbnailCloseLocked(true);
                hold=thumbnailPhase==ThumbnailPhase::Collecting||thumbnailPhase==ThumbnailPhase::Active;
            }
            else if(thumbnailPhase==ThumbnailPhase::Active){
                if(!thumbnailCurrent||!ThumbnailStillMatches(thumbnailCurrent->payloads[index],true))ThumbnailCloseLocked(true);
                else hold=!thumbnailBatch.AllReady();
            }
            if(hold && ++thumbnailGateCalls[index]>=ThumbnailGateLimit){ThumbnailCloseLocked(true);hold=false;}
            if(!hold&&thumbnailCurrent){
                thumb::Ticket ticket{};
                if(thumbnailBatch.FindOwner(reinterpret_cast<uintptr_t>(actor),ticket)){
                    auto& count=thumbnailCurrent->payloads[index].gateForward;
                    if(count.fetch_add(1,std::memory_order_relaxed)==0)thumbnailStatsDirty.store(1,std::memory_order_release);
                }
            }
        }
      }
    }
    if(!hold)originalThumbnailInitPlay(actor,context); // No blocked CPU/native call while locked.
}
void* ThumbnailGridDestroy(void* grid,unsigned flags) {
    uint64_t closingSerial=0;
    {ThumbnailGuard guard;
        ++thumbnailClosingDepth;closingSerial=++thumbnailClosingSerial;
        ThumbnailCloseLocked(false);memset(thumbnailOwners,0,sizeof(thumbnailOwners));thumbnailEditorEpoch=0;
    }
    // No lock or engine pointer read crosses this native destructor. A gate
    // invoked during teardown is pass-through and cannot collect freed actors.
    void* result=originalThumbnailGridDestroy(grid,flags);
    {ThumbnailGuard guard;
        --thumbnailClosingDepth;
        if(!thumbnailClosingDepth)thumbnailPhase=closingSerial==thumbnailClosingSerial?ThumbnailPhase::Empty:ThumbnailPhase::Failed;
    }
    return result; // Preserve flags and native scalar-deleting return value.
}

void ThumbnailBindingHook(void* cache,uint32_t slot,uint32_t count,void* const* buffers,const uint32_t* strides,const uint32_t* offsets) {
    originalBind(cache,slot,count,buffers,strides,offsets);
    // All comparisons use retained mod metadata; no deferred engine pointer read.
    if(!count||!buffers||!strides||!offsets)return;
    ThumbnailGuard guard;
    for(size_t b=0;b<thumbnailUsed;b++)for(auto& p:thumbnailRetained[b].payloads){
      if(!p.cpuReady.load(std::memory_order_acquire))continue; // Patch metadata becomes immutable at publication.
      for(size_t k=0;k<p.patch.count;k++){
        const auto& binding=p.patch.bindings[k];
        if(buffers[0]==binding.buffer&&strides[0]==12&&offsets[0]==binding.targetByteOffset){
#ifdef CHR_FACE_RENDER_THUMBNAIL_PROOF
            if(k<4&&p.faceBinds[k].fetch_add(1,std::memory_order_relaxed)==0)thumbnailStatsDirty.store(1,std::memory_order_release);
#endif
            if(p.positionBinds.fetch_add(1,std::memory_order_relaxed)==0)thumbnailStatsDirty.store(1,std::memory_order_release);return;
        }
      }
    }
}
Patch* ThumbnailSelect(void* model,void* interfacePointer) noexcept {
    uintptr_t resource=0,context=0;if(!ReadIncomingResource(interfacePointer,resource,context))return nullptr;
    if(!StandaloneActive())return nullptr;const auto authority=ThumbnailEditorAuthority();
    ThumbnailGuard guard;if(!authority||authority!=thumbnailEditorEpoch||!thumbnailCurrent||!thumbnailBatch.AllReady())return nullptr;
    ThumbnailPayload* match=nullptr;
    for(auto& p:thumbnailCurrent->payloads){
        bool found=p.identity.model==reinterpret_cast<uintptr_t>(model)&&p.identity.resource==resource&&p.context==context;
        for(const auto* child:{&p.identity.brow,&p.identity.lash,&p.identity.eye,&p.identity.accessory
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
            ,&p.identity.beard
#endif
        })
            found=found||(child->model==reinterpret_cast<uintptr_t>(model)&&child->resource==resource&&child->context==context);
        if(!found)continue;
        const auto selected=thumbnailBatch.Select(p.ticket,p.identity.model,p.identity.resource,p.context);
        if(selected!=&p)return nullptr;if(match)return nullptr;
        if(!p.cpuReady.load(std::memory_order_acquire)||!ThumbnailStillMatches(p,false))return nullptr;
        match=&p;
    }
    if(!match)return nullptr;if(match->selected.fetch_add(1,std::memory_order_relaxed)==0)thumbnailStatsDirty.store(1,std::memory_order_release);return &match->patch;
}
#ifdef CHR_FACE_RENDER_THUMBNAIL_PROOF
void LogThumbnailCpuProof(thumb::Ticket ticket,const Identity& identity,const thumb::CpuProofV1& proof,const ArenaSlice& slice
#ifdef CHR_FACE_RENDER_THUMBNAIL_MARKER
    ,bool markerApplied
#endif
    ) noexcept {
    // Worker only. Numeric engine identities are copied metadata, not reads.
    char draft[65]{},coefficients[65]{},face[65]{},bundle[65]{};
    thumb::ProofHex(proof.draft,draft);thumb::ProofHex(proof.coefficients,coefficients);
    thumb::ProofHex(proof.facePositions,face);thumb::ProofHex(proof.bundle,bundle);
    char text[1024]{};
    sprintf_s(text,"ThumbnailCpuProof schema=1 epoch=%llu index=%u bindingSerial=%llu available=%u body=%u selector=%u faceBytes=%u bundleBytes=%u draftSHA256=%s coefficientsSHA256=%s facePositionsSHA256=%s bundleSHA256=%s sliceWrapper=0x%llx sliceOffset=%u sliceBytes=%u; owned CPU bytes before append, no WC readback or GPU completion claim",
        static_cast<unsigned long long>(ticket.epoch),ticket.index,static_cast<unsigned long long>(ticket.bindingSerial),unsigned(proof.available),identity.bodyType,identity.appearanceSelector,
        proof.faceBytes,proof.bundleBytes,draft,coefficients,face,bundle,static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(slice.wrapper)),slice.byteOffset,slice.byteCount);
    Log(text);
#ifdef CHR_FACE_RENDER_THUMBNAIL_MARKER
    sprintf_s(text,"ThumbnailMarkerProof epoch=%llu index=%u markerEnabled=1 markerIndex=0 markerEligible=%u markerApplied=%u deltaModelX=%.9g; TypeA selector0 only, nine face/brow/lash/eye XYZ spans, owned CPU bytes before hashing; no hair/body/accessory/draft/native writes",
        static_cast<unsigned long long>(ticket.epoch),ticket.index,unsigned(thumb::MarkerScopeV1(ticket.index,identity.bodyType,identity.appearanceSelector)),unsigned(markerApplied),double(thumb::MarkerDeltaX));
    Log(text);
#endif
}
#endif

bool ProcessThumbnailWork() noexcept {
    thumb::Work work{};if(!StandaloneActive()||!GeneralArenaReady()||!thumbnailBatch.Acquire(work))return false;
    ThumbnailPayload* payload=nullptr;Identity identity{};
    {ThumbnailGuard guard;
        if(!thumbnailCurrent||thumbnailCurrent->epoch!=work.ticket.epoch)return true;
        payload=&thumbnailCurrent->payloads[work.ticket.index];identity=payload->identity;
    }
    std::vector<uint8_t> bytes;
#ifdef CHR_FACE_RENDER_THUMBNAIL_PROOF
    thumb::CpuProofV1 proof{};
#endif
#ifdef CHR_FACE_RENDER_THUMBNAIL_MARKER
    bool markerApplied=false;
#endif
    if(!EvaluateThumbnailBundle(identity,work.owner.draft,work.ticket,bytes
#ifdef CHR_FACE_RENDER_THUMBNAIL_PROOF
        ,&proof
#endif
#ifdef CHR_FACE_RENDER_THUMBNAIL_MARKER
        ,&markerApplied
#endif
        )){
        ThumbnailGuard guard;if(thumbnailBatch.Cancel(work.ticket))ThumbnailCloseLocked(true);return true;
    }
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
    if(thumbnailAfterEvaluateTestHook)thumbnailAfterEvaluateTestHook();
#endif
    {ThumbnailGuard guard;
        if(!thumbnailCurrent||thumbnailCurrent->epoch!=work.ticket.epoch||thumbnailBatch.Closed())return true;
    }
    ArenaSlice slice{};bool appended;
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
    if(generalAppendTestHook)appended=generalAppendTestHook(bytes.data(),static_cast<uint32_t>(bytes.size()),slice);
    else
#endif
    appended=immutableGeometry.Upload(bytes.data(),static_cast<uint32_t>(bytes.size()),slice,
        [](const void* data,uint32_t count,ArenaSlice& result){return mappedArena.append(data,count,result);});
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
    if(thumbnailAfterAppendTestHook)thumbnailAfterAppendTestHook();
#endif
    if(!appended||!BuildThumbnailPatch(identity,slice,payload->patch)){
        ThumbnailGuard guard;if(thumbnailBatch.Cancel(work.ticket))ThumbnailCloseLocked(true);return true;
    }
    payload->patch.bind=&ThumbnailBindingHook;
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
    if(thumbnailBeforePublishTestHook)thumbnailBeforePublishTestHook();
#endif
#ifdef CHR_FACE_RENDER_THUMBNAIL_PROOF
    bool proofPublished=false;
#endif
    {ThumbnailGuard guard;
        if(!thumbnailCurrent||thumbnailCurrent->epoch!=work.ticket.epoch||thumbnailBatch.Closed())return true;
#ifdef CHR_FACE_RENDER_THUMBNAIL_PROOF
        payload->proof=proof;payload->sliceWrapper=reinterpret_cast<uintptr_t>(slice.wrapper);payload->sliceOffset=slice.byteOffset;payload->sliceBytes=slice.byteCount;
#endif
#ifdef CHR_FACE_RENDER_THUMBNAIL_MARKER
        payload->markerApplied=markerApplied;
#endif
        if(!Enable(payload->patch)){thumbnailBatch.Cancel(work.ticket);ThumbnailCloseLocked(true);return true;}
        const auto published=thumbnailBatch.Publish(work.ticket,payload);
        if(published==thumb::PublishResult::Accepted||published==thumb::PublishResult::BatchReady){
#ifdef CHR_FACE_RENDER_THUMBNAIL_PROOF
            proofPublished=true;
#endif
            payload->cpuReady.store(1,std::memory_order_release);thumbnailStatsDirty.store(1,std::memory_order_release);
            if(published==thumb::PublishResult::BatchReady)thumbnailReadyBatches.fetch_add(1,std::memory_order_relaxed);
        }
    }
#ifdef CHR_FACE_RENDER_THUMBNAIL_PROOF
    if(proofPublished)LogThumbnailCpuProof(work.ticket,identity,proof,slice
#ifdef CHR_FACE_RENDER_THUMBNAIL_MARKER
        ,markerApplied
#endif
        );
#endif
    return true;
}
void FlushThumbnailState() noexcept {
    if(!thumbnailStatsDirty.exchange(0,std::memory_order_acq_rel))return;
    struct Row {uint64_t epoch;uint32_t index,admitted,ready,forward,selected,binds;
#ifdef CHR_FACE_RENDER_THUMBNAIL_PROOF
        uint32_t faceBinds[4];
#endif
    };
    Row rows[ThumbnailBatchLimit*15]{};size_t used=0;
    {ThumbnailGuard guard;for(size_t b=0;b<thumbnailUsed;b++)for(size_t i=0;i<15;i++){
        const auto& p=thumbnailRetained[b].payloads[i];auto& row=rows[used++];row={thumbnailRetained[b].epoch,static_cast<uint32_t>(i),p.admitted.load(),p.cpuReady.load(),p.gateForward.load(),p.selected.load(),p.positionBinds.load()};
#ifdef CHR_FACE_RENDER_THUMBNAIL_PROOF
        for(size_t k=0;k<4;++k)row.faceBinds[k]=p.faceBinds[k].load(std::memory_order_relaxed);
#endif
    }}
    for(size_t i=0;i<used;i++){const auto& r=rows[i];char text[256];
        sprintf_s(text,"ThumbnailBatch epoch=%llu index=%u admitted=%u cpuReady=%u nativeGateForward=%u submissionSelected=%u positionBindingActual=%u; retained helpers, no GPU fence claim",
            static_cast<unsigned long long>(r.epoch),r.index,r.admitted,r.ready,r.forward,r.selected,r.binds);Log(text);}
#ifdef CHR_FACE_RENDER_THUMBNAIL_PROOF
    for(size_t i=0;i<used;i++){const auto& r=rows[i];char text[256]{};
        sprintf_s(text,"ThumbnailFaceBindingProof epoch=%llu index=%u face0=%u face1=%u face2=%u face3=%u total=%u; binding-order indices map to the selected face mesh registry",
            static_cast<unsigned long long>(r.epoch),r.index,r.faceBinds[0],r.faceBinds[1],r.faceBinds[2],r.faceBinds[3],r.binds);Log(text);
    }
#endif
}
