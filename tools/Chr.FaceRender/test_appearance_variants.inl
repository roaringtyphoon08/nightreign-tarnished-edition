// Independent resource matrix and publication tests. Geometry equivalence is
// tested separately with real CPU datasets; these are native-memory mocks.
std::vector<uint8_t> ReadAppearanceTestData(const std::wstring& path,size_t limit) {
    HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);Check(file!=INVALID_HANDLE_VALUE);
    LARGE_INTEGER size{};Check(GetFileSizeEx(file,&size) && size.QuadPart>0 && uint64_t(size.QuadPart)<=limit);
    std::vector<uint8_t> data(static_cast<size_t>(size.QuadPart));DWORD count{};
    Check(ReadFile(file,data.data(),static_cast<DWORD>(data.size()),&count,nullptr) && count==data.size());Check(CloseHandle(file));return data;
}
void PrepareAppearanceTestContexts() {
    wchar_t module[32768]{};const auto count=GetModuleFileNameW(nullptr,module,32768);Check(count>0 && count<32768);
    std::wstring directory(module,count);const auto slash=directory.find_last_of(L"\\/");Check(slash!=std::wstring::npos);directory.resize(slash);
    const auto coefficients=ReadAppearanceTestData(directory+L"\\face-runtime-data.bin",1945936);
    for(const auto& record:chr_appearance::kFaces) {
        std::wstring file;for(const char* c=record.payloadFile;*c;++c) file.push_back(wchar_t(*c));
        const auto geometry=ReadAppearanceTestData(directory+L"\\faces\\"+file,2*1024*1024);
        const auto index=FaceTemplateIndex(record.selector);Check(index<18 && !generalFaceTemplates[index]);
        generalFaceTemplates[index]=FaceTemplateCpuContext::Create(record.selector,geometry.data(),geometry.size(),coefficients.data(),coefficients.size());
        Check(bool(generalFaceTemplates[index]) && generalFaceTemplates[index]->selector()==record.selector);
    }
}
FaceEvaluationStatus AppearanceEvaluateMock(std::shared_ptr<const FaceTemplateCpuContext> context,const FaceWorkItem& work,
    const FaceEvaluationEligibility& eligibility,uint32_t bodyType,size_t selectedBytes,FaceCompletedWork& output) noexcept {
    { EditorLifecycle::Guard guard(lifecycle); }
    Check(context && generalFixturesTest && work.ticket.slot<4);
    const auto& fixture=generalFixturesTest[work.ticket.slot];
    const auto selector=AppearanceSelector(work.draft.data());const auto* face=FindFaceTemplate(FaceTemplateSelector(selector));Check(face);
    const auto namingGender=Read<uint8_t>(reinterpret_cast<uintptr_t>(fixture.avatar),0x37c);Check(namingGender<=1);
    const auto expectedBodyType=namingGender?0u:1u;const auto* body=FindBodyShape(expectedBodyType,BodyShapeSelector(selector));Check(body);
    Check(bodyType==expectedBodyType && context->selector()==face->selector && selectedBytes==face->positionBytes);
    Check(context==generalFaceTemplates[FaceTemplateIndex(face->selector)]);
    Check(eligibility.bodyResource==body->narrowName && eligibility.faceResource==face->narrowName);
    return GeneralEvaluateTest({},work,eligibility,output);
}
void AppearanceExpectedBytes(Fixture& fixture) {
    const auto* face=FindFaceTemplate(FaceTemplateSelector(AppearanceSelector(fixture.avatar+0x258)));
    const auto* brow=FindStyle(3,StyleSelector(fixture.avatar+0x258,3));
    const auto* lash=FindStyle(7,StyleSelector(fixture.avatar+0x258,7));Check(face && brow && lash);
    generalExpectedAppendBytesTest=face->positionBytes+brow->positionBytes+lash->positionBytes+13856;
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
    const auto* accessory=FindStyle(5,StyleSelector(fixture.avatar+0x258,5));Check(accessory);
    generalExpectedAppendBytesTest+=accessory->positionBytes;
#endif
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
    const auto* beard=FindStyle(4,StyleSelector(fixture.avatar+0x258,4));Check(beard);
    generalExpectedAppendBytesTest+=beard->positionBytes;
#endif
}
void CheckAppearancePatch(Fixture& fixture) {
    auto* patch=GeneralExpectedTest(fixture);Check(patch && ValidatePlan(*patch));
    const auto* face=FindFaceTemplate(FaceTemplateSelector(AppearanceSelector(fixture.avatar+0x258)));
    const auto* brow=FindStyle(3,StyleSelector(fixture.avatar+0x258,3));
    const auto* lash=FindStyle(7,StyleSelector(fixture.avatar+0x258,7));Check(face && brow && lash);
    size_t expectedCount=6+brow->meshCount+lash->meshCount;
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
    const auto* accessory=FindStyle(5,StyleSelector(fixture.avatar+0x258,5));Check(accessory);
    expectedCount+=accessory->meshCount;
#endif
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
    const auto* beard=FindStyle(4,StyleSelector(fixture.avatar+0x258,4));Check(beard);expectedCount+=beard->meshCount;
#endif
    Check(patch->count==expectedCount);
    const auto target=patch->bindings[0].targetByteOffset;
    for(size_t i=0;i<4;++i) {
        const auto index=face->selectedMesh[i];const auto& contract=face->meshes[index];const auto& binding=patch->bindings[i];
        Check(binding.mesh==fixture.meshes+index*0x60 && binding.streamRecord==fixture.streams+contract.streamIndex[0]*0x40);
        Check(binding.sourceByteOffset==contract.offset[0] && binding.vertexCount==contract.vertexCount);
        Check(binding.targetByteOffset==target+face->targetOffsets[i]);
    }
    // Optional auxiliary face meshes remain native, never substituted.
    for(uint32_t m=0;m<face->meshCount;++m) {
        bool selected=false;for(const auto chosen:face->selectedMesh) selected=selected || chosen==m;
        if(!selected) for(size_t i=0;i<4;++i) Check(patch->bindings[i].mesh!=fixture.meshes+m*0x60);
    }
    const auto eyeOffset=face->positionBytes+brow->positionBytes+lash->positionBytes;
    for(size_t i=0;i<2;++i) {
        const auto& binding=patch->bindings[4+brow->meshCount+lash->meshCount+i];
        Check(binding.mesh==fixture.eyeMeshes+i*0x60 && binding.vertexCount==577);
        Check(binding.targetByteOffset==target+eyeOffset+(i?6928u:0u));
    }
    for(const auto* model:{fixture.model,fixture.browModel,fixture.lashModel,fixture.eyeModel}) {
        const auto address=reinterpret_cast<uintptr_t>(model);
        uintptr_t incoming[]{base+0x2c93388,Read<uintptr_t>(address,0x70),Read<uintptr_t>(address,0x78)};
        Check(StandaloneSelect(const_cast<unsigned char*>(model),incoming)==patch);
        incoming[2]^=1;Check(!StandaloneSelect(const_cast<unsigned char*>(model),incoming));
    }
    void* cache=reinterpret_cast<void*>(uintptr_t{123});void* renderContext[]{nullptr,&cache};
    for(size_t i=0;i<patch->count;++i) {
        const auto& b=patch->bindings[i];Descriptor source{0,b.sourceByteOffset,b.instanceIndex,0,b.streamRecord,b.mesh,nullptr};
        expectedBindOffset=b.targetByteOffset;Check(BindPosition(patch,renderContext,&source));
        source.streamIndex=1;Check(!BindPosition(patch,renderContext,&source));
    }
}
void AppearanceChangeAfterEvaluate() {
    generalAfterEvaluateTestHook=nullptr;generalFixturesTest[0].SetAppearance(1,130);GeneralObserveTest(generalFixturesTest[0]);
}
void AppearanceChangeAfterAppend() {
    generalAfterAppendTestHook=nullptr;generalFixturesTest[0].SetAppearance(0,42);GeneralObserveTest(generalFixturesTest[0]);
}
void AppearanceChangeBeforePublish() {
    generalBeforePublishTestHook=nullptr;generalFixturesTest[0].SetAppearance(1,151);GeneralObserveTest(generalFixturesTest[0]);
}
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
#include "test_cosmetic_variants.inl"
#endif
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
#include "test_beard_variants.inl"
#endif
void RunAppearanceVariantsTests() {
    installed.store(true);generalArenaReadyTest=true;generalArenaBytesTest=MappedProbeBytes;
    PrepareAppearanceTestContexts();generalTemplateEvaluationTestHook=AppearanceEvaluateMock;generalAppendTestHook=GeneralAppendTest;
    for(const auto& record:chr_style_variants::kRecords) {
        if(record.family==3) generalBrowStyles[record.selector]=record.meshCount?3000+record.selector:0;
        if(record.family==7) generalLashStyles[record.selector]=record.meshCount?7000+record.selector:0;
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
        if(record.family==5) generalAccessoryStyles[record.selector]=record.meshCount?5000+record.selector:0;
#endif
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
        if(record.family==4) generalBeardStyles[record.selector]=record.meshCount?4000+record.selector:0;
#endif
    }
    generalBrowContext=generalBrowStyles[3];generalLashContext=generalLashStyles[2];generalEyeContext=2000;
    generalBrowEvaluationTestHook=GeneralBrowEvaluateMock;generalLashEvaluationTestHook=GeneralLashEvaluateMock;
    generalEyeEvaluationTestHook=GeneralEyeEvaluateMock;
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
    generalAccessoryEvaluationTestHook=GeneralAccessoryEvaluateMock;
#endif
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
    generalBeardEvaluationTestHook=GeneralBeardEvaluateMock;
#endif
    Check(PrepareStandalonePool());Check(!PrepareStandalonePool());
    Fixture fixtures[4];generalFixturesTest=fixtures;
    alignas(16) unsigned char editor[0x1120]{};generalEditorTest=editor;Put(editor,0,base+0x2c52ea8);
    for(uint32_t i=0;i<4;++i) {
        Put(fixtures[i].avatar,0xaa0,i);Put(fixtures[i].avatar,0xb0,base+0x2c97788);
        Put(fixtures[i].avatar,0xd0,fixtures[i].avatar);Put(fixtures[i].avatar,0xd8,base+0xcfbca0);Put(editor,0xe48+i*8,fixtures[i].avatar);
    }
    originalStandaloneEditorUpdate=GeneralEditorMock;originalStandaloneEditorDestroy=GeneralDestroyMock;
    originalStandalonePreviewUpdate=GeneralPreviewMock;originalStandaloneReset=GeneralResetMock;originalStandalonePreFree=GeneralFreeMock;
    GeneralEditorTickTest();Check(bool(editorEpoch));
    unsigned pairs=0;
    for(uint32_t body=0;body<2;++body) for(uint32_t muscle=0;muscle<2;++muscle)
        for(uint32_t bone=0;bone<6;++bone) for(uint32_t age=0;age<3;++age) {
            const auto selector=100*muscle+10*bone+age;++pairs;
            for(auto& fixture:fixtures) {
                fixture.SetAppearance(body,selector);Identity identity{},again{};uintptr_t context{},second{};
                Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));
                Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),again,second) && Equal(identity,again) && context==second);
                const auto* face=FindFaceTemplate(10*bone+age);Check(face);
                // Independently tamper every stream, including optional44-byte
                // auxiliary and secondary attribute streams.
                for(uint32_t m=0;m<face->meshCount;++m) for(uint32_t s=0;s<face->meshes[m].streamCount;++s) {
                    const auto stream=face->meshes[m].streamIndex[s]*0x40;
                    const auto stride=Read<uint32_t>(reinterpret_cast<uintptr_t>(fixture.streams),stream+8);
                    Put(fixture.streams,stream+8,stride+1);Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),again,second));Put(fixture.streams,stream+8,stride);
                    const auto offset=Read<uint32_t>(reinterpret_cast<uintptr_t>(fixture.streams),stream+24);
                    Put(fixture.streams,stream+24,offset+16);Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),again,second));Put(fixture.streams,stream+24,offset);
                }
                Put(fixture.avatar,0xa9c,2u);Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),again,second));Put(fixture.avatar,0xa9c,0u);
                Put(fixture.avatar,0x37c,uint8_t{2});Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),again,second));
                Put(fixture.avatar,0x37c,uint8_t(body?1:0));Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),again,second));Put(fixture.avatar,0x37c,uint8_t(body?0:1));
                Put(fixture.avatar,0x258+0x0c,selector+1);Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),again,second));Put(fixture.avatar,0x258+0x0c,selector);
                GeneralObserveTest(fixture);AppearanceExpectedBytes(fixture);Check(ProcessGeneralFaceWork());CheckAppearancePatch(fixture);
            }
        }
    Check(pairs==72);
    auto& fixture=fixtures[0];
