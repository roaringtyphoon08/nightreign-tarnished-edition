// Native contracts are mocked here; CPU equivalence has an independent harness.
void SetVariantAppendSize(Fixture& fixture) {
    const auto* brow=FindStyle(3,StyleSelector(fixture.avatar+0x258,3));
    const auto* lash=FindStyle(7,StyleSelector(fixture.avatar+0x258,7));
    Check(brow && lash);generalExpectedAppendBytesTest=static_cast<uint32_t>(FacePacketV1::SelectedBytes)+brow->positionBytes+lash->positionBytes;
#ifdef CHR_FACE_RENDER_EYES
    generalExpectedAppendBytesTest+=13856;
#endif
}
void CheckVariantPatch(Fixture& fixture) {
    auto* patch=GeneralExpectedTest(fixture);Check(patch && ValidatePlan(*patch));
    const auto* brow=FindStyle(3,StyleSelector(fixture.avatar+0x258,3));
    const auto* lash=FindStyle(7,StyleSelector(fixture.avatar+0x258,7));
    const size_t expected=4+brow->meshCount+lash->meshCount;
#ifdef CHR_FACE_RENDER_EYES
    Check(patch->count==expected+2);
#else
    Check(patch->count==expected);
#endif
    size_t binding=4;uint32_t offset=static_cast<uint32_t>(FacePacketV1::SelectedBytes);
    for(const auto* record:{brow,lash}) {
        auto* childModel=record->family==3?fixture.browModel:fixture.lashModel;
        auto* childResource=record->family==3?fixture.browResource:fixture.lashResource;
        uintptr_t childInterface[]{base+0x2c93388,reinterpret_cast<uintptr_t>(childResource),0};
        if(record->meshCount) Check(StandaloneSelect(childModel,childInterface)==patch);
        for(size_t i=0;i<record->meshCount;++i,++binding) {
            const auto& actual=patch->bindings[binding];const auto& spec=record->meshes[i];
            Check(actual.sourceByteOffset==spec.sourceOffset && actual.vertexCount==spec.vertexCount);
            Check(actual.targetByteOffset==patch->bindings[0].targetByteOffset+offset+spec.targetOffset);
            Check(actual.streamRecord==(record->family==3?fixture.browStreams:fixture.lashStreams)+i*0x80);
        }
        offset+=record->positionBytes;
    }
#ifdef CHR_FACE_RENDER_EYES
    Check(binding+2==patch->count && offset+13856==generalExpectedAppendBytesTest);
#else
    Check(binding==patch->count && offset==generalExpectedAppendBytesTest);
#endif
}
void ChangeBrowVariantAfterEvaluate() {
    generalAfterEvaluateTestHook=nullptr;generalFixturesTest[0].SetStyle(3,16);SetVariantAppendSize(generalFixturesTest[0]);GeneralObserveTest(generalFixturesTest[0]);
}
void ChangeLashVariantAfterAppend() {
    generalAfterAppendTestHook=nullptr;generalFixturesTest[0].SetStyle(7,1);SetVariantAppendSize(generalFixturesTest[0]);GeneralObserveTest(generalFixturesTest[0]);
}
void RunStyleVariantTests(Fixture& fixture) {
    Identity identity{},prior{};uintptr_t context{};FaceDraft draft{};
    for(uint32_t family:{3u,7u}) {
        const uint32_t choices=family==3?17u:4u;
        for(uint32_t selector=0;selector<choices;++selector) {
            fixture.SetStyle(family,selector);
            Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));
            const auto& child=family==3?identity.brow:identity.lash;
            const auto* record=FindStyle(family,selector);Check(child.selector==selector && child.meshCount==record->meshCount);
            Check(ReadGeneralInput(reinterpret_cast<uintptr_t>(fixture.avatar),draft)==InputResult::Ok);
            if(selector) {
                auto* streams=family==3?fixture.browStreams:fixture.lashStreams;
                auto* wrapper=family==3?fixture.browWrapper:fixture.lashWrapper;
                const auto sourceOffset=Read<uint32_t>(reinterpret_cast<uintptr_t>(streams),24);
                Put(streams,24,sourceOffset+16);Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));Put(streams,24,sourceOffset);
                const auto extent=Read<uint32_t>(reinterpret_cast<uintptr_t>(wrapper),0x28);
                Put(wrapper,0x28,extent-1);Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));Put(wrapper,0x28,extent);
                Put(streams,12,1u);Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));Put(streams,12,0u);
                Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),prior,context));
                auto* model=family==3?fixture.browModel:fixture.lashModel;
                Put(model,0x78,uintptr_t{1});Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));Check(!Equal(identity,prior));Put(model,0x78,uintptr_t{0});
            } else {
                const size_t slot=family==3?0xf8:0x100;auto* part=family==3?fixture.browPart:fixture.lashPart;
                Put(part,0x10,uintptr_t{0});Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));
                Put(fixture.assembly,slot,uintptr_t{0});Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));fixture.SetStyle(family,0);
            }
        }
        for(uint32_t invalid:{choices,255u,65536u,0xffffffffu}) {
            const size_t offset=family==3?0x18:0x28;
            Put(fixture.avatar,0x258+offset,invalid);Put(fixture.avatar,0x870+offset,invalid);
            Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));
            Check(ReadGeneralInput(reinterpret_cast<uintptr_t>(fixture.avatar),draft)==InputResult::Fingerprint);
        }
        fixture.SetStyle(family,family==3?3u:2u);
    }
    // All68 pairs, including both empty and reversed-order2016: a resource change
    // retires the whole previous shape, and only a completed matching pair draws.
    unsigned pairs=0;
    for(uint32_t brow=0;brow<17;++brow) for(uint32_t lash=0;lash<4;++lash) {
        auto* previous=GeneralExpectedTest(fixture);fixture.SetStyle(3,brow);fixture.SetStyle(7,lash);SetVariantAppendSize(fixture);
        GeneralObserveTest(fixture);if(previous) Check(!previous->enabled.load());Check(!GeneralExpectedTest(fixture));
        Check(ProcessGeneralFaceWork());CheckVariantPatch(fixture);++pairs;
        // Changed geometry and colors remain part of full-draft freshness after switching.
        GeneralChangeTest(fixture,0x31,uint8_t(30+brow));GeneralChangeTest(fixture,0xef,uint8_t(50+lash));GeneralObserveTest(fixture);
        Check(ProcessGeneralFaceWork());CheckVariantPatch(fixture);
    }
    Check(pairs==68);
    fixture.SetStyle(3,3);fixture.SetStyle(7,2);SetVariantAppendSize(fixture);GeneralObserveTest(fixture);Check(ProcessGeneralFaceWork());
    GeneralChangeTest(fixture,0x31,237);GeneralObserveTest(fixture);const auto appends=generalAppendCallsTest;
    generalAfterEvaluateTestHook=ChangeBrowVariantAfterEvaluate;Check(ProcessGeneralFaceWork());Check(generalAppendCallsTest==appends);Check(!GeneralExpectedTest(fixture));
    Check(ProcessGeneralFaceWork());CheckVariantPatch(fixture);
    GeneralChangeTest(fixture,0x31,238);GeneralObserveTest(fixture);const auto nodes=generalPatchUsed;
    generalAfterAppendTestHook=ChangeLashVariantAfterAppend;Check(ProcessGeneralFaceWork());Check(generalPatchUsed==nodes);Check(!GeneralExpectedTest(fixture));
    Check(ProcessGeneralFaceWork());CheckVariantPatch(fixture);
    fixture.SetStyle(3,3);fixture.SetStyle(7,2);SetVariantAppendSize(fixture);GeneralObserveTest(fixture);Check(ProcessGeneralFaceWork());GeneralDrawTest(fixture,true);
    std::printf("Style variants:21 source contracts,68 crossed pairs, exact empty/reversed layouts, selector refusals and stale CPU/upload retirement verified\n");
}
