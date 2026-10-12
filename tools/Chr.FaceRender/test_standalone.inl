// Original integration mocks. Included after runtime's Fixture/Draw definitions.
// All originals below are local functions; no engine address is called.
unsigned standaloneEditorCalls = 0, standaloneDestroyCalls = 0;
unsigned standalonePreviewCalls = 0, standaloneResetCalls = 0, standaloneFreeCalls = 0;
unsigned standaloneAction = 0;
Fixture* standaloneFixtures = nullptr;
void* standaloneTestEditor = nullptr;
constexpr uintptr_t StandaloneFlags = 0x1234, StandaloneContext = 0x5678;

void StandaloneSetFace(Fixture& fixture, uint8_t scalar) {
    fixture.avatar[0x258+0x30] = scalar;
    fixture.avatar[0x870+0x30] = scalar;
}
void StandaloneObserve(Fixture& fixture) {
    StandalonePreviewUpdate(fixture.avatar+0xb0,reinterpret_cast<void*>(StandaloneContext));
}
Patch* StandaloneExpected(Fixture& fixture) {
    uintptr_t incoming[]{base+0x2c93388,reinterpret_cast<uintptr_t>(fixture.resource),0};
    return StandaloneSelect(fixture.model,incoming);
}
void StandaloneDrawCheck(Fixture& fixture, bool enabled) {
    unsigned char descriptor[0x38]{};
    expectedPatch = StandaloneExpected(fixture);
    Check((expectedPatch!=nullptr)==enabled);
    const auto prior = submissionCalls;
    Draw(fixture,descriptor);
    Check(submissionCalls==prior+1);
    Check(Read<Patch*>(reinterpret_cast<uintptr_t>(descriptor),0x30)==nullptr);
}
void* StandaloneMockDestroy(void* editor,unsigned flags) {
    ++standaloneDestroyCalls; Check(editor==standaloneTestEditor && flags==0);
    // Reentering a mod lookup proves original is outside the metadata lock.
    EditorLifecycle::Guard guard(lifecycle);
    Check(!lifecycle.CurrentEditor(guard,reinterpret_cast<uintptr_t>(editor)));
    return reinterpret_cast<void*>(uintptr_t{0xabcd});
}
void StandaloneMockEditor(void* editor,float delta,void* flags) {
    ++standaloneEditorCalls;
    Check(editor==standaloneTestEditor && delta==1.5f && flags==reinterpret_cast<void*>(StandaloneFlags));
    { EditorLifecycle::Guard guard(lifecycle); }
    if (standaloneAction==1) {
        standaloneAction=0;
        Check(StandaloneEditorDestroy(editor,0)==reinterpret_cast<void*>(uintptr_t{0xabcd}));
    }
}
void StandaloneMockFree(void* avatar) {
    ++standaloneFreeCalls;
    EditorLifecycle::Guard guard(lifecycle);
    Check(!FindPreview(guard,reinterpret_cast<uintptr_t>(avatar)));
}
void StandaloneMockReset(void* avatar) {
    ++standaloneResetCalls;
    { EditorLifecycle::Guard guard(lifecycle);
      Check(!FindPreview(guard,reinterpret_cast<uintptr_t>(avatar))); }
    StandalonePreFree(avatar);
    { EditorLifecycle::Guard guard(lifecycle);
      Check(!FindPreview(guard,reinterpret_cast<uintptr_t>(avatar))); }
}
void StandaloneMockPreview(void* interfacePointer,void* context) {
    ++standalonePreviewCalls;
    Check(context==reinterpret_cast<void*>(StandaloneContext));
    const auto avatar=Read<uintptr_t>(reinterpret_cast<uintptr_t>(interfacePointer),0x20);
    { EditorLifecycle::Guard guard(lifecycle); }
    if (standaloneAction==2) {
        standaloneAction=0;
        StandaloneReset(reinterpret_cast<void*>(avatar));
    } else if (standaloneAction==3) {
        standaloneAction=0;
        StandaloneSetFace(standaloneFixtures[0],255);
        StandaloneObserve(standaloneFixtures[0]);
    } else if (standaloneAction==4) {
        standaloneAction=0;
        Check(StandaloneEditorDestroy(standaloneTestEditor,0)==reinterpret_cast<void*>(uintptr_t{0xabcd}));
    }
}
void StandalonePreparationInterleave() {
    standaloneBeforePublishTestHook=nullptr;
    StandaloneSetFace(standaloneFixtures[0],255);
    StandaloneObserve(standaloneFixtures[0]);
}
void StandaloneEditorTick() {
    StandaloneEditorUpdate(standaloneTestEditor,1.5f,reinterpret_cast<void*>(StandaloneFlags));
}
void RunStandaloneTests() {
    Check(PrepareBatch()); Check(uploads.state()==UploadState::Pending);
    installed.store(true);
    BufferDescriptor desc{96,1,0,1,0,0,0,0};
    InitialData initial{reinterpret_cast<void*>(base+0x2ff7f80),0}; void* output=nullptr;
#ifdef CHR_FACE_RENDER_MAPPED_ARENA
    mockStatus=1;
    Check(UploadHook(nullptr,&output,&desc,&initial,nullptr,nullptr,nullptr,nullptr)==1);
    Check(extraCalls==0 && mappedArena.state()==ArenaState::Pending);
    mockStatus=0; desc.bindFlags=2;
    Check(UploadHook(nullptr,&output,&desc,&initial,nullptr,nullptr,nullptr,nullptr)==0);
    Check(extraCalls==0 && mappedArena.state()==ArenaState::Pending);
    desc.bindFlags=1;
#endif
    Check(UploadHook(nullptr,&output,&desc,&initial,nullptr,nullptr,nullptr,nullptr)==0);
    Check(extraCalls==1 && uploads.state()==UploadState::Ready);
#ifdef CHR_FACE_RENDER_MAPPED_ARENA
    Check(UploadHook(nullptr,&output,&desc,&initial,nullptr,nullptr,nullptr,nullptr)==0);
    Check(extraCalls==1); // Initialization and probe are not retried.
#endif
    Check(PrepareStandalonePool());
    Check(standalonePoolReady.load());
    for(const auto& payload:retainedGenerations) Check(payload.selection!=nullptr);
    Fixture fixtures[4]; standaloneFixtures=fixtures;
    alignas(16) unsigned char editor[0x1120]{};
    standaloneTestEditor=editor;
    Put(editor,0,base+0x2c52ea8);
    for(uint32_t slot=0;slot<4;++slot) {
        auto& fixture=fixtures[slot];
        Put(fixture.avatar,0xaa0,slot);
        Put(fixture.avatar,0xb0,base+0x2c97788);
        Put(fixture.avatar,0xd0,fixture.avatar);
        Put(fixture.avatar,0xd8,base+0xcfbca0);
        Put(editor,0xe48+slot*8,fixture.avatar);
    }
    originalStandaloneEditorUpdate=StandaloneMockEditor;
    originalStandaloneEditorDestroy=StandaloneMockDestroy;
    originalStandalonePreviewUpdate=StandaloneMockPreview;
    originalStandaloneReset=StandaloneMockReset;
    originalStandalonePreFree=StandaloneMockFree;
    // No registration tool; discovery follows only the wrapped native editor call.
    Check(ChrRenderRegister(fixtures[0].avatar,0)!=0);
    StandaloneObserve(fixtures[0]); Check(registered.load()==0);
    StandaloneEditorTick(); Check(editorVisits.load()==1 && standaloneEditorCalls==1);
    for(auto& fixture:fixtures) StandaloneObserve(fixture);
    Check(registered.load()==4);
    for(auto& fixture:fixtures) StandaloneDrawCheck(fixture,true);
    auto* firstPatch=StandaloneExpected(fixtures[0]); Check(firstPatch!=nullptr);
    const auto firstIdentity=retainedGenerations[0].identity;
    for(const auto scalar:{uint8_t{0},uint8_t{255},uint8_t{118}}) {
        StandaloneSetFace(fixtures[0],scalar); StandaloneObserve(fixtures[0]);
        StandaloneDrawCheck(fixtures[0],true); Check(selectedValues[0].load()==scalar);
    }
    Check(registered.load()==4); // Input alone does not consume new retained generations.
    // Draw must never walk a cached avatar/assembly. Poison those links between
    // native snapshots while retaining the incoming submission aggregate.
    Put(fixtures[0].avatar,0x858,uintptr_t{1});
    StandaloneDrawCheck(fixtures[0],true);
    Put(fixtures[0].avatar,0x858,fixtures[0].assembly);
    uintptr_t badInterface[]{base+0x2c93388,reinterpret_cast<uintptr_t>(fixtures[0].resource),1};
    Check(StandaloneSelect(fixtures[0].model,badInterface)==nullptr);
    badInterface[0]^=1; Check(StandaloneSelect(fixtures[0].model,badInterface)==nullptr);
    unsigned char nativeDescriptor[0x38]{};
    expectedPatch=reinterpret_cast<Patch*>(uintptr_t{0x4567});
    Put(nativeDescriptor,0x30,expectedPatch);
    Draw(fixtures[0],nativeDescriptor); // Scoped override refuses an existing native helper.
    Check(Read<Patch*>(reinterpret_cast<uintptr_t>(nativeDescriptor),0x30)==expectedPatch);
    // Mismatched/faulted input makes the cached input unavailable, then recovers.
    fixtures[0].avatar[0x258+0x31]^=1;
    StandaloneObserve(fixtures[0]); StandaloneDrawCheck(fixtures[0],false);
    fixtures[0].avatar[0x870+0x31]^=1;
    StandaloneObserve(fixtures[0]); StandaloneDrawCheck(fixtures[0],false);
    fixtures[0].avatar[0x258+0x31]^=1; fixtures[0].avatar[0x870+0x31]^=1;
    StandaloneObserve(fixtures[0]); StandaloneDrawCheck(fixtures[0],true);
    Check(registered.load()==4);
    // Original update reenters reset -> pre-free. No stale admission on return.
    standaloneAction=2;
    const auto beforeCalls=standalonePreviewCalls;
    StandaloneObserve(fixtures[0]);
    Check(standalonePreviewCalls==beforeCalls+1 && standaloneResetCalls==1 && standaloneFreeCalls==1);
    StandaloneDrawCheck(fixtures[0],false); StandaloneDrawCheck(fixtures[1],true);
    Check(!firstPatch->enabled.load());
    Check(Equal(firstIdentity,retainedGenerations[0].identity));
    Put(fixtures[0].avatar,0xa9c,uint32_t{1});
    StandaloneObserve(fixtures[0]); StandaloneDrawCheck(fixtures[0],false);
    Put(fixtures[0].avatar,0xa9c,uint32_t{0});
    StandaloneObserve(fixtures[0]); StandaloneDrawCheck(fixtures[0],true);
    Check(StandaloneExpected(fixtures[0])!=firstPatch);
    // A newer recursive preview callback wins over the old callback completion.
    StandaloneSetFace(fixtures[0],0); standaloneAction=3;
    StandaloneObserve(fixtures[0]); StandaloneDrawCheck(fixtures[0],true);
    Check(selectedValues[0].load()==255);
    // Newer input during preparation must not be overwritten by the preparing
    // callback's older scalar. Invalid until the next successful native update.
    StandaloneReset(fixtures[0].avatar); StandaloneSetFace(fixtures[0],0);
    standaloneBeforePublishTestHook=StandalonePreparationInterleave;
    StandaloneObserve(fixtures[0]); Check(standaloneBeforePublishTestHook==nullptr);
    StandaloneDrawCheck(fixtures[0],false);
    StandaloneObserve(fixtures[0]); StandaloneDrawCheck(fixtures[0],true);
    Check(selectedValues[0].load()==255);
    // Native overrides and unsupported body type retire the old generation.
    auto* previous=StandaloneExpected(fixtures[0]);
    Put(fixtures[0].model,0x660,uintptr_t{1});
    StandaloneObserve(fixtures[0]); StandaloneDrawCheck(fixtures[0],false);
    Check(!previous->enabled.load());
    Put(fixtures[0].model,0x660,uintptr_t{0});
    Put(fixtures[0].bodyModel,0x6b8,L"fc_f_0000");
    StandaloneObserve(fixtures[0]); StandaloneDrawCheck(fixtures[0],false);
    Put(fixtures[0].bodyModel,0x6b8,L"fc_m_0000");
    StandaloneObserve(fixtures[0]); StandaloneDrawCheck(fixtures[0],true);
    // Teardown inside an old update must invalidate its completion stamp.
    const auto visits=editorVisits.load(); standaloneAction=1;
    StandaloneEditorTick();
    Check(editorVisits.load()==visits);
    for(auto& fixture:fixtures) StandaloneDrawCheck(fixture,false);
    StandaloneEditorTick(); Check(editorVisits.load()==visits+1);
    for(auto& fixture:fixtures) StandaloneObserve(fixture);
    for(auto& fixture:fixtures) StandaloneDrawCheck(fixture,true);
    // Same-address reopen is a new epoch; a previous preview completion loses.
    standaloneAction=4; StandaloneObserve(fixtures[0]);
    for(auto& fixture:fixtures) StandaloneDrawCheck(fixture,false);
    StandaloneEditorTick();
    for(auto& fixture:fixtures) StandaloneObserve(fixture);
    for(auto& fixture:fixtures) StandaloneDrawCheck(fixture,true);
    Check(!firstPatch->enabled.load());
    // Exhaustion retires every currently published helper, including other slots.
    bool exhausted=false;
    for(unsigned attempt=0;attempt<40 && !exhausted;++attempt) {
        StandaloneReset(fixtures[0].avatar); StandaloneObserve(fixtures[0]);
        EditorLifecycle::Guard guard(lifecycle); exhausted=lifecycle.Disabled(guard);
    }
    Check(exhausted);
    for(auto& fixture:fixtures) StandaloneDrawCheck(fixture,false);
    for(const auto& payload:retainedGenerations) {
        Check(payload.prepared.load());
        Check(payload.selection->Select(0,PaletteKey(payload.identity,static_cast<size_t>(&payload-retainedGenerations)),118,true)==nullptr);
    }
    { EditorLifecycle::Guard guard(lifecycle); Check(lifecycle.UsedGenerations(guard)==32); }
    ChrRenderDisable();
    Check(terminalDisabled.load());
    for(auto& fixture:fixtures) StandaloneDrawCheck(fixture,false);
    std::printf("Standalone integration: repeated discovery, reentrant reset/free/destruction, stale update/preparation, input guards, retained helpers, draw isolation, bounded exhaustion verified with mocks\n");
}