#ifndef CHR_FACE_RENDER_BEARD_VARIANTS
    // The verified empty beard0 is distinct from omitted baseline beard1.
    // Both TypeB transitions are ordinary full-FACE changes, never masked out.
    for(uint32_t body=0;body<2;++body) for(uint32_t selector=0;selector<2;++selector) {
        fixture.SetAppearance(body,0);fixture.SetBeard(selector);Identity root{},prior{};uintptr_t context{};
        Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));Check(root.beard.selector==selector && !root.beard.model);
        GeneralObserveTest(fixture);AppearanceExpectedBytes(fixture);Check(ProcessGeneralFaceWork());CheckAppearancePatch(fixture);
        if(selector==0) {
            fixture.SetBeard(0,true);Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),prior,context));
            Check(prior.beard.model && !Equal(root,prior));GeneralObserveTest(fixture);AppearanceExpectedBytes(fixture);Check(ProcessGeneralFaceWork());CheckAppearancePatch(fixture);
            Put(fixture.beardResource,0xa8,1u);Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));fixture.SetBeard(0,true);
            Put(fixture.beardPart,0x148,27u);Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));fixture.SetBeard(0,true);
            Put(fixture.beardModel,0x10,uintptr_t{1});Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));fixture.SetBeard(0,true);
            Put(fixture.beardModel,0x660,uintptr_t{1});Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));fixture.SetBeard(0,true);
            Put(fixture.beardModel,0x6b8,L"FG_A_3001");Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));fixture.SetBeard(0,true);
            auto* saved=GeneralExpectedTest(fixture);Check(saved);fixture.SetBeard(0);GeneralObserveTest(fixture);
            Check(!saved->enabled.load());AppearanceExpectedBytes(fixture);Check(ProcessGeneralFaceWork());CheckAppearancePatch(fixture);
        }
        fixture.SetBeard(1,true);Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));fixture.SetBeard(selector);
        for(uint32_t invalid:{2u,255u,256u,65536u,0xffffffffu}) {
            fixture.SetBeard(invalid);FaceDraft draft{};Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),root,context));
            Check(ReadGeneralInput(reinterpret_cast<uintptr_t>(fixture.avatar),draft)==InputResult::Fingerprint);
        }
        fixture.SetBeard(selector);
    }
