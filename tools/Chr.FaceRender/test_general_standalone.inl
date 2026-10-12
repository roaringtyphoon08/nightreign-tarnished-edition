// Original scheduling/render-contract mocks, not CPU geometry equivalence tests.
// Include after runtime Fixture/Draw. No native allocation, device or game call.
Fixture* generalFixturesTest=nullptr;
void* generalEditorTest=nullptr;
unsigned generalEditorCallsTest=0,generalPreviewCallsTest=0,generalResetCallsTest=0,generalFreeCallsTest=0;
unsigned generalActionTest=0,generalAppendCallsTest=0;
uint32_t generalUsedBytesTest=0;
bool generalFailAppendTest=false;
bool generalAutoSettleTest=true;
std::vector<uint8_t> generalCopiedBytesTest;
constexpr uintptr_t GeneralFlagsTest=0x1234,GeneralContextTest=0x5678;
uint32_t generalExpectedAppendBytesTest=static_cast<uint32_t>(GeneralBundleBytes);
#ifdef CHR_FACE_RENDER_EYES
constexpr size_t GeneralExpectedBindings=9;
#elif defined(CHR_FACE_RENDER_LASHES)
constexpr size_t GeneralExpectedBindings=7;
#elif defined(CHR_FACE_RENDER_BROWS)
constexpr size_t GeneralExpectedBindings=6;
#else
constexpr size_t GeneralExpectedBindings=4;
#endif
void GeneralChangeTest(Fixture& fixture,size_t offset,uint8_t value) {
    fixture.avatar[0x258+offset]=value; fixture.avatar[0x870+offset]=value;
}
void GeneralObserveTest(Fixture& fixture) {
    StandalonePreviewUpdate(fixture.avatar+0xb0,reinterpret_cast<void*>(GeneralContextTest));
    if(generalAutoSettleTest) generalClockTest+=GeneralDraftSettleMs;
}
void GeneralEditorTickTest() {
    StandaloneEditorUpdate(generalEditorTest,1.5f,reinterpret_cast<void*>(GeneralFlagsTest));
}
Patch* GeneralExpectedTest(Fixture& fixture) {
    uintptr_t incoming[]{base+0x2c93388,reinterpret_cast<uintptr_t>(fixture.resource),0};
    return StandaloneSelect(fixture.model,incoming);
}
void GeneralDrawTest(Fixture& fixture,bool enabled) {
    unsigned char descriptor[0x38]{}; expectedPatch=GeneralExpectedTest(fixture);
    Check((expectedPatch!=nullptr)==enabled);
    const auto calls=submissionCalls; Draw(fixture,descriptor); Check(submissionCalls==calls+1);
    Check(Read<Patch*>(reinterpret_cast<uintptr_t>(descriptor),0x30)==nullptr);
#ifdef CHR_FACE_RENDER_BROWS
    uintptr_t childInterface[]{base+0x2c93388,reinterpret_cast<uintptr_t>(fixture.browResource),0};
    Check(StandaloneSelect(fixture.browModel,childInterface)==expectedPatch);
    childInterface[2]=1;Check(!StandaloneSelect(fixture.browModel,childInterface));childInterface[2]=0;
    if(expectedPatch) {
        Check(expectedPatch->count==GeneralExpectedBindings);
        Check(expectedPatch->bindings[4].sourceByteOffset==4960 && expectedPatch->bindings[5].sourceByteOffset==20960);
        Check(expectedPatch->bindings[4].targetByteOffset==expectedPatch->bindings[0].targetByteOffset+FacePacketV1::SelectedBytes);
        Check(expectedPatch->bindings[5].targetByteOffset==expectedPatch->bindings[4].targetByteOffset+1376);
        void* cache=reinterpret_cast<void*>(uintptr_t{123});void* renderContext[]{nullptr,&cache};
        const auto priorOffset=expectedBindOffset;
        for(size_t i=4;i<expectedPatch->count;++i) {
            const auto& b=expectedPatch->bindings[i];
            Descriptor source{0,b.sourceByteOffset,b.instanceIndex,0,b.streamRecord,b.mesh,nullptr};
            expectedBindOffset=b.targetByteOffset;const auto priorBinds=nativeBinds;
            Check(BindPosition(expectedPatch,renderContext,&source));Check(nativeBinds==priorBinds+1);
            source.streamIndex=1;Check(!BindPosition(expectedPatch,renderContext,&source));
            source.streamIndex=0;++source.byteOffset;Check(!BindPosition(expectedPatch,renderContext,&source));
            Check(nativeBinds==priorBinds+1);
        }
        expectedBindOffset=priorOffset;
    }
    SubmissionHook(fixture.browModel,reinterpret_cast<void*>(uintptr_t{2}),childInterface,
        4,descriptor,6,7,8,9,10,1.25f);
    Check(Read<Patch*>(reinterpret_cast<uintptr_t>(descriptor),0x30)==nullptr);
    auto* selectedPatch=expectedPatch;expectedPatch=reinterpret_cast<Patch*>(uintptr_t{0x2222});
    Put(descriptor,0x30,expectedPatch);
    SubmissionHook(fixture.browModel,reinterpret_cast<void*>(uintptr_t{2}),childInterface,
        4,descriptor,6,7,8,9,10,1.25f);
    Check(Read<Patch*>(reinterpret_cast<uintptr_t>(descriptor),0x30)==expectedPatch);
    Put(descriptor,0x30,static_cast<Patch*>(nullptr));expectedPatch=selectedPatch;
#endif
#ifdef CHR_FACE_RENDER_LASHES
    uintptr_t lashInterface[]{base+0x2c93388,reinterpret_cast<uintptr_t>(fixture.lashResource),0};
    Check(StandaloneSelect(fixture.lashModel,lashInterface)==expectedPatch);
    lashInterface[2]=1;Check(!StandaloneSelect(fixture.lashModel,lashInterface));lashInterface[2]=0;
    if(expectedPatch) {
        Check(expectedPatch->bindings[6].sourceByteOffset==LashSourceOffset);
        Check(expectedPatch->bindings[6].targetByteOffset==expectedPatch->bindings[0].targetByteOffset+GeneralLashOffset);
    }
    SubmissionHook(fixture.lashModel,reinterpret_cast<void*>(uintptr_t{2}),lashInterface,
        4,descriptor,6,7,8,9,10,1.25f);
    Check(Read<Patch*>(reinterpret_cast<uintptr_t>(descriptor),0x30)==nullptr);
    auto* selectedLashPatch=expectedPatch;expectedPatch=reinterpret_cast<Patch*>(uintptr_t{0x3333});Put(descriptor,0x30,expectedPatch);
    SubmissionHook(fixture.lashModel,reinterpret_cast<void*>(uintptr_t{2}),lashInterface,
        4,descriptor,6,7,8,9,10,1.25f);
    Check(Read<Patch*>(reinterpret_cast<uintptr_t>(descriptor),0x30)==expectedPatch);
    Put(descriptor,0x30,static_cast<Patch*>(nullptr));expectedPatch=selectedLashPatch;
#endif
}
#ifdef CHR_FACE_RENDER_LASHES
int GeneralLashEvaluateMock(uint64_t handle,const float* coefficients,size_t count,uint32_t type,uint8_t* out,size_t bytes) noexcept {
    { EditorLifecycle::Guard guard(lifecycle); }
#ifdef CHR_FACE_RENDER_STYLE_VARIANTS
    Check(handle>=7001 && handle<=7003);Check(FindStyle(7,static_cast<uint32_t>(handle-7000))->positionBytes==bytes);
    const bool supportedBytes=bytes>0 && bytes<=38496;
#else
    (void)handle;
    const bool supportedBytes=bytes==ChrFaceGenLashPositionBytesV1;
#endif
    Check(coefficients && count==130 && type==0 && out && supportedBytes);
    memset(out,reinterpret_cast<const uint8_t*>(coefficients)[0],bytes);return 0;
}
void CheckLashSnapshot(Fixture& fixture) {
    Identity root{};uintptr_t context=0;
    Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));
    Check(root.lash.model==reinterpret_cast<uintptr_t>(fixture.lashModel));
    for(const auto offset:{size_t{0x10},size_t{0x660}}) {
        Put(fixture.lashModel,offset,uintptr_t{1});Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));
        Put(fixture.lashModel,offset,uintptr_t{0});
    }
    Put(fixture.lashModel,0x6a2,uint8_t{1});Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));Put(fixture.lashModel,0x6a2,uint8_t{0});
    Put(fixture.lashPart,0x148,uint32_t{7});Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));Put(fixture.lashPart,0x148,uint32_t{27});
    Put(fixture.lashStreams,24,uint32_t{45793});Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));Put(fixture.lashStreams,24,LashSourceOffset);
    Put(fixture.lashWrapper,0x28,uint32_t{175327});Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));Put(fixture.lashWrapper,0x28,LashNativeBufferBytes);
    Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));const auto before=root;
    Put(fixture.lashModel,0x78,uintptr_t{1});Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));
    Check(!Equal(before,root));Put(fixture.lashModel,0x78,uintptr_t{0});
}
void GeneralReplaceLashAfterEvaluate() {
    generalAfterEvaluateTestHook=nullptr;Put(generalFixturesTest[0].lashModel,0x70,generalFixturesTest[1].lashResource);
    GeneralObserveTest(generalFixturesTest[0]);
}
#endif
#ifdef CHR_FACE_RENDER_BROWS
int GeneralBrowEvaluateMock(uint64_t handle,const float* coefficients,size_t count,uint32_t type,uint8_t* out,size_t bytes) noexcept {
    { EditorLifecycle::Guard guard(lifecycle); }
#ifdef CHR_FACE_RENDER_STYLE_VARIANTS
    Check(handle>=3001 && handle<=3016);Check(FindStyle(3,static_cast<uint32_t>(handle-3000))->positionBytes==bytes);
    const bool supportedBytes=bytes>0 && bytes<=18704;
#else
    (void)handle;
    const bool supportedBytes=bytes==ChrFaceGenBrowPositionBytesV1;
#endif
    Check(coefficients && count==130 && type==0 && out && supportedBytes);
    memset(out,reinterpret_cast<const uint8_t*>(coefficients)[0],bytes);return 0;
}
void CheckBrowSnapshot(Fixture& fixture) {
    Identity root{};uintptr_t context=0;
    Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));
    Check(root.brow.model==reinterpret_cast<uintptr_t>(fixture.browModel));
    for(const auto offset:{size_t{0x10},size_t{0x660}}) {
        Put(fixture.browModel,offset,uintptr_t{1});
        Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));
        Put(fixture.browModel,offset,uintptr_t{0});
    }
    Put(fixture.browModel,0x6a2,uint8_t{1});Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));
    Put(fixture.browModel,0x6a2,uint8_t{0});
    Put(fixture.browPart,0x148,uint32_t{3});Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));
    Put(fixture.browPart,0x148,uint32_t{26});
    Put(fixture.browStreams,24,uint32_t{4961});Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));
    Put(fixture.browStreams,24,uint32_t{4960});
    Put(fixture.browWrapper,0x28,uint32_t{61087});Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));
    Put(fixture.browWrapper,0x28,BrowNativeBufferBytes);
    Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));
    const auto prior=root;
    Put(fixture.browModel,0x78,uintptr_t{1});Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));
    Check(!Equal(root,prior));Put(fixture.browModel,0x78,uintptr_t{0});
}
void GeneralReplaceBrowAfterEvaluate() {
    generalAfterEvaluateTestHook=nullptr;
    Put(generalFixturesTest[0].browModel,0x70,generalFixturesTest[1].browResource);
    GeneralObserveTest(generalFixturesTest[0]);
}
#endif
FaceEvaluationStatus GeneralEvaluateTest(std::shared_ptr<const FaceCpuContext>,const FaceWorkItem& work,
    const FaceEvaluationEligibility& eligibility,FaceCompletedWork& output) noexcept {
    { EditorLifecycle::Guard guard(lifecycle); } // Would deadlock if worker held metadata guard.
    Check(work.ticket.slot==eligibility.slot && work.ticket.owner.generationOrdinal==eligibility.owner.generationOrdinal);
#ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
    Check(eligibility.verifiedAppearanceVariants && IsAppearanceSelector(AppearanceSelector(work.draft.data())));
#else
    Check(eligibility.bodyResource=="fc_m_0000" && eligibility.faceResource=="FG_A_0100");
#endif
    Check(CompatibleGeneralFaceDraft(work.draft.data(),eligibility.resourceReference.data(),eligibility.verifiedHairStyles,
        eligibility.verifiedStyleVariants,eligibility.verifiedAppearanceVariants,eligibility.verifiedCosmeticVariants));
    for(size_t i=0;i<FaceDraftBytes;++i)
        if(!IsGeneralFaceMutableByte(i) && !(eligibility.verifiedAppearanceVariants && i>=12 && i<16) &&
            !(eligibility.verifiedAppearanceVariants && i>=0x1c && i<0x20) &&
            !(eligibility.verifiedCosmeticVariants && i>=0x20 && i<0x28) &&
            !(eligibility.verifiedHairStyles && i>=16 && i<20) &&
            !(eligibility.verifiedStyleVariants && ((i>=0x18 && i<0x1c) || (i>=0x28 && i<0x2c))))
            Check(work.draft[i]==eligibility.resourceReference[i]);
#ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
    const auto* record=FindFaceTemplate(FaceTemplateSelector(AppearanceSelector(work.draft.data())));Check(record);
    output={work.ticket,std::make_shared<const FaceResultBytes>(FaceTemplatePacketV1::SelectedPositions+record->positionBytes,work.draft[0x31])};
#else
    output={work.ticket,std::make_shared<const FaceResultBytes>(FacePacketV1::Bytes,work.draft[0x31])};
#endif
    return FaceEvaluationStatus::Success;
}
bool GeneralAppendTest(const void* bytes,uint32_t count,ArenaSlice& out) noexcept {
    { EditorLifecycle::Guard guard(lifecycle); }
    ++generalAppendCallsTest; out={};
    Check(bytes && count==generalExpectedAppendBytesTest);
    if(generalFailAppendTest) return false;
    const auto source=static_cast<const uint8_t*>(bytes);
    for(size_t i=1;i<count;++i) if(source[i]!=source[0]) { Check(false); return false; }
    generalCopiedBytesTest.insert(generalCopiedBytesTest.end(),source,source+count);
    out={gpuWrappers[0],generalUsedBytesTest,count}; generalUsedBytesTest+=count;
    return true;
}
void* GeneralDestroyMock(void* editor,unsigned flags) {
    Check(editor==generalEditorTest && flags==0);
    EditorLifecycle::Guard guard(lifecycle);
    Check(!lifecycle.CurrentEditor(guard,reinterpret_cast<uintptr_t>(editor)));
    return reinterpret_cast<void*>(uintptr_t{0xabcd});
}
void GeneralEditorMock(void* editor,float delta,void* flags) {
    ++generalEditorCallsTest; Check(editor==generalEditorTest && delta==1.5f && flags==reinterpret_cast<void*>(GeneralFlagsTest));
    { EditorLifecycle::Guard guard(lifecycle); }
    if(generalActionTest==1) { generalActionTest=0; StandaloneEditorDestroy(editor,0); }
}
void GeneralFreeMock(void* avatar) {
    ++generalFreeCallsTest; EditorLifecycle::Guard guard(lifecycle);
    Check(!FindPreview(guard,reinterpret_cast<uintptr_t>(avatar)));
}
void GeneralResetMock(void* avatar) {
    ++generalResetCallsTest;
    { EditorLifecycle::Guard guard(lifecycle); Check(!FindPreview(guard,reinterpret_cast<uintptr_t>(avatar))); }
    StandalonePreFree(avatar);
    { EditorLifecycle::Guard guard(lifecycle); Check(!FindPreview(guard,reinterpret_cast<uintptr_t>(avatar))); }
}
void GeneralPreviewMock(void* pointer,void* context) {
    ++generalPreviewCallsTest; Check(context==reinterpret_cast<void*>(GeneralContextTest));
    { EditorLifecycle::Guard guard(lifecycle); }
    const auto avatar=Read<uintptr_t>(reinterpret_cast<uintptr_t>(pointer),0x20);
    if(generalActionTest==2) { generalActionTest=0; StandaloneReset(reinterpret_cast<void*>(avatar)); }
    else if(generalActionTest==3) {
        generalActionTest=0; const auto published=generalPublished.load();
        ProcessGeneralFaceWork(); Check(generalPublished.load()==published);
        Check(GeneralExpectedTest(generalFixturesTest[0])==nullptr);
    } else if(generalActionTest==4) {
        generalActionTest=0; GeneralChangeTest(generalFixturesTest[0],0x31,199); GeneralObserveTest(generalFixturesTest[0]);
    }
}
void GeneralEditAfterEvaluateTest() {
    generalAfterEvaluateTestHook=nullptr;
    GeneralChangeTest(generalFixturesTest[0],0x31,88); GeneralObserveTest(generalFixturesTest[0]);
}
void GeneralEditAfterAppendTest() {
    generalAfterAppendTestHook=nullptr;
    GeneralChangeTest(generalFixturesTest[0],0x31,99); GeneralObserveTest(generalFixturesTest[0]);
}
void GeneralCloseAfterEvaluateTest() {
    generalAfterEvaluateTestHook=nullptr; StandaloneEditorDestroy(generalEditorTest,0);
}
void GeneralEditBeforePublishTest() {
    generalBeforePublishTestHook=nullptr;
    GeneralChangeTest(generalFixturesTest[0],0x31,101); GeneralObserveTest(generalFixturesTest[0]);
}
void GeneralRetireBeforePublishTest() {
    generalBeforePublishTestHook=nullptr; StandaloneReset(generalFixturesTest[0].avatar);
}
void GeneralNestedAfterEvaluateTest() {
    generalAfterEvaluateTestHook=nullptr; generalActionTest=4; GeneralObserveTest(generalFixturesTest[0]);
}
#ifdef CHR_FACE_RENDER_HAIR_STYLES
void CheckHairSnapshot(Fixture& fixture) {
    Identity root{},prior{};uintptr_t context{};
    unsigned choices=0;
    // Menu values independently enumerated, not selected from production data.
    for(unsigned selector=0;selector<126;++selector) {
        if(!(selector<11 || selector>=100)) continue;
        fixture.SetHair(selector);
        Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));
        Check(root.hair.selector==selector && root.hair.model==reinterpret_cast<uintptr_t>(fixture.hairModel));
        if(choices) Check(!Equal(root,prior));prior=root;++choices;
    }
    Check(choices==37);
    fixture.SetHair(9);
    Put(fixture.hairModel,0x10,uintptr_t{123});Put(fixture.hairModel,0x660,uintptr_t{456});
    Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context)); // Native helpers stay native.
    Put(fixture.hairModel,0x10,uintptr_t{0});Put(fixture.hairModel,0x660,uintptr_t{0});
    fixture.hairName[8]=L'8';Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));fixture.SetHair(9);
    Put(fixture.hairPart,0x148,uint32_t{1});Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));fixture.SetHair(9);
    Put(fixture.hairResource,0xa8,uint32_t{99});Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));fixture.SetHair(9);
    Put(fixture.hairPart,0x10,uintptr_t{0});Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));fixture.SetHair(9);
    Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),prior,context));
    Put(fixture.hairModel,0x78,uintptr_t{1});Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));Check(!Equal(prior,root));
    fixture.SetHair(0);Put(fixture.hairPart,0x10,uintptr_t{0});Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));
    Put(fixture.assembly,0x58,uintptr_t{0});Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));fixture.SetHair(9);
    for(unsigned bad:{11u,99u,126u,255u,65536u,0xffffffffu}) {
        Put(fixture.avatar,0x258+16,bad);Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));fixture.SetHair(9);
    }
}
void GeneralChangeHairAfterEvaluate() {
    generalAfterEvaluateTestHook=nullptr;generalFixturesTest[0].SetHair(100);GeneralObserveTest(generalFixturesTest[0]);
}
#endif
#ifdef CHR_FACE_RENDER_STYLE_VARIANTS
#include "test_style_variants.inl"
#endif
#ifdef CHR_FACE_RENDER_EYES
#include "test_eye_sync.inl"
#endif
void RunGeneralStandaloneTests() {
    installed.store(true); generalArenaReadyTest=true;
    generalEvaluationTestHook=GeneralEvaluateTest; generalAppendTestHook=GeneralAppendTest;
#ifdef CHR_FACE_RENDER_STYLE_VARIANTS
    for(const auto& record:chr_style_variants::kRecords) {
        if(record.family==3) generalBrowStyles[record.selector]=record.meshCount?3000+record.selector:0;
        if(record.family==7) generalLashStyles[record.selector]=record.meshCount?7000+record.selector:0;
    }
    generalBrowContext=generalBrowStyles[3];generalLashContext=generalLashStyles[2];
#endif
#ifdef CHR_FACE_RENDER_EYES
    generalEyeContext=2000;generalEyeEvaluationTestHook=GeneralEyeEvaluateMock;
#endif
#ifdef CHR_FACE_RENDER_BROWS
    generalBrowEvaluationTestHook=GeneralBrowEvaluateMock;
#endif
#ifdef CHR_FACE_RENDER_LASHES
    generalLashEvaluationTestHook=GeneralLashEvaluateMock;
#endif
    Check(PrepareStandalonePool()); Check(!PrepareStandalonePool());
    Check(generalPatchNodes && standalonePoolReady.load());
    Fixture fixtures[4]; generalFixturesTest=fixtures;
#ifdef CHR_FACE_RENDER_HAIR_STYLES
    for(auto& fixture:fixtures) CheckHairSnapshot(fixture);
#endif
#ifdef CHR_FACE_RENDER_BROWS
    for(auto& fixture:fixtures) CheckBrowSnapshot(fixture);
#endif
#ifdef CHR_FACE_RENDER_LASHES
    for(auto& fixture:fixtures) CheckLashSnapshot(fixture);
#endif
    alignas(16) unsigned char editor[0x1120]{}; generalEditorTest=editor; Put(editor,0,base+0x2c52ea8);
    for(uint32_t i=0;i<4;++i) {
        Put(fixtures[i].avatar,0xaa0,i); Put(fixtures[i].avatar,0xb0,base+0x2c97788);
        Put(fixtures[i].avatar,0xd0,fixtures[i].avatar); Put(fixtures[i].avatar,0xd8,base+0xcfbca0);
        Put(editor,0xe48+i*8,fixtures[i].avatar);
    }
    originalStandaloneEditorUpdate=GeneralEditorMock; originalStandaloneEditorDestroy=GeneralDestroyMock;
    originalStandalonePreviewUpdate=GeneralPreviewMock; originalStandaloneReset=GeneralResetMock; originalStandalonePreFree=GeneralFreeMock;
    GeneralObserveTest(fixtures[0]); Check(registered.load()==0); Check(!ProcessGeneralFaceWork());
    GeneralEditorTickTest(); Check(editorVisits.load()==1);
    for(auto& fixture:fixtures) GeneralObserveTest(fixture);
    Check(registered.load()==4);
    for(auto& fixture:fixtures) GeneralDrawTest(fixture,false); // CPU completion is required.
    for(unsigned i=0;i<4;++i) Check(ProcessGeneralFaceWork());
    Check(!ProcessGeneralFaceWork()); Check(generalPublished.load()==4 && generalAppendCallsTest==4);
    for(auto& fixture:fixtures) GeneralDrawTest(fixture,true);
    auto* first=GeneralExpectedTest(fixtures[0]);Check(first && first->count==GeneralExpectedBindings);
    Check(first->bindings[0].targetByteOffset==0);
    const auto firstBytes=generalCopiedBytesTest;
    // Complete draft change beyond the old single brow selector reaches worker.
    GeneralChangeTest(fixtures[0],0x31,17); GeneralObserveTest(fixtures[0]);
    GeneralDrawTest(fixtures[0],true); Check(first->enabled.load());
    Check(GeneralExpectedTest(fixtures[0])==first);
    Check(ProcessGeneralFaceWork()); GeneralDrawTest(fixtures[0],true);
    Check(generalCopiedBytesTest.back()==17);
    Check(!memcmp(generalCopiedBytesTest.data(),firstBytes.data(),firstBytes.size()));
    const auto used=generalPatchUsed; GeneralObserveTest(fixtures[0]);
    Check(!ProcessGeneralFaceWork()); Check(generalPatchUsed==used); GeneralDrawTest(fixtures[0],true);
    // Continuous input coalesces without consuming arena space; the last complete
    // shape remains visible, and only the final settled full draft is evaluated.
    generalAutoSettleTest=false;
    auto* held=GeneralExpectedTest(fixtures[0]);
    const auto dragAppends=generalAppendCallsTest,dragEvaluations=generalEvaluations.load();
    for(unsigned i=0;i<1000;++i) {
        GeneralChangeTest(fixtures[0],0x31,uint8_t(20+i%40)); GeneralObserveTest(fixtures[0]);
        generalClockTest+=10; Check(ProcessGeneralFaceWork());
        Check(GeneralExpectedTest(fixtures[0])==held);
    }
    Check(generalAppendCallsTest==dragAppends && generalEvaluations.load()==dragEvaluations);
    generalClockTest+=GeneralDraftSettleMs-11; Check(ProcessGeneralFaceWork());
    Check(generalAppendCallsTest==dragAppends); //199ms is still too early.
    ++generalClockTest; Check(ProcessGeneralFaceWork());
    Check(generalAppendCallsTest==dragAppends+1 && generalCopiedBytesTest.back()==59);
    GeneralDrawTest(fixtures[0],true); Check(held->enabled.load()); // Deferred older shape remains immutable.
    generalAutoSettleTest=true;
    // Returning to an identical full draft reuses this generation's immutable
    // helper without CPU evaluation, allocation, new append or a new patch node.
    const auto cacheNodes=generalPatchUsed;
    const auto cacheCalls=generalAppendCallsTest;
    const auto cacheCpu=generalEvaluations.load(),cacheHits=generalReused.load();
    GeneralChangeTest(fixtures[0],0x31,17); GeneralObserveTest(fixtures[0]); Check(ProcessGeneralFaceWork());
    Check(GeneralExpectedTest(fixtures[0])==held && generalPatchUsed==cacheNodes);
    Check(generalAppendCallsTest==cacheCalls && generalEvaluations.load()==cacheCpu && generalReused.load()==cacheHits+1);
    // Equal brow/marker bytes do not make two different complete drafts equal.
    const auto otherControl=fixtures[0].avatar[0x258+0x32];
    GeneralChangeTest(fixtures[0],0x32,uint8_t(otherControl^1)); GeneralObserveTest(fixtures[0]); Check(ProcessGeneralFaceWork());
    Check(generalAppendCallsTest==cacheCalls+1 && GeneralExpectedTest(fixtures[0])!=held);
    GeneralChangeTest(fixtures[0],0x32,otherControl); GeneralObserveTest(fixtures[0]); Check(ProcessGeneralFaceWork());
    Check(generalAppendCallsTest==cacheCalls+1 && GeneralExpectedTest(fixtures[0])==held);
    // All128 control bytes are eligible; only geometry output is applied here.
    FaceDraft captured{};
    for(size_t offset=0x2c;offset<0xac;++offset) {
        const auto previous=fixtures[0].avatar[0x258+offset];
        GeneralChangeTest(fixtures[0],offset,uint8_t(previous^1));
        Check(ReadGeneralInput(reinterpret_cast<uintptr_t>(fixtures[0].avatar),captured)==InputResult::Ok);
        GeneralChangeTest(fixtures[0],offset,previous);
    }
    // Every material RGB channel must preserve the last completed geometry while queued,
    // pass a complete draft to the worker, and stay part of exact cache identity.
    for(const auto start:GeneralFaceMaterialRgbStarts) for(size_t offset=start;offset<start+3;++offset) {
        const auto previous=fixtures[0].avatar[0x258+offset];
        auto* prior=GeneralExpectedTest(fixtures[0]);
        const auto irisAppends=generalAppendCallsTest,irisReused=generalReused.load();
        GeneralChangeTest(fixtures[0],offset,uint8_t(previous^1));
        Check(ReadGeneralInput(reinterpret_cast<uintptr_t>(fixtures[0].avatar),captured)==InputResult::Ok);
        Check(captured[offset]==uint8_t(previous^1));
        GeneralObserveTest(fixtures[0]); Check(GeneralExpectedTest(fixtures[0])==prior);
        Check(ProcessGeneralFaceWork()); GeneralDrawTest(fixtures[0],true);
        Check(generalAppendCallsTest==irisAppends+1 && GeneralExpectedTest(fixtures[0])!=prior);
        GeneralChangeTest(fixtures[0],offset,previous); GeneralObserveTest(fixtures[0]);
        Check(ProcessGeneralFaceWork()); Check(GeneralExpectedTest(fixtures[0])==prior);
        Check(generalAppendCallsTest==irisAppends+1 && generalReused.load()==irisReused+1);
    }
    // Native numeric material/body groups must coexist with generated geometry
    // and remain part of complete draft freshness/cache identity.
    for(const auto offset:GeneralFaceNumericBytes) {
        const auto previous=fixtures[0].avatar[0x258+offset];auto* prior=GeneralExpectedTest(fixtures[0]);
        const auto appends=generalAppendCallsTest,reuses=generalReused.load();
        GeneralChangeTest(fixtures[0],offset,uint8_t(previous^1));
        Check(ReadGeneralInput(reinterpret_cast<uintptr_t>(fixtures[0].avatar),captured)==InputResult::Ok);
        GeneralObserveTest(fixtures[0]);Check(GeneralExpectedTest(fixtures[0])==prior);
        Check(ProcessGeneralFaceWork());GeneralDrawTest(fixtures[0],true);
        Check(generalAppendCallsTest==appends+1 && GeneralExpectedTest(fixtures[0])!=prior);
        GeneralChangeTest(fixtures[0],offset,previous);GeneralObserveTest(fixtures[0]);Check(ProcessGeneralFaceWork());
        Check(GeneralExpectedTest(fixtures[0])==prior && generalAppendCallsTest==appends+1 && generalReused.load()==reuses+1);
    }
    // A hair+iris color draft remains accepted when a face geometry control
    // changes afterward; full-draft cache must not hide either edit.
    const auto savedHair=fixtures[0].avatar[0x258+0xf6],savedIris=fixtures[0].avatar[0x258+0xde];
    const auto savedGeometry=fixtures[0].avatar[0x258+0x31];
    GeneralChangeTest(fixtures[0],0xf6,uint8_t(savedHair^0x7f));
    GeneralChangeTest(fixtures[0],0xde,uint8_t(savedIris^0x7f));
    GeneralObserveTest(fixtures[0]); Check(ProcessGeneralFaceWork()); GeneralDrawTest(fixtures[0],true);
    auto* colored=GeneralExpectedTest(fixtures[0]);
    GeneralChangeTest(fixtures[0],0x31,123); GeneralObserveTest(fixtures[0]);
    Check(GeneralExpectedTest(fixtures[0])==colored); Check(ProcessGeneralFaceWork());
    Check(generalCopiedBytesTest.back()==123 && GeneralExpectedTest(fixtures[0])!=colored);
    GeneralChangeTest(fixtures[0],0x31,savedGeometry); GeneralObserveTest(fixtures[0]); Check(ProcessGeneralFaceWork());
    Check(GeneralExpectedTest(fixtures[0])==colored);
    GeneralChangeTest(fixtures[0],0xf6,savedHair); GeneralChangeTest(fixtures[0],0xde,savedIris);
    GeneralObserveTest(fixtures[0]); Check(ProcessGeneralFaceWork()); GeneralDrawTest(fixtures[0],true);
    // Every byte outside the exact allowlist remains pinned, not merely the
    // adjacent iris size/cloud fields. Header and resource identity still apply.
    for(size_t offset=0;offset<FaceDraftBytes;++offset) {
        if(IsGeneralFaceMutableByte(offset)) continue;
#ifdef CHR_FACE_RENDER_HAIR_STYLES
        if(offset>=16 && offset<20) continue; // Dword qualification tested independently below.
#endif
#ifdef CHR_FACE_RENDER_STYLE_VARIANTS
        if((offset>=0x18 && offset<0x1c) || (offset>=0x28 && offset<0x2c)) continue;
#endif
        const auto previous=fixtures[0].avatar[0x258+offset];
        GeneralChangeTest(fixtures[0],offset,uint8_t(previous^1));
        Check(ReadGeneralInput(reinterpret_cast<uintptr_t>(fixtures[0].avatar),captured)==InputResult::Fingerprint);
        GeneralChangeTest(fixtures[0],offset,previous);
    }
    for(const auto offset:{size_t{0},size_t{4},size_t{8},size_t{0x2b},size_t{0x0c},size_t{0x0d},size_t{0x1f},size_t{0x10e},size_t{0x11a},size_t{0x11f}}) {
        const auto previous=fixtures[0].avatar[0x258+offset];
        GeneralChangeTest(fixtures[0],offset,uint8_t(previous^1));
        Check(ReadGeneralInput(reinterpret_cast<uintptr_t>(fixtures[0].avatar),captured)==InputResult::Fingerprint);
        GeneralObserveTest(fixtures[0]); GeneralDrawTest(fixtures[0],false);
        GeneralChangeTest(fixtures[0],offset,previous);
        GeneralObserveTest(fixtures[0]); Check(ProcessGeneralFaceWork()); GeneralDrawTest(fixtures[0],true);
    }
    // Changed source supersedes CPU result before any append.
    GeneralChangeTest(fixtures[0],0x31,66); GeneralObserveTest(fixtures[0]);
    const auto appends=generalAppendCallsTest; generalAfterEvaluateTestHook=GeneralEditAfterEvaluateTest;
    Check(ProcessGeneralFaceWork()); Check(generalAppendCallsTest==appends); GeneralDrawTest(fixtures[0],true);
    Check(ProcessGeneralFaceWork()); GeneralDrawTest(fixtures[0],true); Check(generalCopiedBytesTest.back()==88);
    // A later edit after append burns that immutable slice but cannot publish it.
    GeneralChangeTest(fixtures[0],0x31,67); GeneralObserveTest(fixtures[0]);
    const auto nodes=generalPatchUsed; generalAfterAppendTestHook=GeneralEditAfterAppendTest;
    Check(ProcessGeneralFaceWork()); Check(generalPatchUsed==nodes); GeneralDrawTest(fixtures[0],true);
    Check(ProcessGeneralFaceWork()); GeneralDrawTest(fixtures[0],true); Check(generalCopiedBytesTest.back()==99);
    // A prepared, enabled but unpublished node must be disabled on final rejection.
    GeneralChangeTest(fixtures[0],0x31,100); GeneralObserveTest(fixtures[0]);
    const auto beforeEditNode=generalPatchUsed; generalBeforePublishTestHook=GeneralEditBeforePublishTest;
    Check(ProcessGeneralFaceWork()); Check(generalPatchUsed==beforeEditNode+1);
    Check(!generalPatchNodes[beforeEditNode].patch.enabled.load()); GeneralDrawTest(fixtures[0],true);
    Check(ProcessGeneralFaceWork()); GeneralDrawTest(fixtures[0],true); Check(generalCopiedBytesTest.back()==101);
    GeneralChangeTest(fixtures[0],0x31,102); GeneralObserveTest(fixtures[0]);
    const auto beforeRetireNode=generalPatchUsed; generalBeforePublishTestHook=GeneralRetireBeforePublishTest;
    Check(ProcessGeneralFaceWork()); Check(generalPatchUsed==beforeRetireNode+1);
    Check(!generalPatchNodes[beforeRetireNode].patch.enabled.load()); GeneralDrawTest(fixtures[0],false);
    Check(!ProcessGeneralFaceWork()); // Retired owner's queued work is invalidated.
    GeneralObserveTest(fixtures[0]); Check(ProcessGeneralFaceWork()); GeneralDrawTest(fixtures[0],true);
    // Worker cannot undo invalidation while the original native callback runs.
    GeneralChangeTest(fixtures[0],0x31,77); GeneralObserveTest(fixtures[0]);
    generalActionTest=3; GeneralObserveTest(fixtures[0]);
    Check(ProcessGeneralFaceWork()); GeneralDrawTest(fixtures[0],true);
    // A nested callback cannot snapshot before its outer native callback returns.
    GeneralChangeTest(fixtures[0],0x31,78); GeneralObserveTest(fixtures[0]); // Old work remains pending.
    generalActionTest=4; GeneralObserveTest(fixtures[0]); GeneralDrawTest(fixtures[0],false);
    const auto nestedPublished=generalPublished.load(),nestedAppends=generalAppendCallsTest;
    Check(ProcessGeneralFaceWork()); Check(generalPublished.load()==nestedPublished);
    Check(generalAppendCallsTest==nestedAppends); GeneralDrawTest(fixtures[0],false);
    GeneralObserveTest(fixtures[0]); Check(ProcessGeneralFaceWork()); GeneralDrawTest(fixtures[0],true);
    Check(generalCopiedBytesTest.back()==199);
    // The same nested update also invalidates an evaluation already in flight.
    GeneralChangeTest(fixtures[0],0x31,79); GeneralObserveTest(fixtures[0]);
    const auto nestedCpuPublished=generalPublished.load(),nestedCpuAppends=generalAppendCallsTest;
    generalAfterEvaluateTestHook=GeneralNestedAfterEvaluateTest;
    Check(ProcessGeneralFaceWork()); Check(generalPublished.load()==nestedCpuPublished);
    Check(generalAppendCallsTest==nestedCpuAppends); GeneralDrawTest(fixtures[0],false);
    GeneralObserveTest(fixtures[0]); Check(ProcessGeneralFaceWork()); GeneralDrawTest(fixtures[0],true);
    Check(generalCopiedBytesTest.back()==199);
    // Submission uses only owned metadata and the native current aggregate.
    Put(fixtures[0].avatar,0x858,uintptr_t{1}); GeneralDrawTest(fixtures[0],true);
    Put(fixtures[0].avatar,0x858,fixtures[0].assembly);
    generalActionTest=2; GeneralObserveTest(fixtures[0]);
    Check(generalResetCallsTest==2 && generalFreeCallsTest==2);
    GeneralDrawTest(fixtures[0],false); GeneralDrawTest(fixtures[1],true);
    GeneralObserveTest(fixtures[0]); Check(ProcessGeneralFaceWork()); GeneralDrawTest(fixtures[0],true);
    // Close during computation, then reopen the same numeric addresses.
    GeneralChangeTest(fixtures[0],0x31,111); GeneralObserveTest(fixtures[0]);
    generalAfterEvaluateTestHook=GeneralCloseAfterEvaluateTest;
    Check(ProcessGeneralFaceWork()); for(auto& fixture:fixtures) GeneralDrawTest(fixture,false);
    const auto reopenedNodes=generalPatchUsed;
    const auto reopenedAppends=generalAppendCallsTest;
    GeneralEditorTickTest(); for(auto& fixture:fixtures) GeneralObserveTest(fixture);
    for(unsigned i=0;i<4;++i) Check(ProcessGeneralFaceWork());
    Check(generalPatchUsed==reopenedNodes+4 && generalAppendCallsTest==reopenedAppends+4);
    for(auto& fixture:fixtures) GeneralDrawTest(fixture,true);
    Check(!first->enabled.load());
    const auto visits=editorVisits.load(); generalActionTest=1; GeneralEditorTickTest();
    Check(editorVisits.load()==visits); for(auto& fixture:fixtures) GeneralDrawTest(fixture,false);
    GeneralEditorTickTest(); for(auto& fixture:fixtures) GeneralObserveTest(fixture);
    for(unsigned i=0;i<4;++i) Check(ProcessGeneralFaceWork());
#ifdef CHR_FACE_RENDER_BROWS
    // Independent child replacement retires the entire root bundle, even when
    // face identity and draft remain unchanged. Stale CPU work cannot append.
    auto* beforeBrowReplace=GeneralExpectedTest(fixtures[0]);
    GeneralChangeTest(fixtures[0],0x31,212);GeneralObserveTest(fixtures[0]);
    const auto beforeBrowAppend=generalAppendCallsTest;
    generalAfterEvaluateTestHook=GeneralReplaceBrowAfterEvaluate;
    Check(ProcessGeneralFaceWork());Check(generalAppendCallsTest==beforeBrowAppend);
    Check(!beforeBrowReplace->enabled.load());GeneralDrawTest(fixtures[0],false);
    Put(fixtures[0].browModel,0x70,fixtures[0].browResource);GeneralObserveTest(fixtures[0]);
    Check(ProcessGeneralFaceWork());GeneralDrawTest(fixtures[0],true);
    // Shared native resources are allowed; shared child MODEL identity across
    // two active roots is ambiguous and must never select the first draft.
    Put(fixtures[1].browPart,0x10,fixtures[0].browModel);GeneralObserveTest(fixtures[1]);
    uintptr_t ambiguousChild[]{base+0x2c93388,reinterpret_cast<uintptr_t>(fixtures[0].browResource),0};
    Check(!StandaloneSelect(fixtures[0].browModel,ambiguousChild)); // One root not completed/input-valid yet.
    Check(ProcessGeneralFaceWork());
    Check(!StandaloneSelect(fixtures[0].browModel,ambiguousChild));
    Put(fixtures[1].browPart,0x10,fixtures[1].browModel);GeneralObserveTest(fixtures[1]);Check(ProcessGeneralFaceWork());
    Check(StandaloneSelect(fixtures[0].browModel,ambiguousChild)==GeneralExpectedTest(fixtures[0]));
#endif
#ifdef CHR_FACE_RENDER_LASHES
    auto* beforeLashReplace=GeneralExpectedTest(fixtures[0]);
    GeneralChangeTest(fixtures[0],0x31,214);GeneralObserveTest(fixtures[0]);const auto beforeLashAppend=generalAppendCallsTest;
    generalAfterEvaluateTestHook=GeneralReplaceLashAfterEvaluate;
    Check(ProcessGeneralFaceWork());Check(generalAppendCallsTest==beforeLashAppend);
    Check(!beforeLashReplace->enabled.load());GeneralDrawTest(fixtures[0],false);
    Put(fixtures[0].lashModel,0x70,fixtures[0].lashResource);GeneralObserveTest(fixtures[0]);Check(ProcessGeneralFaceWork());GeneralDrawTest(fixtures[0],true);
    Put(fixtures[1].lashPart,0x10,fixtures[0].lashModel);GeneralObserveTest(fixtures[1]);
    uintptr_t ambiguousLash[]{base+0x2c93388,reinterpret_cast<uintptr_t>(fixtures[0].lashResource),0};
    Check(!StandaloneSelect(fixtures[0].lashModel,ambiguousLash));Check(ProcessGeneralFaceWork());
    Check(!StandaloneSelect(fixtures[0].lashModel,ambiguousLash));
    Put(fixtures[1].lashPart,0x10,fixtures[1].lashModel);GeneralObserveTest(fixtures[1]);Check(ProcessGeneralFaceWork());
    Check(StandaloneSelect(fixtures[0].lashModel,ambiguousLash)==GeneralExpectedTest(fixtures[0]));
#endif
#ifdef CHR_FACE_RENDER_HAIR_STYLES
    FaceDraft hairDraft{};
    for(unsigned selector=0;selector<126;++selector) {
        if(!(selector<11 || selector>=100)) continue;
        auto* previous=GeneralExpectedTest(fixtures[0]);fixtures[0].SetHair(selector);
        GeneralObserveTest(fixtures[0]);Check(ReadGeneralInput(reinterpret_cast<uintptr_t>(fixtures[0].avatar),hairDraft)==InputResult::Ok);
        if(previous) Check(!previous->enabled.load());GeneralDrawTest(fixtures[0],false);
        Check(ProcessGeneralFaceWork());GeneralDrawTest(fixtures[0],true);
        Check(GeneralExpectedTest(fixtures[0])->count==GeneralExpectedBindings);
        uintptr_t nativeHairInterface[]{base+0x2c93388,reinterpret_cast<uintptr_t>(fixtures[0].hairResource),0};
        Check(!StandaloneSelect(fixtures[0].hairModel,nativeHairInterface)); // No face helper leaks into hair.
    }
    fixtures[0].SetHair(9);GeneralObserveTest(fixtures[0]);Check(ProcessGeneralFaceWork());
    GeneralChangeTest(fixtures[0],0x31,219);GeneralObserveTest(fixtures[0]);const auto beforeHairAppend=generalAppendCallsTest;
    generalAfterEvaluateTestHook=GeneralChangeHairAfterEvaluate;Check(ProcessGeneralFaceWork());
    Check(generalAppendCallsTest==beforeHairAppend);GeneralDrawTest(fixtures[0],false);
    Check(ProcessGeneralFaceWork());GeneralDrawTest(fixtures[0],true);
    fixtures[0].SetHair(9);GeneralObserveTest(fixtures[0]);Check(ProcessGeneralFaceWork());
#endif
#ifdef CHR_FACE_RENDER_STYLE_VARIANTS
    RunStyleVariantTests(fixtures[0]);
#endif
#ifdef CHR_FACE_RENDER_EYES
    RunEyeSyncTests(fixtures[0]);
#endif
    // Capacity pressure rejects a draft without shutting down rendering or the
    // worker; resource/copy faults still take the existing terminal path.
    GeneralChangeTest(fixtures[0],0x31,221);GeneralObserveTest(fixtures[0]);
    FaceWorkItem pressure{};Check(generalFaceQueue.Acquire(pressure));
    ArenaDiagnostics full{};full.state=ArenaState::Ready;full.requestedBytes=256;full.usedBytes=256;
    Check(RejectFullGeneralArena(pressure.ticket,16,full));
    Check(!terminalDisabled.load()&&!generalFaceQueue.Disabled()&&generalFailures.load()==0);
    Check(generalCapacityRejected.load()==1);Check(!ProcessGeneralFaceWork());
    GeneralChangeTest(fixtures[0],0x31,220);GeneralObserveTest(fixtures[0]);
    Check(ProcessGeneralFaceWork());GeneralDrawTest(fixtures[0],true);
    full.state=ArenaState::Failed;Check(!RejectFullGeneralArena({},16,full));
    // Appending failure is terminal, never reuses a slice or leaves stale helpers.
    GeneralChangeTest(fixtures[0],0x31,222); GeneralObserveTest(fixtures[0]);
    generalFailAppendTest=true; Check(ProcessGeneralFaceWork());
    Check(terminalDisabled.load() && generalFailures.load()==1);
    Check(generalFailureReason.load()==GeneralFailureReason::ArenaAppend);
    GeneralWorkerFailure(GeneralFailureReason::CpuResult);
    Check(generalFailureReason.load()==GeneralFailureReason::ArenaAppend); // First cause survives cleanup.
    for(auto& fixture:fixtures) GeneralDrawTest(fixture,false);
    Check(!ProcessGeneralFaceWork());
    for(size_t i=0;i<generalPatchUsed;++i) Check(!generalPatchNodes[i].patch.enabled.load());
    Check(!memcmp(generalCopiedBytesTest.data(),firstBytes.data(),firstBytes.size()));
    std::printf("General standalone integration: full draft gates, worker publication, coalescing, stale CPU/upload, callback exclusion, immutable slices, reopen and append failure verified with mocks\n");
}
