// Eye ownership, exact stream layout and whole-appearance publication regressions.
int GeneralEyeEvaluateMock(uint64_t handle,const float* coefficients,size_t count,uint32_t type,uint8_t* out,size_t bytes) noexcept {
    { EditorLifecycle::Guard guard(lifecycle); }
    Check(handle==2000 && coefficients && count==130 && type==0 && out && bytes==13856);
    memset(out,reinterpret_cast<const uint8_t*>(coefficients)[0],bytes);return 0;
}
void CheckEyePatch(Fixture& fixture) {
    auto* patch=GeneralExpectedTest(fixture);Check(patch && ValidatePlan(*patch));
    const size_t first=patch->count-2;
    const auto* brow=FindStyle(3,StyleSelector(fixture.avatar+0x258,3));
    const auto* lash=FindStyle(7,StyleSelector(fixture.avatar+0x258,7));
    const uint32_t offset=static_cast<uint32_t>(FacePacketV1::SelectedBytes)+brow->positionBytes+lash->positionBytes;
    Check(patch->count==6+brow->meshCount+lash->meshCount);
    for(size_t i=0;i<2;++i) {
        const auto& binding=patch->bindings[first+i];
        Check(binding.mesh==fixture.eyeMeshes+i*0x60 && binding.streamRecord==fixture.eyeStreams+i*0x80);
        Check(binding.sourceByteOffset==(i?76128u:24224u) && binding.vertexCount==577);
        Check(binding.targetByteOffset==patch->bindings[0].targetByteOffset+offset+(i?6928u:0u));
    }
    const auto currentContext=Read<uintptr_t>(reinterpret_cast<uintptr_t>(fixture.eyeModel),0x78);
    uintptr_t incoming[]{base+0x2c93388,reinterpret_cast<uintptr_t>(fixture.eyeResource),currentContext};
    Check(StandaloneSelect(fixture.eyeModel,incoming)==patch);
#ifdef CHR_FACE_RENDER_EYE_SUBMISSION
    EyeSubmissionOwner eyeStamp{};
    Check(StandaloneSelect(fixture.eyeModel,incoming,&eyeStamp)==patch&&eyeStamp&&eyeStamp.domain==1);
    incoming[1]=reinterpret_cast<uintptr_t>(fixture.resource);incoming[2]=Read<uintptr_t>(reinterpret_cast<uintptr_t>(fixture.model),0x78);
    eyeStamp={};Check(StandaloneSelect(fixture.model,incoming,&eyeStamp)==patch&&!eyeStamp);
    incoming[1]=reinterpret_cast<uintptr_t>(fixture.eyeResource);incoming[2]=currentContext;
#endif
    incoming[2]=currentContext^1;Check(!StandaloneSelect(fixture.eyeModel,incoming));
}
void ChangeEyeOwnerAfterEvaluate() {
    generalAfterEvaluateTestHook=nullptr;Put(generalFixturesTest[0].eyeModel,0x78,uintptr_t{42});GeneralObserveTest(generalFixturesTest[0]);
}
void ChangeEyeOwnerAfterAppend() {
    generalAfterAppendTestHook=nullptr;Put(generalFixturesTest[0].eyeModel,0x78,uintptr_t{43});GeneralObserveTest(generalFixturesTest[0]);
}
void ChangeEyeOwnerBeforePublish() {
    generalBeforePublishTestHook=nullptr;Put(generalFixturesTest[0].eyeModel,0x78,uintptr_t{44});GeneralObserveTest(generalFixturesTest[0]);
}
void RunEyeSyncTests(Fixture& fixture) {
    Identity identity{},prior{};uintptr_t context{};
    Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));Check(identity.eye.meshCount==2 && identity.eye.selector==0);
    // Nonempty eye0 must never use the empty brow/lash exception.
    Put(fixture.assembly,0xf0,uintptr_t{0});Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));fixture.SetEyes();
    Put(fixture.eyePart,0x10,uintptr_t{0});Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));fixture.SetEyes();
    Put(fixture.eyeResource,0xa8,0u);Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));fixture.SetEyes();
    Put(fixture.eyeStreams,0x40+8,32u);Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));fixture.SetEyes();
    Put(fixture.eyeWrapper,0x28,103839u);Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));fixture.SetEyes();
    Put(fixture.eyeStreams,24,24240u);Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));fixture.SetEyes();
    Put(fixture.eyePart,0x148,26u);Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));fixture.SetEyes();
    for(uint32_t bad:{1u,255u,65536u,0xffffffffu}) {
        Put(fixture.avatar,0x258+0x14,bad);Put(fixture.avatar,0x870+0x14,bad);FaceDraft draft{};
        Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));
        Check(ReadGeneralInput(reinterpret_cast<uintptr_t>(fixture.avatar),draft)==InputResult::Fingerprint);
    }
    Put(fixture.avatar,0x258+0x14,0u);Put(fixture.avatar,0x870+0x14,0u);
    Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),prior,context));
    Put(fixture.eyeModel,0x78,uintptr_t{1});Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));Check(!Equal(identity,prior));fixture.SetEyes();
    GeneralObserveTest(fixture);Check(!ProcessGeneralFaceWork());CheckEyePatch(fixture);
    for(size_t control:{size_t{0x3f},size_t{0x40},size_t{0x41},size_t{0x42},size_t{0x96}}) for(uint8_t value:{uint8_t{0},uint8_t{255}}) {
        const bool changed=fixture.avatar[0x258+control]!=value;
        GeneralChangeTest(fixture,control,value);GeneralObserveTest(fixture);Check(ProcessGeneralFaceWork()==changed);CheckEyePatch(fixture);
    }
    GeneralChangeTest(fixture,0x3f,85);GeneralChangeTest(fixture,0x40,200);GeneralChangeTest(fixture,0x41,138);GeneralChangeTest(fixture,0x42,255);
    GeneralObserveTest(fixture);Check(ProcessGeneralFaceWork());CheckEyePatch(fixture);
    GeneralChangeTest(fixture,0x31,241);GeneralObserveTest(fixture);const auto appends=generalAppendCallsTest;
    generalAfterEvaluateTestHook=ChangeEyeOwnerAfterEvaluate;Check(ProcessGeneralFaceWork());Check(generalAppendCallsTest==appends);Check(!GeneralExpectedTest(fixture));
    Check(ProcessGeneralFaceWork());CheckEyePatch(fixture);
    GeneralChangeTest(fixture,0x31,242);GeneralObserveTest(fixture);const auto nodes=generalPatchUsed;
    generalAfterAppendTestHook=ChangeEyeOwnerAfterAppend;Check(ProcessGeneralFaceWork());Check(generalPatchUsed==nodes);Check(!GeneralExpectedTest(fixture));
    Check(ProcessGeneralFaceWork());CheckEyePatch(fixture);
    GeneralChangeTest(fixture,0x31,243);GeneralObserveTest(fixture);const auto unpublished=generalPatchUsed;
    generalBeforePublishTestHook=ChangeEyeOwnerBeforePublish;Check(ProcessGeneralFaceWork());Check(generalPatchUsed==unpublished+1);
    Check(!generalPatchNodes[unpublished].patch.enabled.load());Check(!GeneralExpectedTest(fixture));Check(ProcessGeneralFaceWork());CheckEyePatch(fixture);
    // Shared eye model across current previews cannot choose either draft, before
    // or after the second root completes. Separate models may share the resource.
    auto& second=generalFixturesTest[1];Put(second.eyePart,0x10,fixture.eyeModel);GeneralObserveTest(second);
    uintptr_t shared[]{base+0x2c93388,reinterpret_cast<uintptr_t>(fixture.eyeResource),44};
    Check(!StandaloneSelect(fixture.eyeModel,shared));Check(ProcessGeneralFaceWork());Check(!StandaloneSelect(fixture.eyeModel,shared));
    second.SetEyes();GeneralObserveTest(second);Check(ProcessGeneralFaceWork());CheckEyePatch(fixture);
    fixture.SetEyes();GeneralObserveTest(fixture);Check(ProcessGeneralFaceWork());CheckEyePatch(fixture);
    std::printf("Eye synchronization: exact live-qualified36-byte secondary streams, nonempty eye0, endpoints/reported combination, child ambiguity and stale CPU/upload/publication verified\n");
}
