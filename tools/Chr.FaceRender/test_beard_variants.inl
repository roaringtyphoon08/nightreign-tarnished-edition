// Ownership and asynchronous publication coverage for original beard assets.
// Arithmetic is independently checked against full TRI gathers in CPU tests.
int GeneralBeardEvaluateMock(uint64_t context,const float* coefficients,size_t count,uint32_t bodyType,
    uint8_t* output,size_t bytes) noexcept {
    { EditorLifecycle::Guard guard(lifecycle); }
    const auto selector=static_cast<uint32_t>(context-4000);const auto* record=FindStyle(4,selector);
    Check(record&&record->meshCount&&record->meshCount<=4&&count==130&&bodyType==0&&coefficients&&output);
    Check(context==StyleContext(4,selector)&&bytes==record->positionBytes);
    memset(output,*reinterpret_cast<const uint8_t*>(coefficients),bytes);return 0;
}
void BeardChangeAfterEvaluate(){generalAfterEvaluateTestHook=nullptr;generalFixturesTest[0].SetBeard(3,true);GeneralObserveTest(generalFixturesTest[0]);}
void BeardChangeAfterAppend(){generalAfterAppendTestHook=nullptr;generalFixturesTest[0].SetBeard(2,true);GeneralObserveTest(generalFixturesTest[0]);}
void BeardChangeBeforePublish(){generalBeforePublishTestHook=nullptr;generalFixturesTest[0].SetBeard(0,true);GeneralObserveTest(generalFixturesTest[0]);}
void CheckBeardPatch(Fixture& fixture){
    CheckAppearancePatch(fixture);auto* patch=GeneralExpectedTest(fixture);const auto* record=FindStyle(4,StyleSelector(fixture.avatar+0x258,4));Check(record);
    const auto start=patch->count-record->meshCount;const auto target=patch->bindings[0].targetByteOffset+generalExpectedAppendBytesTest-record->positionBytes;
    for(size_t i=0;i<record->meshCount;++i){const auto& binding=patch->bindings[start+i];const auto& mesh=record->meshes[i];
        Check(binding.mesh==fixture.beardMeshes+i*0x60&&binding.streamRecord==fixture.beardStreams+2*i*0x40);
        Check(binding.sourceByteOffset==mesh.sourceOffset&&binding.vertexCount==mesh.vertexCount&&binding.targetByteOffset==target+mesh.targetOffset);
    }
    if(record->meshCount){uintptr_t incoming[]{base+0x2c93388,reinterpret_cast<uintptr_t>(fixture.beardResource),0};
        Check(StandaloneSelect(fixture.beardModel,incoming)==patch);incoming[2]=1;Check(!StandaloneSelect(fixture.beardModel,incoming));}
}
void RunBeardVariantsTests(Fixture& fixture){
    Check(StylePayloadReadLimit(4)==8u*1024u*1024u&&8303264<=StylePayloadReadLimit(4));
    for(uint32_t family:{2u,3u,5u,7u})Check(StylePayloadReadLimit(family)==4u*1024u*1024u);
    Identity identity{};uintptr_t context{};
    for(uint32_t body=0;body<2;++body)for(uint32_t selector=0;selector<12;++selector){
        fixture.SetAppearance(body,body?152u:121u);fixture.SetBeard(selector,true);
        Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));Check(identity.beard.selector==selector);
        GeneralObserveTest(fixture);AppearanceExpectedBytes(fixture);Check(ProcessGeneralFaceWork());CheckBeardPatch(fixture);
        const auto* record=FindStyle(4,selector);Check(record&&identity.beard.meshCount==record->meshCount);
        for(size_t i=0;i<record->meshCount;++i)for(size_t j=0;j<2;++j){const auto at=(2*i+j)*0x40;
            for(size_t offset:{8u,12u,24u}){const auto saved=Read<uint32_t>(reinterpret_cast<uintptr_t>(fixture.beardStreams),at+offset);
                Put(fixture.beardStreams,at+offset,saved+1);Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));Put(fixture.beardStreams,at+offset,saved);}
        }
        fixture.SetBeard(selector);Check(SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context)==(selector==0));
    }
    for(uint32_t invalid:{12u,255u,256u,65536u,0xffffffffu}){fixture.SetBeard(invalid);FaceDraft draft{};
        Check(!SnapshotStandalone(reinterpret_cast<uintptr_t>(fixture.avatar),identity,context));
        Check(ReadGeneralInput(reinterpret_cast<uintptr_t>(fixture.avatar),draft)==InputResult::Fingerprint);}
    fixture.SetAppearance(0,121);fixture.SetBeard(1,true);GeneralObserveTest(fixture);AppearanceExpectedBytes(fixture);Check(ProcessGeneralFaceWork());CheckBeardPatch(fixture);
    // Truth-Seeker beard1 -> Reedlander beard3 and changes across every worker
    // boundary cannot install a bundle for the retired beard resource.
    GeneralChangeTest(fixture,0x31,241);GeneralObserveTest(fixture);const auto appends=generalAppendCallsTest;
    generalAfterEvaluateTestHook=BeardChangeAfterEvaluate;Check(ProcessGeneralFaceWork());Check(generalAppendCallsTest==appends&&!GeneralExpectedTest(fixture));
    AppearanceExpectedBytes(fixture);Check(ProcessGeneralFaceWork());CheckBeardPatch(fixture);
    GeneralChangeTest(fixture,0x31,242);GeneralObserveTest(fixture);const auto nodes=generalPatchUsed;
    generalAfterAppendTestHook=BeardChangeAfterAppend;Check(ProcessGeneralFaceWork());Check(generalPatchUsed==nodes&&!GeneralExpectedTest(fixture));
    AppearanceExpectedBytes(fixture);Check(ProcessGeneralFaceWork());CheckBeardPatch(fixture);
    GeneralChangeTest(fixture,0x31,243);GeneralObserveTest(fixture);const auto unpublished=generalPatchUsed;
    generalBeforePublishTestHook=BeardChangeBeforePublish;Check(ProcessGeneralFaceWork());Check(generalPatchUsed==unpublished+1&&!GeneralExpectedTest(fixture));
    Check(!generalPatchNodes[unpublished].patch.enabled.load());AppearanceExpectedBytes(fixture);Check(ProcessGeneralFaceWork());CheckBeardPatch(fixture);
    std::printf("Beards:all12 styles/both bodies, complete2-4mesh contracts and stale CPU/upload/publication checked\n");
}
