// Original integration test: synthetic owned actor/native-update DTOs plus
// actual Store files under this fresh test output. Never calls game addresses.
WorldFixture* worldBridgeFixture=nullptr;
saveworld::AppearanceValue worldBridgeValue{};
uint32_t worldBridgeApplyCount=0,worldBridgeAppendOffset=0;
bool worldBridgeApplyFail=false;
bool presetTestFlags[512]{};
bool PresetTestRead(uintptr_t,uint32_t f,bool& ok) noexcept {ok=f>=10008000&&f<10008512;return ok&&presetTestFlags[f-10008000];}
bool PresetTestWrite(uintptr_t,uint32_t f,bool v) noexcept {if(f<10008000||f>=10008512)return false;presetTestFlags[f-10008000]=v;return true;}
bool WorldBridgeReadInputs(void* actor,WorldOwner& value) noexcept {
    if(!worldBridgeFixture||actor!=worldBridgeFixture->actor||!WorldSourceHeader(worldBridgeFixture->owner))return false;
    value=worldBridgeFixture->owner;return true;
}
bool WorldBridgeReadValue(void* actor,WorldOwner& owner,saveworld::AppearanceValue& value) noexcept {
    if(!WorldBridgeReadInputs(actor,owner))return false;value=worldBridgeValue;value.face=owner.face;value.bodyType=owner.bodyType;return saveworld::Valid(value);
}
bool WorldBridgeApply(void* actor,uint32_t body,const uint8_t* face,const char16_t* name,uint32_t units) noexcept {
    ++worldBridgeApplyCount;
    if(worldBridgeApplyFail||!worldBridgeFixture||actor!=worldBridgeFixture->actor)return false;
    auto& f=*worldBridgeFixture;uint32_t selector=0;memcpy(&selector,face+12,4);
    f.parts.SetAppearance(body,selector);
    // Model the native setter rebuilding every selected resource, including
    // a transition from the fixture's hair100/brow4 to Warrior hair9/brow3.
    auto part=[&](size_t offset){uint32_t value=0;memcpy(&value,face+offset,4);return value;};
    f.parts.SetHair(part(0x10));f.parts.SetStyle(3,part(0x18));f.parts.SetStyle(7,part(0x28));
    f.parts.SetAccessory(part(0x24));f.parts.SetDecal(part(0x20));
    memcpy(f.parts.avatar+0x258,face,288);f.Sync(body);
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
    f.parts.SetBeard(PrototypeBeardSelector(face),true);f.Sync(body);
#endif
    worldBridgeValue={};memcpy(worldBridgeValue.face.data(),face,288);worldBridgeValue.bodyType=body;
    memcpy(worldBridgeValue.name.data(),name,units*sizeof(char16_t));worldBridgeValue.nameUnits=units;return true;
}
bool WorldBridgeAppend(const void*,uint32_t bytes,ArenaSlice& slice) noexcept {
    worldBridgeAppendOffset=(worldBridgeAppendOffset+15)&~15u;
    slice={gpuWrappers[0],worldBridgeAppendOffset,bytes};worldBridgeAppendOffset+=bytes;return true;
}
void WorldBridgeSetName(const char16_t* name){worldBridgeValue.name={};worldBridgeValue.nameUnits=0;
    while(*name)worldBridgeValue.name[worldBridgeValue.nameUnits++]=*name++;}