#else
    RunBeardVariantsTests(fixture);
#endif
    fixture.SetAppearance(1,152);GeneralObserveTest(fixture);AppearanceExpectedBytes(fixture);Check(ProcessGeneralFaceWork());CheckAppearancePatch(fixture);
    // All numeric and RGB controls remain compatible on TypeB/muscular/template6.
    for(const auto offset:GeneralFaceNumericBytes) {
        GeneralChangeTest(fixture,offset,uint8_t(fixture.avatar[0x258+offset]^0xff));GeneralObserveTest(fixture);
        AppearanceExpectedBytes(fixture);Check(ProcessGeneralFaceWork());CheckAppearancePatch(fixture);
    }
    for(const auto offset:GeneralFaceMaterialRgbStarts) {
        GeneralChangeTest(fixture,offset,uint8_t(fixture.avatar[0x258+offset]^0xff));GeneralObserveTest(fixture);
        AppearanceExpectedBytes(fixture);Check(ProcessGeneralFaceWork());CheckAppearancePatch(fixture);
    }
    // Resource changes at each asynchronous boundary cannot publish old shapes.
    GeneralChangeTest(fixture,0x31,241);GeneralObserveTest(fixture);const auto priorAppends=generalAppendCallsTest;
    generalAfterEvaluateTestHook=AppearanceChangeAfterEvaluate;Check(ProcessGeneralFaceWork());Check(generalAppendCallsTest==priorAppends && !GeneralExpectedTest(fixture));
    AppearanceExpectedBytes(fixture);Check(ProcessGeneralFaceWork());CheckAppearancePatch(fixture);
    GeneralChangeTest(fixture,0x31,242);GeneralObserveTest(fixture);const auto priorNodes=generalPatchUsed;
    generalAfterAppendTestHook=AppearanceChangeAfterAppend;Check(ProcessGeneralFaceWork());Check(generalPatchUsed==priorNodes && !GeneralExpectedTest(fixture));
    AppearanceExpectedBytes(fixture);Check(ProcessGeneralFaceWork());CheckAppearancePatch(fixture);
    GeneralChangeTest(fixture,0x31,243);GeneralObserveTest(fixture);const auto unpublished=generalPatchUsed;
    generalBeforePublishTestHook=AppearanceChangeBeforePublish;Check(ProcessGeneralFaceWork());Check(generalPatchUsed==unpublished+1 && !GeneralExpectedTest(fixture));
    Check(!generalPatchNodes[unpublished].patch.enabled.load());AppearanceExpectedBytes(fixture);Check(ProcessGeneralFaceWork());CheckAppearancePatch(fixture);
    // Body resource-context changes retire face+children together, even for the
    // same mesh/binder. Appearance edits never enter native hero callbacks.
    auto* saved=GeneralExpectedTest(fixture);Put(fixture.bodyModel,0x78,uintptr_t{77});GeneralObserveTest(fixture);
    Check(!saved->enabled.load());AppearanceExpectedBytes(fixture);Check(ProcessGeneralFaceWork());CheckAppearancePatch(fixture);
    GeneralChangeTest(fixture,0x31,221);GeneralObserveTest(fixture);
    FaceWorkItem pressure{};Check(generalFaceQueue.Acquire(pressure));
    ArenaDiagnostics full{};full.state=ArenaState::Ready;full.requestedBytes=256;full.usedBytes=256;
    const auto pressureCount=generalCapacityRejected.load();
    Check(RejectFullGeneralArena(pressure.ticket,16,full));
    Check(!terminalDisabled.load()&&!generalFaceQueue.Disabled()&&generalFailures.load()==0);
    Check(generalCapacityRejected.load()==pressureCount+1);Check(!ProcessGeneralFaceWork());
    Check(GeneralExpectedTest(fixture)&&GeneralExpectedTest(fixture)->enabled.load());
    GeneralChangeTest(fixture,0x31,220);GeneralObserveTest(fixture);
    AppearanceExpectedBytes(fixture);Check(ProcessGeneralFaceWork());CheckAppearancePatch(fixture);
    full.state=ArenaState::Failed;Check(!RejectFullGeneralArena({},16,full));
    Check(StandaloneEditorDestroy(editor,0)==reinterpret_cast<void*>(uintptr_t{0xabcd}));Check(!GeneralExpectedTest(fixture));
    for(auto& item:fixtures) GeneralObserveTest(item);Check(!ProcessGeneralFaceWork());
    GeneralEditorTickTest();for(auto& item:fixtures) { GeneralObserveTest(item);AppearanceExpectedBytes(item);Check(ProcessGeneralFaceWork());CheckAppearancePatch(item); }
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
    RunCosmeticVariantsTests(fixtures);
#endif
#ifdef CHR_FACE_RENDER_THUMBNAILS
    RunThumbnailRuntimeTests();
#endif
    StandaloneDisable();Check(!GeneralExpectedTest(fixture));
    std::printf("Appearance variants:72 body/muscle/template/age resource pairs across4previews, variable layouts, nativeaux preservation, bodycontext and staleCPU/upload/publication, materials and revisit checked\n");
}
