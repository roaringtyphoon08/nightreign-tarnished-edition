// Accessory/decal ownership, malformed selectors and stale-publication tests.
// Actual shape arithmetic has independent real-data fixtures in the CPU tests.
int GeneralAccessoryEvaluateMock(uint64_t context,const float* coefficients,size_t count,uint32_t bodyType,
    uint8_t* output,size_t bytes) noexcept {
    { EditorLifecycle::Guard guard(lifecycle); }
    Check(count==130 && bodyType==0 && coefficients && output);
    const auto selector=static_cast<uint32_t>(context-5000);const auto* record=FindStyle(5,selector);
    Check(record && record->meshCount==1 && context==StyleContext(5,selector) && bytes==record->positionBytes);
    memset(output,*reinterpret_cast<const uint8_t*>(coefficients),bytes);return 0;
}
void CosmeticChangeAfterEvaluate() {
    generalAfterEvaluateTestHook=nullptr;generalFixturesTest[0].SetAccessory(2);GeneralObserveTest(generalFixturesTest[0]);
}
void CosmeticChangeAfterAppend() {
    generalAfterAppendTestHook=nullptr;generalFixturesTest[0].SetDecal(38);GeneralObserveTest(generalFixturesTest[0]);
}
void CosmeticChangeBeforePublish() {
    generalBeforePublishTestHook=nullptr;Put(generalFixturesTest[0].decalTexture,0x78,uintptr_t{0xabcdef});GeneralObserveTest(generalFixturesTest[0]);
}
void CheckAccessoryPatch(Fixture& fixture) {
    CheckAppearancePatch(fixture);
    const auto* record=FindStyle(5,StyleSelector(fixture.avatar+0x258,5));Check(record);
    auto* patch=GeneralExpectedTest(fixture);Check(patch);
    if(!record->meshCount) return;
    const auto* brow=FindStyle(3,StyleSelector(fixture.avatar+0x258,3));const auto* lash=FindStyle(7,StyleSelector(fixture.avatar+0x258,7));
    const auto& binding=patch->bindings[6+brow->meshCount+lash->meshCount];const auto& mesh=record->meshes[0];
    Check(binding.mesh==fixture.accessoryMesh && binding.streamRecord==fixture.accessoryStreams);
    Check(binding.sourceByteOffset==mesh.sourceOffset && binding.vertexCount==mesh.vertexCount);
    const auto* face=FindFaceTemplate(FaceTemplateSelector(AppearanceSelector(fixture.avatar+0x258)));
    Check(binding.targetByteOffset==patch->bindings[0].targetByteOffset+face->positionBytes+brow->positionBytes+lash->positionBytes+13856);
    uintptr_t incoming[]{base+0x2c93388,reinterpret_cast<uintptr_t>(fixture.accessoryResource),0};
    Check(StandaloneSelect(fixture.accessoryModel,incoming)==patch);
    incoming[2]=1;Check(!StandaloneSelect(fixture.accessoryModel,incoming));
}
void RunCosmeticVariantsTests(Fixture (&fixtures)[4]) {
    unsigned combinations=0;
    for(uint32_t body=0;body<2;++body) for(uint32_t accessory:{0u,2u,1u,10u}) {
        auto& fixture=fixtures[combinations%4];++combinations;
        fixture.SetAppearance(body,152);fixture.SetAccessory(accessory);fixture.SetDecal(0);
        for(uint32_t decal=0;decal<=38;++decal) {
            if(decal==19) continue;
            fixture.SetDecal(decal);Identity identity{};uintptr_t context{};
            Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));
            Check(identity.accessory.selector==accessory && identity.decal.selector==decal);
            GeneralObserveTest(fixture);AppearanceExpectedBytes(fixture);Check(ProcessGeneralFaceWork());CheckAccessoryPatch(fixture);
            // Color/scale edits use the native material path while geometry stays enabled.
            GeneralChangeTest(fixture,0xd1,uint8_t(decal+body));
            GeneralChangeTest(fixture,0xd5,uint8_t(decal+accessory));
            GeneralChangeTest(fixture,0xdb,uint8_t(255-decal));
            GeneralObserveTest(fixture);AppearanceExpectedBytes(fixture);Check(ProcessGeneralFaceWork());CheckAccessoryPatch(fixture);
        }
    }
    Check(combinations==8);
    auto& fixture=fixtures[0];fixture.SetAppearance(0,0);fixture.SetAccessory(10);fixture.SetDecal(1);
    Identity identity{};uintptr_t context{};
    for(uint32_t selector:{3u,11u,255u,256u,65536u,0xffffffffu}) {
        Put(fixture.avatar,0x258+0x20,selector);Put(fixture.avatar,0x870+0x20,selector);
        Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));
        FaceDraft draft{};Check(ReadGeneralInput(reinterpret_cast<uintptr_t>(fixture.avatar),draft)==InputResult::Fingerprint);
    }
    fixture.SetAccessory(10);
    for(uint32_t selector:{19u,39u,255u,256u,65536u,0xffffffffu}) {
        fixture.SetDecal(selector);Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));
        FaceDraft draft{};Check(ReadGeneralInput(reinterpret_cast<uintptr_t>(fixture.avatar),draft)==InputResult::Fingerprint);
    }
    fixture.SetDecal(1);
    Put(fixture.accessoryStreams,8,13u);Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));fixture.SetAccessory(10);
    Put(fixture.accessoryStreams,0x40+8,32u);Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));fixture.SetAccessory(10);
    Put(fixture.accessoryWrapper,0x28,70711u);Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));fixture.SetAccessory(10);
    Put(fixture.accessoryPart,0x148,28u);Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));fixture.SetAccessory(10);
    Put(fixture.accessoryModel,0x660,uintptr_t{1});Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));fixture.SetAccessory(10);
    Put(fixture.accessoryPart,0x10,fixture.eyeModel);Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));fixture.SetAccessory(10);
    Put(fixture.assembly,0x3a0,uintptr_t{0});Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));fixture.SetDecal(1);
    Put(fixture.decalTexture,0x78,uintptr_t{0});Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));fixture.SetDecal(1);
    fixture.SetAccessory(0,true);Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));
    fixture.SetAccessory(1,true);Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));fixture.SetAccessory(1);
    GeneralChangeTest(fixture,0x31,91);GeneralObserveTest(fixture);
    const auto appends=generalAppendCallsTest;generalAfterEvaluateTestHook=CosmeticChangeAfterEvaluate;
    Check(ProcessGeneralFaceWork());Check(generalAppendCallsTest==appends && !GeneralExpectedTest(fixture));
    AppearanceExpectedBytes(fixture);Check(ProcessGeneralFaceWork());CheckAccessoryPatch(fixture);
    GeneralChangeTest(fixture,0x31,92);GeneralObserveTest(fixture);
    const auto nodes=generalPatchUsed;generalAfterAppendTestHook=CosmeticChangeAfterAppend;
    Check(ProcessGeneralFaceWork());Check(generalPatchUsed==nodes && !GeneralExpectedTest(fixture));
    AppearanceExpectedBytes(fixture);Check(ProcessGeneralFaceWork());CheckAccessoryPatch(fixture);
    GeneralChangeTest(fixture,0x31,93);GeneralObserveTest(fixture);
    const auto unpublished=generalPatchUsed;generalBeforePublishTestHook=CosmeticChangeBeforePublish;
    Check(ProcessGeneralFaceWork());Check(generalPatchUsed==unpublished+1 && !GeneralExpectedTest(fixture));
    Check(!generalPatchNodes[unpublished].patch.enabled.load());
    AppearanceExpectedBytes(fixture);Check(ProcessGeneralFaceWork());CheckAccessoryPatch(fixture);
    auto* saved=GeneralExpectedTest(fixture);Check(saved);Put(fixture.assembly,0x3a0,uintptr_t{0});GeneralObserveTest(fixture);
    Check(!saved->enabled.load());fixture.SetDecal(38);GeneralObserveTest(fixture);
    AppearanceExpectedBytes(fixture);Check(ProcessGeneralFaceWork());CheckAccessoryPatch(fixture);
    std::printf("Cosmetics:4 accessories/38 decals on both bodies; shared morph bundle, native texture identities and stale CPU/upload/publication checked\n");
}
