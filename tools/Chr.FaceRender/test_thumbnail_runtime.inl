// Original native-memory/lifecycle tests. No game process, native entry or GPU
// method is called. Real CPU arithmetic has separate pinned dataset fixtures.
Fixture* thumbnailFixturesTest=nullptr;
unsigned thumbnailNativeCallsTest=0,thumbnailDestroyCallsTest=0;
bool thumbnailReentrantDestroyTest=false;
constexpr uintptr_t ThumbnailContextTest=0x7788;
void ThumbnailNativeMock(void* actor,void* context) {
    Check(context==reinterpret_cast<void*>(ThumbnailContextTest));++thumbnailNativeCallsTest;
    // A native activation advances the one-shot actor to Play.
    Put(actor,0x40,6u);Put(actor,0x44,6u);
}
void* ThumbnailDestroyMock(void* grid,unsigned flags) {
    Check(grid==reinterpret_cast<void*>(uintptr_t{0x8899})&&flags==7);++thumbnailDestroyCallsTest;
    Check(thumbnailCurrent==nullptr&&thumbnailPhase==ThumbnailPhase::Closing);
    if(thumbnailReentrantDestroyTest){
        thumbnailReentrantDestroyTest=false;const auto used=thumbnailUsed;
        ThumbnailInitPlay(thumbnailFixturesTest[0].avatar,reinterpret_cast<void*>(ThumbnailContextTest));
        Check(thumbnailUsed==used&&thumbnailPhase==ThumbnailPhase::Closing&&!thumbnailCurrent);
    }
    return reinterpret_cast<void*>(uintptr_t{0xbabe});
}
FaceEvaluationStatus ThumbnailEvaluateMock(std::shared_ptr<const FaceTemplateCpuContext> context,
    const FaceWorkItem& work,const FaceEvaluationEligibility& eligibility,uint32_t bodyType,size_t bytes,FaceCompletedWork& out) noexcept {
    const auto* face=FindFaceTemplate(FaceTemplateSelector(AppearanceSelector(work.draft.data())));
    Check(context&&face&&context->selector()==face->selector&&bytes==face->positionBytes&&bodyType<=1);
    Check(work.ticket.slot==0&&eligibility.verifiedAppearanceVariants&&eligibility.verifiedCosmeticVariants);
    return GeneralEvaluateTest({},work,eligibility,out);
}
void ThumbnailSyncTest(Fixture& f) {memcpy(f.avatar+0x708,f.avatar+0x258,FaceDraftBytes);}
#ifdef CHR_FACE_RENDER_THUMBNAIL_MARKER
bool ThumbnailMarkerAppendTest(const void* bytes,uint32_t count,ArenaSlice& out) noexcept {
    {EditorLifecycle::Guard guard(lifecycle);}
    ++generalAppendCallsTest;out={};Check(bytes&&count==generalExpectedAppendBytesTest);
    if(generalFailAppendTest)return false;
    const auto* begin=static_cast<const uint8_t*>(bytes);generalCopiedBytesTest.insert(generalCopiedBytesTest.end(),begin,begin+count);
    out={gpuWrappers[0],generalUsedBytesTest,count};generalUsedBytesTest+=count;return true;
}
#endif
void ThumbnailPrepareTest(Fixture (&fixtures)[15]) {
    for(uint32_t i=0;i<15;++i){
        auto& f=fixtures[i];f.SetAppearance(0,0);f.SetStyle(3,3);f.SetStyle(7,2);f.SetAccessory(2);f.SetDecal(0);f.SetHair(9);
        Put(f.avatar,0,base+0x2c97ee0);Put(f.avatar,0xaa0,i);Put(f.avatar,0x40,5u);Put(f.avatar,0x44,5u);Put(f.avatar,0x832,uint8_t{0});
        GeneralChangeTest(f,0x31,static_cast<uint8_t>(10+i));ThumbnailSyncTest(f);
        // The actual capture shares resource/context/stream tables across all15
        // owners. Model identity, never resource identity alone, separates them.
        Put(f.model,0x70,fixtures[0].resource);Put(f.model,0x78,uintptr_t{0x5566});
        Put(f.browModel,0x70,fixtures[0].browResource);Put(f.lashModel,0x70,fixtures[0].lashResource);
        Put(f.eyeModel,0x70,fixtures[0].eyeResource);Put(f.accessoryModel,0x70,fixtures[0].accessoryResource);
        Put(reinterpret_cast<void*>(base+0x3c160a0),i*8,f.avatar);
    }
}
void ThumbnailGateTest(Fixture& f) {ThumbnailInitPlay(f.avatar,reinterpret_cast<void*>(ThumbnailContextTest));}
void ThumbnailStartTest(Fixture (&fixtures)[15]) {
    const auto prior=thumbnailNativeCallsTest;for(auto& f:fixtures)ThumbnailGateTest(f);
    Check(thumbnailPhase==ThumbnailPhase::Active&&thumbnailCurrent&&!thumbnailBatch.AllReady());Check(thumbnailNativeCallsTest==prior);
}
void ThumbnailEndTest() {
    Check(ThumbnailGridDestroy(reinterpret_cast<void*>(uintptr_t{0x8899}),7)==reinterpret_cast<void*>(uintptr_t{0xbabe}));
}
Patch* ThumbnailExpectedTest(Fixture& f,void* model=nullptr) {
    if(!model)model=f.model;
    const auto address=reinterpret_cast<uintptr_t>(model);
    uintptr_t incoming[]{base+0x2c93388,Read<uintptr_t>(address,0x70),Read<uintptr_t>(address,0x78)};
    return ThumbnailSelect(model,incoming);
}
void ThumbnailCpuTickTest() {
    generalExpectedAppendBytesTest=25392+12320+35328+13856+FindStyle(5,2)->positionBytes;
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
    generalExpectedAppendBytesTest+=FindStyle(4,1)->positionBytes;
#endif
    Check(ProcessThumbnailWork());
}
void ThumbnailRetireAfterEvaluateTest(){thumbnailAfterEvaluateTestHook=nullptr;ThumbnailRetire(thumbnailFixturesTest[0].avatar);}
void ThumbnailCloseAfterAppendTest(){thumbnailAfterAppendTestHook=nullptr;ThumbnailEndTest();}
void ThumbnailCloseBeforePublishTest(){thumbnailBeforePublishTestHook=nullptr;ThumbnailEndTest();}
void RunThumbnailRuntimeTests() {
    Check(ThumbnailEditorAuthority()!=0&&StandaloneActive());
    const auto originalBase=base;const auto originalEvaluator=generalTemplateEvaluationTestHook;
#ifdef CHR_FACE_RENDER_THUMBNAIL_MARKER
    const auto originalAppend=generalAppendTestHook;generalAppendTestHook=ThumbnailMarkerAppendTest;
#endif
    auto table=VirtualAlloc(nullptr,4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);Check(table);
    base=reinterpret_cast<uintptr_t>(table)-0x3c160a0;
    // Large synthetic objects are owned separately from the game and test stack.
    auto fixturesOwner=std::make_unique<Fixture[]>(15);auto& fixtures=*reinterpret_cast<Fixture(*)[15]>(fixturesOwner.get());
    thumbnailFixturesTest=fixtures;originalThumbnailInitPlay=ThumbnailNativeMock;originalThumbnailGridDestroy=ThumbnailDestroyMock;
    generalTemplateEvaluationTestHook=ThumbnailEvaluateMock;generalFailAppendTest=false;
    const auto mainPatches=generalPatchUsed;const auto mainRegistrations=registered.load();
    ThumbnailPrepareTest(fixtures);
    Identity identity{};FaceDraft draft{};uintptr_t context=0;
    Check(SnapshotThumbnailWhole(reinterpret_cast<uintptr_t>(fixtures[0].avatar),identity,draft,context));
    Identity untouched{};untouched.id=987;
    Check(!SnapshotDomain(fixtures[0].avatar,0,PreviewDomain::Main,untouched)&&untouched.id==987);
    Check(!SnapshotDomain(fixtures[0].avatar,1,PreviewDomain::Thumbnail,untouched)&&untouched.id==987);
    Put(fixtures[0].avatar,0xaa0,15u);Check(!SnapshotThumbnailWhole(reinterpret_cast<uintptr_t>(fixtures[0].avatar),identity,draft,context));Put(fixtures[0].avatar,0xaa0,0u);
    Put(fixtures[0].streams,8,13u);Check(!SnapshotThumbnailWhole(reinterpret_cast<uintptr_t>(fixtures[0].avatar),identity,draft,context));Put(fixtures[0].streams,8,12u);
    // Missing resource readiness is retried without running native activation.
    Put(fixtures[0].wrapper,0x20,uintptr_t{0});ThumbnailGateTest(fixtures[0]);Check(!thumbnailNativeCallsTest&&!thumbnailValid[0]);
    Put(fixtures[0].wrapper,0x20,uintptr_t{0x123456});ThumbnailStartTest(fixtures);
    const auto firstEpoch=thumbnailCurrent->epoch;auto* first=thumbnailCurrent;
    for(size_t i=0;i<14;++i){ThumbnailCpuTickTest();Check(!thumbnailBatch.AllReady());Check(!ThumbnailExpectedTest(fixtures[i]));}
    ThumbnailCpuTickTest();Check(thumbnailBatch.AllReady());Check(!ProcessThumbnailWork());
    for(size_t i=0;i<15;++i){
        auto& p=first->payloads[i];Check(p.cpuReady.load()==1&&p.patch.enabled.load());
#ifdef CHR_FACE_RENDER_THUMBNAIL_MARKER
        Check(p.markerApplied==(i==0));
        auto baselineTicket=p.ticket;baselineTicket.index=1;thumb::CpuProofV1 baselineProof{};std::vector<uint8_t> baseline;
        bool baselineMarked=true;Check(EvaluateThumbnailBundle(p.identity,p.draft,baselineTicket,baseline,&baselineProof,&baselineMarked)&&!baselineMarked);
        Check(p.proof.draft==baselineProof.draft&&p.proof.coefficients==baselineProof.coefficients);
        if(i==0){Check(p.proof.facePositions!=baselineProof.facePositions&&p.proof.bundle!=baselineProof.bundle);
            auto expected=baseline;
            // Independently known accepted default layout; not the runtime's
            // span-construction routine. Only these nine X streams can change.
            constexpr uint32_t starts[]{0,9872,17648,23856,25392,26768,37712,73040,79968};
            constexpr uint32_t counts[]{822,648,517,128,114,912,2944,577,577};
            for(size_t s=0;s<9;++s)for(uint32_t v=0;v<counts[s];++v){const auto at=starts[s]+v*12;float x{};memcpy(&x,expected.data()+at,4);x+=0.025f;memcpy(expected.data()+at,&x,4);}
            Check(!memcmp(generalCopiedBytesTest.data()+p.sliceOffset,expected.data(),expected.size()));
            std::array<float,130> expectedCoefficients{};memset(expectedCoefficients.data(),p.draft[0x31],sizeof(expectedCoefficients));
            thumb::CpuProofV1 expectedProof{};Check(thumb::BuildCpuProofV1(p.draft,expectedCoefficients.data(),130,expected.data(),expected.size(),25392,expectedProof));
            Check(p.proof.draft==expectedProof.draft&&p.proof.coefficients==expectedProof.coefficients&&
                p.proof.facePositions==expectedProof.facePositions&&p.proof.bundle==expectedProof.bundle);
            // TypeB, muscular selector100 and a missing brow each refuse the
            // marker while the ordinary CPU bundle remains successful.
            for(unsigned scope=0;scope<3;++scope){auto alternate=p.identity;auto input=p.draft;
                if(scope==0)alternate.bodyType=1;
                if(scope==1){alternate.appearanceSelector=100;alternate.bodySelector=100;const uint32_t selector=100;memcpy(input.data()+12,&selector,4);}
                if(scope==2){alternate.brow.selector=0;const uint32_t selector=0;memcpy(input.data()+0x18,&selector,4);}
                bool marked=true;thumb::CpuProofV1 proof{};std::vector<uint8_t> normal;
                Check(EvaluateThumbnailBundle(alternate,input,p.ticket,normal,&proof,&marked)&&!marked&&proof.available);
                auto normalTicket=p.ticket;normalTicket.index=1;thumb::CpuProofV1 expectedNormalProof{};std::vector<uint8_t> expectedNormal;
                Check(EvaluateThumbnailBundle(alternate,input,normalTicket,expectedNormal,&expectedNormalProof,&marked)&&!marked&&normal==expectedNormal);
            }
        }else{Check(p.proof.facePositions==baselineProof.facePositions&&p.proof.bundle==baselineProof.bundle);
            Check(!memcmp(generalCopiedBytesTest.data()+p.sliceOffset,baseline.data(),baseline.size()));}
#endif
#ifdef CHR_FACE_RENDER_THUMBNAIL_PROOF
        Check(p.proof.available&&p.proof.faceBytes==25392&&p.proof.bundleBytes==generalExpectedAppendBytesTest);
        Check(p.sliceWrapper==reinterpret_cast<uintptr_t>(gpuWrappers[0])&&p.sliceBytes==generalExpectedAppendBytesTest&&p.sliceOffset==p.patch.bindings[0].targetByteOffset);
        for(size_t j=0;j<i;++j){const auto& prior=first->payloads[j].proof;
            Check(p.proof.draft!=prior.draft&&p.proof.coefficients!=prior.coefficients&&p.proof.facePositions!=prior.facePositions&&p.proof.bundle!=prior.bundle);
            Check(p.sliceOffset>=first->payloads[j].sliceOffset+first->payloads[j].sliceBytes);
        }
#endif
        const auto expectedPatchCount=4+2+1+2+FindStyle(5,2)->meshCount
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
            +FindStyle(4,1)->meshCount
#endif
            ;Check(p.patch.count==expectedPatchCount&&ValidatePlan(p.patch));
        const auto prior=thumbnailNativeCallsTest;ThumbnailGateTest(fixtures[i]);Check(thumbnailNativeCallsTest==prior+1);
        Check(Read<uint32_t>(reinterpret_cast<uintptr_t>(fixtures[i].avatar),0x40)==6);
        for(auto* model:{fixtures[i].model,fixtures[i].browModel,fixtures[i].lashModel,fixtures[i].eyeModel,fixtures[i].accessoryModel}){
            Check(ThumbnailExpectedTest(fixtures[i],model)==&p.patch);
            const auto addr=reinterpret_cast<uintptr_t>(model);uintptr_t bad[]{base+0x2c93388,Read<uintptr_t>(addr,0x70),1};Check(!ThumbnailSelect(model,bad));
        }
        if(i)Check(p.patch.bindings[0].targetByteOffset!=first->payloads[i-1].patch.bindings[0].targetByteOffset);
        void* cache=reinterpret_cast<void*>(uintptr_t{123});void* renderContext[]{nullptr,&cache};
        for(size_t j=0;j<p.patch.count;++j){const auto& b=p.patch.bindings[j];expectedBindOffset=b.targetByteOffset;
            Descriptor source{0,b.sourceByteOffset,b.instanceIndex,0,b.streamRecord,b.mesh,nullptr};Check(BindPosition(&p.patch,renderContext,&source));}
        Check(p.positionBinds.load()==p.patch.count);
#ifdef CHR_FACE_RENDER_THUMBNAIL_PROOF
        for(size_t j=0;j<4;++j)Check(p.faceBinds[j].load()==1);
#endif
    }
    // Actual scoped submissions borrow the exact per-model immutable patch.
    unsigned char descriptor[0x38]{};expectedPatch=&first->payloads[0].patch;
    uintptr_t incoming[]{base+0x2c93388,reinterpret_cast<uintptr_t>(fixtures[0].resource),0x5566};
    const auto submitted=submissionCalls;SubmissionHook(fixtures[0].model,reinterpret_cast<void*>(uintptr_t{2}),incoming,4,descriptor,6,7,8,9,10,1.25f);
    Check(submissionCalls==submitted+1&&!Read<Patch*>(reinterpret_cast<uintptr_t>(descriptor),0x30));
    // Any FACE/material/model mismatch removes future lookup, including Play.
    GeneralChangeTest(fixtures[1],0x31,90);ThumbnailSyncTest(fixtures[1]);Check(!ThumbnailExpectedTest(fixtures[1]));
    GeneralChangeTest(fixtures[1],0x31,11);ThumbnailSyncTest(fixtures[1]);Check(ThumbnailExpectedTest(fixtures[1])==&first->payloads[1].patch);
    Put(fixtures[1].avatar,0xa9c,1u);Check(!ThumbnailExpectedTest(fixtures[1]));Put(fixtures[1].avatar,0xa9c,0u);
    Put(fixtures[1].avatar,0x40,7u);Check(!ThumbnailExpectedTest(fixtures[1]));Put(fixtures[1].avatar,0x40,6u);
    const auto oldTicket=first->payloads[0].ticket;ThumbnailRetire(fixtures[0].avatar);
    Check(!ThumbnailExpectedTest(fixtures[0])&&ThumbnailExpectedTest(fixtures[1]));Check(first->payloads[0].patch.enabled.load());
    // A deferred descriptor retains its private positions after reset/destruction.
    const auto& late=first->payloads[0].patch.bindings[0];expectedBindOffset=late.targetByteOffset;
    void* cache=reinterpret_cast<void*>(uintptr_t{123});void* rc[]{nullptr,&cache};Descriptor source{0,late.sourceByteOffset,late.instanceIndex,0,late.streamRecord,late.mesh,nullptr};
    Check(BindPosition(&first->payloads[0].patch,rc,&source));thumbnailReentrantDestroyTest=true;ThumbnailEndTest();Check(BindPosition(&first->payloads[0].patch,rc,&source));
#ifdef CHR_FACE_RENDER_THUMBNAIL_PROOF
    Check(first->payloads[0].faceBinds[0].load()==3);
    for(size_t j=1;j<4;++j)Check(first->payloads[0].faceBinds[j].load()==1);
    Check(first->payloads[0].positionBinds.load()==first->payloads[0].patch.count+2);
#endif
    ThumbnailPrepareTest(fixtures);ThumbnailStartTest(fixtures);Check(thumbnailCurrent->epoch>firstEpoch);
    for(size_t i=0;i<15;++i)ThumbnailCpuTickTest();Check(thumbnailBatch.AllReady());
    Check(!thumbnailBatch.Select(oldTicket,reinterpret_cast<uintptr_t>(fixtures[0].model),reinterpret_cast<uintptr_t>(fixtures[0].resource),0x5566));
    Check(ThumbnailExpectedTest(fixtures[0])!=&first->payloads[0].patch);ThumbnailEndTest();
    // Full-FACE changes during collection cannot admit the earlier snapshot.
    ThumbnailPrepareTest(fixtures);ThumbnailGateTest(fixtures[0]);GeneralChangeTest(fixtures[0],0x31,90);ThumbnailSyncTest(fixtures[0]);
    for(size_t i=1;i<15;++i)ThumbnailGateTest(fixtures[i]);Check(thumbnailPhase==ThumbnailPhase::Failed);Check(!ProcessThumbnailWork());ThumbnailEndTest();
    // Changing an already-computed candidate before activation falls back once;
    // it never silently activates the older geometry or rearms the same grid.
    ThumbnailPrepareTest(fixtures);ThumbnailStartTest(fixtures);for(size_t i=0;i<15;++i)ThumbnailCpuTickTest();
    GeneralChangeTest(fixtures[0],0x31,91);ThumbnailSyncTest(fixtures[0]);const auto beforeChanged=thumbnailNativeCallsTest;
    ThumbnailGateTest(fixtures[0]);Check(thumbnailPhase==ThumbnailPhase::Failed&&thumbnailNativeCallsTest==beforeChanged+1);
    ThumbnailGateTest(fixtures[1]);Check(thumbnailPhase==ThumbnailPhase::Failed);ThumbnailEndTest();
    // Native cancel832 forwards immediately even while the batch is pending.
    ThumbnailPrepareTest(fixtures);ThumbnailStartTest(fixtures);Put(fixtures[0].avatar,0x832,uint8_t{1});const auto beforeCancel=thumbnailNativeCallsTest;
    ThumbnailGateTest(fixtures[0]);Check(thumbnailNativeCallsTest==beforeCancel+1&&thumbnailPhase==ThumbnailPhase::Failed);ThumbnailEndTest();
    // Owned-worker boundaries: retirement, close after append, close before
    // publication all reject late output; main renderer remains installed.
    for(unsigned boundary=0;boundary<3;++boundary){ThumbnailPrepareTest(fixtures);ThumbnailStartTest(fixtures);const auto before=generalAppendCallsTest;
        if(boundary==0)thumbnailAfterEvaluateTestHook=ThumbnailRetireAfterEvaluateTest;
        if(boundary==1)thumbnailAfterAppendTestHook=ThumbnailCloseAfterAppendTest;
        if(boundary==2)thumbnailBeforePublishTestHook=ThumbnailCloseBeforePublishTest;
        auto* pending=thumbnailCurrent;ThumbnailCpuTickTest();Check(!pending->payloads[0].cpuReady.load());Check(!ThumbnailExpectedTest(fixtures[0]));
        Check(generalAppendCallsTest==before+(boundary?1u:0u));Check(StandaloneActive());if(boundary==0)ThumbnailEndTest();
    }
    ThumbnailPrepareTest(fixtures);ThumbnailStartTest(fixtures);generalFailAppendTest=true;ThumbnailCpuTickTest();generalFailAppendTest=false;
    Check(thumbnailPhase==ThumbnailPhase::Failed&&!thumbnailBatch.AllReady());ThumbnailEndTest();
    ThumbnailPrepareTest(fixtures);ThumbnailGateTest(fixtures[0]);const auto beforeTimeout=thumbnailNativeCallsTest;
    for(uint32_t i=1;i<ThumbnailGateLimit;++i)ThumbnailGateTest(fixtures[0]);
    Check(thumbnailPhase==ThumbnailPhase::Failed&&thumbnailNativeCallsTest==beforeTimeout+1);
    ThumbnailGateTest(fixtures[1]);Check(thumbnailPhase==ThumbnailPhase::Failed);ThumbnailEndTest();
    // A finite retained-pool bound refuses whole batches without address reuse.
    while(thumbnailUsed<ThumbnailBatchLimit){ThumbnailPrepareTest(fixtures);ThumbnailStartTest(fixtures);ThumbnailEndTest();}
    ThumbnailPrepareTest(fixtures);for(auto& f:fixtures)ThumbnailGateTest(f);
    Check(thumbnailUsed==ThumbnailBatchLimit&&thumbnailPhase==ThumbnailPhase::Failed);ThumbnailEndTest();
    Check(generalPatchUsed==mainPatches&&registered.load()==mainRegistrations&&StandaloneActive());
    FlushThumbnailState();generalTemplateEvaluationTestHook=originalEvaluator;base=originalBase;Check(VirtualFree(table,0,MEM_RELEASE));
#ifdef CHR_FACE_RENDER_THUMBNAIL_MARKER
    generalAppendTestHook=originalAppend;
#endif
    thumbnailFixturesTest=nullptr;
    std::printf("Thumbnail runtime:15 unique model owners with shared resources; whole-bundle barrier; state5 gate, state6 submission, cancel, stale FACE, retirement/reopen, late CPU/upload publication, retained deferred bindings,16-batch bound and main-path isolation checked\n");
}