void WorldBridgeChange(uint8_t value){auto& f=*worldBridgeFixture;f.parts.avatar[0x258+0x31]=value;f.Sync(f.owner.bodyType);}
void WorldBridgeBind(){
    Check(worldSelected!=nullptr);auto& p=*worldSelected;
    unsigned char incoming[0x18]{};Put(incoming,0,base+0x2c93388);
    Put(incoming,8,p.snapshot.geometry.resource);Put(incoming,16,p.snapshot.faceContext);
    Check(WorldSelect(reinterpret_cast<void*>(p.snapshot.geometry.model),incoming)==&p.patch);
    Put(incoming,16,p.snapshot.faceContext+1);Check(!WorldSelect(reinterpret_cast<void*>(p.snapshot.geometry.model),incoming));
    void* cache=reinterpret_cast<void*>(uintptr_t{123});void* indirect=&cache;void* context[]{nullptr,indirect};
    const auto& binding=p.patch.bindings[0];Descriptor descriptor{0,binding.sourceByteOffset,0,0,binding.streamRecord,binding.mesh,nullptr};
    expectedBindOffset=binding.targetByteOffset;Check(p.patch.vtable->position(&p.patch,context,&descriptor));Check(p.faceMask.load()==1);
    Check(p.boundMask.load()==1&&p.attemptedRoles.load()==(1u<<static_cast<unsigned>(wrld::Role::Face))&&p.selectedRoles.load()==p.attemptedRoles.load());
    // Distinguish exact qualified eye selection from returned binds of each
    // separate eye mesh; unrelated offsets cannot fabricate either bit.
    Put(incoming,8,p.snapshot.geometry.eye.resource);Put(incoming,16,p.snapshot.geometry.eye.context);
    Check(WorldSelect(reinterpret_cast<void*>(p.snapshot.geometry.eye.model),incoming)==&p.patch);
#ifdef CHR_FACE_RENDER_EYE_SUBMISSION
    EyeSubmissionOwner eyeStamp{};
    Check(WorldSelect(reinterpret_cast<void*>(p.snapshot.geometry.eye.model),incoming,&eyeStamp)==&p.patch&&eyeStamp&&eyeStamp.domain==2);
    Check(eyeStamp.generation==p.ticket.owner.epoch&&eyeStamp.binding==p.ticket.owner.bindingSerial);
    Put(incoming,8,p.snapshot.geometry.resource);Put(incoming,16,p.snapshot.faceContext);eyeStamp={};
    Check(WorldSelect(reinterpret_cast<void*>(p.snapshot.geometry.model),incoming,&eyeStamp)==&p.patch&&!eyeStamp);
    Put(incoming,8,p.snapshot.geometry.eye.resource);Put(incoming,16,p.snapshot.geometry.eye.context);
#endif
    const auto eyeRole=1u<<static_cast<unsigned>(wrld::Role::Eye);Check((p.attemptedRoles.load()&eyeRole)&&(p.selectedRoles.load()&eyeRole));
    const auto firstEye=4+p.snapshot.geometry.brow.meshCount+p.snapshot.geometry.lash.meshCount;
    for(size_t i=0;i<2;++i){const auto& eye=p.patch.bindings[firstEye+i];Descriptor eyeDescriptor{0,eye.sourceByteOffset,0,0,eye.streamRecord,eye.mesh,nullptr};
        expectedBindOffset=eye.targetByteOffset;Check(p.patch.vtable->position(&p.patch,context,&eyeDescriptor));
        Check(p.boundMask.load()==(uint64_t{1}|(((uint64_t{1}<<(i+1))-1)<<firstEye)));
        Check(p.faceMask.load()==1);
    }
    const auto before=p.boundMask.load();void* unrelated[]{binding.buffer};const uint32_t stride=12,offset=binding.targetByteOffset+4;
    expectedBindOffset=offset;WorldBindingHook(cache,0,1,unrelated,&stride,&offset);Check(p.boundMask.load()==before&&p.faceMask.load()==1);
}
void RunWorldBridgeTests(){
    const auto start=checks;
    const auto directory=std::filesystem::current_path()/"world-bridge-fixtures";
    Check(!std::filesystem::exists(directory));std::filesystem::create_directory(directory);
    const auto path=directory/"prototype.json";
    auto* store=new chr::appearance::Store(path,chr_world_config::MakeCatalog(),{"c:\\synthetic\\chr_tarnished_test.sl2","synthetic",std::nullopt});
    worldController=new saveworld::SaveController(*store,chr_world_config::SeedCharacter);Check(worldController->WorkerLoad());
    worldLifecycle=new wrld::Lifecycle;worldPayloads=new WorldPayload[WorldPatchLimit];
    installed.store(true);terminalDisabled.store(false);standalonePoolReady.store(true);generalArenaReadyTest=true;
    Put(gpuWrappers[0],0x20,uintptr_t{0x445566});Put(gpuWrappers[0],0x28,GeneralArenaBytes());
    worldReadInputsTest=WorldBridgeReadInputs;worldReadAppearanceTest=WorldBridgeReadValue;worldApplyAppearanceTest=WorldBridgeApply;worldAppendTest=WorldBridgeAppend;
    generalTemplateEvaluationTestHook=WorldFaceEvaluateMock;generalBrowEvaluationTestHook=WorldStyleEvaluateMock;
    generalLashEvaluationTestHook=WorldStyleEvaluateMock;generalEyeEvaluationTestHook=WorldStyleEvaluateMock;generalAccessoryEvaluationTestHook=WorldStyleEvaluateMock;
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
    generalBeardEvaluationTestHook=WorldStyleEvaluateMock;
#endif
    for(const auto& record:chr_style_variants::kRecords){const auto handle=record.meshCount?record.family*1000+record.selector:0;
        if(record.family==3)generalBrowStyles[record.selector]=handle;if(record.family==7)generalLashStyles[record.selector]=handle;
        if(record.family==2)generalEyeContext=handle;if(record.family==5)generalAccessoryStyles[record.selector]=handle;
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
        if(record.family==4)generalBeardStyles[record.selector]=handle;
#endif
    }
    WorldFixture f;worldBridgeFixture=&f;WorldBridgeSetName(u"Native Test");
    // A FACEv4 native starting resource may be unsupported by the importer. It
    // still owns an edit/restore transaction; never grants geometry admission.
    auto unsupported=f.owner;unsupported.face[0x10]=255;unsupported.face[0x11]=255;
    Check(WorldSourceHeader(unsupported)&&!WorldOwnerHeader(unsupported));
    unsupported.face[0]=0;Check(!WorldSourceHeader(unsupported));
    WorldAfterUpdate(f.actor);Check(worldHasSource&&worldHasGeometry&&worldOwner.actorGeneration);
    Check(ProcessWorldWork());Check(worldSelected&&worldSelected->requestId==0);Check(!std::filesystem::exists(path));
    // Native Finish already copied the new source; old request0 output must not
    // count toward this transaction. Fresh immutable request-specific work binds.
    WorldEditorOpen();Check(worldEditing&&worldOpened);WorldBridgeChange(233);WorldBridgeSetName(u"Bridge prototype");
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
    // A nonempty Reedlander beard must survive actual retained-bind ACK,
    // commit, cancellation and fresh-controller disk restoration.
    f.parts.SetBeard(3,true);f.Sync(0);
#endif
    WorldAfterUpdate(f.actor);Check(worldController->GetStatus().phase==saveworld::Phase::Editing);Check(!ProcessWorldWork());
    WorldEditorClose(2);Check(!worldEditing&&worldController->GetStatus().phase==saveworld::Phase::FinishQueued);
    Check(worldController->WorkerStep());WorldBeforeUpdate(f.actor);Check(worldHasApply&&worldBridgeApplyCount==1&&!worldSelected);
    WorldAfterUpdate(f.actor);Check(ProcessWorldWork());Check(worldSelected->requestId==worldApplying.requestId);
    WorldAfterUpdate(f.actor);Check(worldController->GetStatus().phase==saveworld::Phase::AwaitingApply);Check(!std::filesystem::exists(path));
    WorldBridgeBind();WorldAfterUpdate(f.actor);Check(worldController->GetStatus().phase==saveworld::Phase::ApplyAccepted);
    Check(worldController->WorkerStep());Check(store->Read().revision==1&&worldController->GetStatus().hasCommittedAppearance);
    const auto committed=f.owner.face;
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
    Check(PrototypeBeardSelector(committed.data())==3&&worldSelected->snapshot.geometry.beard.meshCount==2);
    unsigned char beardIncoming[0x18]{};Put(beardIncoming,0,base+0x2c93388);
    Put(beardIncoming,8,worldSelected->snapshot.geometry.beard.resource);Put(beardIncoming,16,worldSelected->snapshot.geometry.beard.context);
    Check(WorldSelect(f.parts.beardModel,beardIncoming)==&worldSelected->patch);
#endif
    // Cancel restores the separately owned commit even though UI/global data
    // contains a changed draft. It cannot increment the sidecar revision.
    WorldEditorOpen();Check(worldOpened);WorldBridgeChange(19);WorldEditorClose(3);Check(worldController->WorkerStep());
    WorldBeforeUpdate(f.actor);WorldAfterUpdate(f.actor);Check(f.owner.face==committed);Check(ProcessWorldWork());WorldBridgeBind();WorldAfterUpdate(f.actor);
    Check(worldController->GetStatus().phase==saveworld::Phase::Idle&&store->Read().revision==1);
    auto* pending=&worldSelected->patch;WorldRetire(f.actor);Check(!worldHasSource&&!worldHasGeometry&&!worldSelected);
    const auto& retained=pending->bindings[0];void* cache=reinterpret_cast<void*>(uintptr_t{123});void* indirect=&cache;void* ctx[]{nullptr,indirect};
    Descriptor descriptor{0,retained.sourceByteOffset,0,0,retained.streamRecord,retained.mesh,nullptr};expectedBindOffset=retained.targetByteOffset;
    Check(pending->vtable->position(pending,ctx,&descriptor)); // Deferred retained patch survives retirement.
    // Fresh controller proves disk restoration into a new actor with different
    // type/resource graph, not persistence through surviving process globals.
    auto* reloaded=new chr::appearance::Store(path,chr_world_config::MakeCatalog(),{"c:\\synthetic\\chr_tarnished_test.sl2","synthetic",std::nullopt});
    worldController=new saveworld::SaveController(*reloaded,chr_world_config::SeedCharacter);Check(worldController->WorkerLoad());
    WorldFixture second(1,30);worldBridgeFixture=&second;WorldBridgeSetName(u"Default");WorldAfterUpdate(second.actor);
    Check(worldController->WorkerStep());WorldBeforeUpdate(second.actor);WorldAfterUpdate(second.actor);Check(second.owner.bodyType==0&&second.owner.face==committed);
    Check(ProcessWorldWork());WorldBridgeBind();WorldAfterUpdate(second.actor);Check(worldController->GetStatus().phase==saveworld::Phase::Idle&&reloaded->Read().revision==1);
    // Preset load goes through the same fresh geometry ACK, then changes build
    // flags. No write of a preset bank into the real profile occurs in this test.
    const auto previousSlot=worldSlot,previousCurrent=chr::world::slot::Current();
    presetReadFlag=PresetTestRead;presetWriteFlag=PresetTestWrite;
    worldSlot=presetSaveIdentity=4321;chr::world::slot::gCurrent.store(4321);presetReady=presetFlagsPublished=true;presetStage=0;
    preset::Character saved{};saved.appearance=worldBridgeValue;saved.appearance.face=second.owner.face;saved.appearance.face[0x31]=77;
    saved.armor={3,5,7,9};saved.loadout={27,1,0,11,21,9};saved.stats={45,10,25,33,60,10,10,15};Check(preset::Valid(saved));presetBank[0]=saved;
    PresetWriteBits(PresetPending,1,1);PresetWriteBits(PresetSlotBits,3,0);PresetWriteBits(PresetSave,1,0);
    WorldBeforeUpdate(second.actor);Check(presetStage==3&&worldController->GetStatus().phase==saveworld::Phase::FinishQueued);
    uint16_t flagValue=0;PresetReadBits(10008128,7,flagValue);Check(flagValue==0); // Not applied before appearance proof.
    Check(worldController->WorkerStep());WorldBeforeUpdate(second.actor);WorldAfterUpdate(second.actor);Check(ProcessWorldWork());WorldBridgeBind();WorldAfterUpdate(second.actor);
    Check(worldController->WorkerStep());WorldBeforeUpdate(second.actor);Check(presetStage==0&&presetResult==1&&reloaded->Read().revision==2);
    Check(second.owner.face==saved.appearance.face);PresetReadBits(10008128,7,flagValue);Check(flagValue==45);
    PresetReadBits(10008288,11,flagValue);Check(flagValue==1); // Empty Dormant explicitly clears a previous preset.
    PresetReadBits(10008016,11,flagValue);Check(flagValue==5);PresetReadBits(10008256,11,flagValue);Check(flagValue==27);
    PresetWriteBits(PresetPending,1,1);PresetWriteBits(PresetSlotBits,3,7);PresetWriteBits(PresetSave,1,1);
    WorldBeforeUpdate(second.actor);Check(presetStage==1&&presetIndex==7&&presetRequest.stats==saved.stats&&presetRequest.armor==saved.armor);presetStage=0;
    PresetWriteBits(PresetSlotBits,3,6);PresetWriteBits(PresetSave,1,0);WorldBeforeUpdate(second.actor);WorldBeforeUpdate(second.actor);Check(presetStage==0&&presetResult==2);
    presetReady=false;presetStage=0;presetBank={};worldSlot=previousSlot;chr::world::slot::gCurrent.store(previousCurrent);
    presetReadFlag=&chr::world::flags::Read;presetWriteFlag=&chr::world::flags::Write;
    // Actor/data retirement and unsupported native role invalidate pending work.
    WorldEditorOpen();WorldBridgeChange(31);WorldEditorClose(2);Check(worldController->WorkerStep());WorldBeforeUpdate(second.actor);
    WorldRetire(second.actor);Check(!worldHasApply);Check(!worldController->TakeApply(worldOwner,worldApplying));Check(!worldHasSource);
    // New native save with no sidecar: Warrior goes through a fresh geometry
    // bind and transaction. The saved name survives, and subsequent ticks never
    // replace the committed appearance. No shared/outgoing slot is eligible.
    const auto defaultPath=directory/"new-save.json";
    auto* defaultStore=new chr::appearance::Store(defaultPath,chr_world_config::MakeCatalog(),{"c:\\synthetic\\chr_tarnished_test.sl2","synthetic",std::nullopt});
    worldController=new saveworld::SaveController(*defaultStore,chr_world_config::SeedCharacter);Check(worldController->WorkerLoad());
    worldSlot=4322;worldSlotReady=true;chr::world::slot::gCurrent.store(4323);
    WorldBridgeSetName(u"New save");WorldAfterUpdate(second.actor);
    WorldDefaultAppearanceTick(second.owner,worldBridgeValue);Check(worldController->GetStatus().phase==saveworld::Phase::Idle);
    chr::world::slot::gCurrent.store(4322);WorldBeforeUpdate(second.actor);
    Check(worldController->GetStatus().phase==saveworld::Phase::FinishQueued&&!std::filesystem::exists(defaultPath));
    Check(worldController->WorkerStep());WorldBeforeUpdate(second.actor);WorldAfterUpdate(second.actor);
    Check(second.owner.face==WorldWarriorFace&&second.owner.bodyType==0&&!std::filesystem::exists(defaultPath));
    Check(ProcessWorldWork());WorldBridgeBind();WorldAfterUpdate(second.actor);Check(worldController->WorkerStep());
    Check(defaultStore->Read().revision==1&&worldController->GetStatus().hasCommittedAppearance);
    Check(worldBridgeValue.nameUnits==8&&worldBridgeValue.name[0]==u'N');
    WorldBeforeUpdate(second.actor);Check(worldController->GetStatus().phase==saveworld::Phase::Idle&&defaultStore->Read().revision==1);
    WorldRetire(second.actor);worldSlotReady=false;worldSlot=previousSlot;chr::world::slot::gCurrent.store(previousCurrent);
    worldReadInputsTest=nullptr;worldReadAppearanceTest=nullptr;worldApplyAppearanceTest=nullptr;worldAppendTest=nullptr;worldBridgeFixture=nullptr;
    generalTemplateEvaluationTestHook=nullptr;generalBrowEvaluationTestHook=nullptr;generalLashEvaluationTestHook=nullptr;generalEyeEvaluationTestHook=nullptr;generalAccessoryEvaluationTestHook=nullptr;
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
    generalBeardEvaluationTestHook=nullptr;
#endif
    printf("PASS: %u WORLD bridge checks, actual retained position-binding ACK, cancel and fresh-controller restoration; synthetic native callbacks only\n",checks-start);
}
