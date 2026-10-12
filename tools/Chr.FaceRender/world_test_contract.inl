#ifdef CHR_FACE_RENDER_WORLD_EYE_TRANSFORM
// WORLD bundles append zeroed world-space eye slots after the thumbnail-equivalent positions.
inline bool WorldBundleMatches(const std::vector<uint8_t>& actual,const std::vector<uint8_t>& accepted){
    return actual.size()>=accepted.size()&&std::equal(accepted.begin(),accepted.end(),actual.begin())&&
        std::all_of(actual.begin()+static_cast<std::ptrdiff_t>(accepted.size()),actual.end(),[](uint8_t value){return value==0;});}
inline bool WorldBundleSize(const std::vector<uint8_t>& actual,size_t positions){return actual.size()==WorldEyeLayout(*FindStyle(2,0),positions).total;}
#else
inline bool WorldBundleMatches(const std::vector<uint8_t>& actual,const std::vector<uint8_t>& accepted){return actual==accepted;}
inline bool WorldBundleSize(const std::vector<uint8_t>& actual,size_t positions){return actual.size()==positions;}
#endif
// Original WORLD-native metadata mocks. Reuse existing accepted registry fixture
// construction, with a separate real-player layout and owned data, not avatar258.
struct WorldFixture {
    Fixture parts;
    alignas(16) unsigned char actor[0x700]{},data[0x800]{},equipment[0x140]{},loader[0x40]{};
    WorldOwner owner{};
    WorldFixture(uint32_t bodyType=0,uint32_t selector=30) {
        parts.SetAppearance(bodyType,selector);parts.SetStyle(3,4);parts.SetStyle(7,2);parts.SetHair(100);
        parts.SetAccessory(0);parts.SetBeard(0,true);parts.SetDecal(0);Sync(bodyType);
    }
    void Sync(uint32_t bodyType) {
        owner={};owner.actor=owner.localActor=reinterpret_cast<uintptr_t>(actor);owner.data=owner.currentData=reinterpret_cast<uintptr_t>(data);
        owner.assembly=reinterpret_cast<uintptr_t>(parts.assembly);owner.equipment=reinterpret_cast<uintptr_t>(equipment);
        owner.loader=reinterpret_cast<uintptr_t>(loader);owner.parentModel=0x888;
        owner.heroId=11;owner.presetId=51000;owner.bodyType=bodyType;owner.nativeGender=bodyType?0u:1u;
        owner.exactPlayerIns=owner.stable=owner.committedSource=true;memcpy(owner.face.data(),parts.avatar+0x258,owner.face.size());
        Put(actor,0,base+0x2c307f8);Put(actor,0x5a0,data);Put(actor,0x670,equipment);Put(actor,0x678,loader);
        Put(actor,0x680,parts.assembly);Put(actor,0x58,owner.parentModel);
        Put(data,0xbe,static_cast<uint8_t>(owner.nativeGender));Put(data,0xc7,uint8_t{11});Put(data,0xe8,51000u);
        memcpy(data+0x590,owner.face.data(),owner.face.size());
    }
};
WorldFixture* worldMutationFixtureTest=nullptr;
void WorldMutateFaceContextTest(){worldAfterFirstSnapshotTestHook=nullptr;Put(worldMutationFixtureTest->parts.model,0x78,uintptr_t{123});}
void WorldMutateSourceOffsetTest(){worldAfterFirstSnapshotTestHook=nullptr;Put(worldMutationFixtureTest->parts.streams,24,123u);}
void WorldMutateCommittedFaceTest(){worldAfterFirstSnapshotTestHook=nullptr;worldMutationFixtureTest->data[0x590+0x31]^=1;}
void RunWorldSnapshotContractTests() {
    // The historical105 census uses A/selector30, HR100/brow4/lash2/eye0;
    // these mocks recreate its exact registry stream layouts, not old pointers.
    WorldFixture fixture;WorldSnapshot snapshot{};
    Check(SnapshotWorld(fixture.owner,snapshot));Check(snapshot.geometry.avatar==0&&snapshot.geometry.id==0&&snapshot.geometry.slot==0);
    Check(snapshot.geometry.appearanceSelector==30&&snapshot.geometry.resourceMeshCount==5);
    Check(snapshot.geometry.brow.selector==4&&snapshot.geometry.lash.selector==2&&snapshot.geometry.eye.selector==0);
    Check(snapshot.geometry.beard.selector==0&&snapshot.geometry.accessory.meshCount==0);Check(chr::render::world::Qualified(snapshot.lifecycle));
    Check(snapshot.lifecycle.actor==fixture.owner.actor&&snapshot.lifecycle.face==fixture.owner.face);
    const auto before=fixture.owner;WorldSnapshot sentinel{};sentinel.owner.actor=123;
    for(unsigned i=0;i<9;++i){auto invalid=before;switch(i){case 0:invalid.editorActive=true;break;case 1:invalid.committedSource=false;break;
        case 2:invalid.exactPlayerIns=false;break;case 3:invalid.stable=false;break;case 4:invalid.localActor++;break;
        case 5:invalid.currentData++;break;case 6:invalid.heroId=0;break;case 7:invalid.presetId=0;break;default:invalid.bodyType=1;}
        Check(!SnapshotWorld(invalid,sentinel));Check(sentinel.owner.actor==123);
    }
    for(auto field:{0x5a0u,0x670u,0x678u,0x680u,0x58u}){const auto value=Read<uintptr_t>(before.actor,field);
        Put(fixture.actor,field,uintptr_t{0});Check(!SnapshotWorld(before,sentinel));Put(fixture.actor,field,value);Check(sentinel.owner.actor==123);
    }
    Put(fixture.actor,0,base+0x2c98210);Check(!SnapshotWorld(before,sentinel));Put(fixture.actor,0,base+0x2c307f8);
    fixture.data[0x590+0x31]^=1;Check(!SnapshotWorld(before,sentinel));fixture.data[0x590+0x31]^=1;
    // ASCII-only leaf folding handles the lowercase world FC name, without
    // matching different digits, prefixes, lengths, terminators or Unicode.
    wchar_t name[10]{};memcpy(name,FindBodyShape(0,0)->name,sizeof(name));
    for(size_t i=0;i<9;++i)if(name[i]>=L'A'&&name[i]<=L'Z')name[i]=wchar_t(name[i]+32);
    Put(fixture.parts.bodyModel,0x6b8,name);Check(SnapshotWorld(before,snapshot));
    for(auto value:{L'x',wchar_t(0x212a),wchar_t(0xff26)}){const auto saved=name[0];name[0]=value;Check(!SnapshotWorld(before,sentinel));name[0]=saved;}
    name[9]=L'x';Check(!SnapshotWorld(before,sentinel));name[9]=0;
    Put(fixture.parts.bodyModel,0x6c8,uint64_t{8});Check(!SnapshotWorld(before,sentinel));Put(fixture.parts.bodyModel,0x6c8,uint64_t{9});
    // CPU model exclusions apply to face and attachments, not cloth/hair.
    unsigned char* models[]{fixture.parts.model,fixture.parts.browModel,fixture.parts.lashModel,fixture.parts.eyeModel,fixture.parts.accessoryModel};
    unsigned char* resources[]{fixture.parts.resource,fixture.parts.browResource,fixture.parts.lashResource,fixture.parts.eyeResource,fixture.parts.accessoryResource};
    for(size_t i=0;i<5;++i){for(auto offset:{0x10u,0x660u}){Put(models[i],offset,uintptr_t{1});Check(!SnapshotWorld(before,sentinel));Put(models[i],offset,uintptr_t{0});}
        Put(models[i],0x6a2,uint8_t{1});Check(!SnapshotWorld(before,sentinel));Put(models[i],0x6a2,uint8_t{0});
        Put(resources[i],0x328,uint8_t{1});Check(!SnapshotWorld(before,sentinel));Put(resources[i],0x328,uint8_t{0});
    }
    unsigned char* streams[]{fixture.parts.streams,fixture.parts.browStreams,fixture.parts.lashStreams,fixture.parts.eyeStreams};
    unsigned char* wrappers[]{fixture.parts.wrapper,fixture.parts.browWrapper,fixture.parts.lashWrapper,fixture.parts.eyeWrapper};
    for(size_t i=0;i<4;++i){for(auto offset:{8u,12u,24u}){const auto value=Read<uint32_t>(reinterpret_cast<uintptr_t>(streams[i]),offset);
        Put(streams[i],offset,value+1);Check(!SnapshotWorld(before,sentinel));Put(streams[i],offset,value);}
        const auto capacity=Read<uint32_t>(reinterpret_cast<uintptr_t>(wrappers[i]),0x28);Put(wrappers[i],0x28,capacity+16);
        Check(!SnapshotWorld(before,sentinel));Put(wrappers[i],0x28,capacity);
        const auto gpu=Read<uintptr_t>(reinterpret_cast<uintptr_t>(wrappers[i]),0x20);Put(wrappers[i],0x20,uintptr_t{0});
        Check(!SnapshotWorld(before,sentinel));Put(wrappers[i],0x20,gpu);
    }
    worldMutationFixtureTest=&fixture;
    worldAfterFirstSnapshotTestHook=WorldMutateFaceContextTest;Check(!SnapshotWorld(before,sentinel));Put(fixture.parts.model,0x78,uintptr_t{0});
    worldAfterFirstSnapshotTestHook=WorldMutateSourceOffsetTest;Check(!SnapshotWorld(before,sentinel));
    Put(fixture.parts.streams,24,FindFaceTemplate(30)->meshes[0].offset[0]);
    worldAfterFirstSnapshotTestHook=WorldMutateCommittedFaceTest;Check(!SnapshotWorld(before,sentinel));fixture.data[0x590+0x31]^=1;
    Check(sentinel.owner.actor==123);Check(SnapshotWorld(before,snapshot));worldMutationFixtureTest=nullptr;
    // Both bodies, all18 face templates and both musculatures qualify only with
    // their own loaded body/face resource names and complete source streams.
    for(uint32_t body=0;body<2;++body)for(uint32_t muscle=0;muscle<2;++muscle)for(const auto& face:chr_appearance::kFaces){
        WorldFixture variant(body,muscle*100+face.selector);WorldSnapshot value{};Check(SnapshotWorld(variant.owner,value));
        Check(value.geometry.bodyType==body&&value.geometry.resourceMeshCount==face.meshCount);
        const auto* expected=FindBodyShape(body,muscle*100+face.selector%10);Check(expected);
        Check(WorldResourceName(value.geometry.bodyModel,expected->name));
    }
    for(const auto& style:chr_style_variants::kRecords){
        WorldFixture variant;
        if(style.family==3||style.family==7)variant.parts.SetStyle(style.family,style.selector);
        else if(style.family==5)variant.parts.SetAccessory(style.selector);
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
        else if(style.family==4)variant.parts.SetBeard(style.selector,true);
#endif
        variant.Sync(0);WorldSnapshot value{};Check(SnapshotWorld(variant.owner,value));
        const auto& selected=style.family==3?value.geometry.brow:style.family==7?value.geometry.lash:style.family==2?value.geometry.eye:
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
            style.family==4?value.geometry.beard:
#endif
            value.geometry.accessory;
        Check(selected.selector==style.selector&&selected.meshCount==style.meshCount);
    }
    // Zero-mesh native models and genuinely absent empty slots are accepted;
    // nonempty loaded geometry cannot disappear behind an empty classification.
    fixture.parts.SetStyle(3,0);fixture.parts.SetStyle(7,0);fixture.parts.SetHair(0);fixture.Sync(0);
    Check(SnapshotWorld(fixture.owner,snapshot));Put(fixture.parts.assembly,0xf8,static_cast<void*>(nullptr));
    Put(fixture.parts.assembly,0x100,static_cast<void*>(nullptr));Put(fixture.parts.assembly,0x58,static_cast<void*>(nullptr));
    Put(fixture.parts.assembly,0x108,static_cast<void*>(nullptr));Put(fixture.parts.assembly,0x110,static_cast<void*>(nullptr));
    Check(SnapshotWorld(fixture.owner,snapshot));Check(!snapshot.lifecycle.bindings[2].model&&!snapshot.lifecycle.bindings[3].model);
    fixture.parts.SetStyle(3,4);fixture.Sync(0);Put(fixture.parts.assembly,0xf8,static_cast<void*>(nullptr));Check(!SnapshotWorld(fixture.owner,sentinel));
}
uint32_t worldMockFaceCallsTest=0,worldMockStyleCallsTest=0,worldMockRefuseFamilyTest=0;
uint8_t WorldPositionByte(size_t index,uint32_t tag) noexcept{return static_cast<uint8_t>((index*17+tag*11)%251);}
FaceEvaluationStatus WorldFaceEvaluateMock(std::shared_ptr<const FaceTemplateCpuContext> context,const FaceWorkItem& work,
    const FaceEvaluationEligibility& eligibility,uint32_t bodyType,size_t selectedBytes,FaceCompletedWork& output) noexcept {
    ++worldMockFaceCallsTest;Check(context&&context->selector()==FaceTemplateSelector(AppearanceSelector(work.draft.data())));
    Check(work.ticket.slot==0&&work.ticket.attemptSerial&&work.ticket.owner.previewRevision==1);
    const auto* body=FindBodyShape(bodyType,BodyShapeSelector(AppearanceSelector(work.draft.data())));Check(body);
    Check(eligibility.bodyResource==body->narrowName&&eligibility.verifiedAppearanceVariants&&eligibility.verifiedStyleVariants);
    FaceResultBytes result(FaceTemplatePacketV1::SelectedPositions+selectedBytes);std::array<float,130> coefficients{};
    for(size_t i=0;i<coefficients.size();++i)coefficients[i]=static_cast<float>(i)/128;
    memcpy(result.data(),coefficients.data(),sizeof(coefficients));
    for(size_t i=0;i<selectedBytes;++i)result[FaceTemplatePacketV1::SelectedPositions+i]=WorldPositionByte(i,0);
    output={work.ticket,std::make_shared<const FaceResultBytes>(std::move(result))};return FaceEvaluationStatus::Success;
}
int WorldStyleEvaluateMock(uint64_t handle,const float* coefficients,size_t count,uint32_t bodyType,uint8_t* output,size_t bytes) noexcept {
    const auto family=static_cast<uint32_t>(handle/1000),selector=static_cast<uint32_t>(handle%1000);
    const auto* record=FindStyle(family,selector);Check(record&&record->meshCount&&record->positionBytes==bytes&&count==130&&bodyType==0);
    for(size_t i=0;i<count;++i)Check(coefficients[i]==static_cast<float>(i)/128);
    ++worldMockStyleCallsTest;if(family==worldMockRefuseFamilyTest)return 1;
    for(size_t i=0;i<bytes;++i)output[i]=WorldPositionByte(i,family*100+selector);return 0;
}
void RunWorldCpuContractTests() {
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
    WorldFixture fixture;fixture.parts.SetAccessory(2);fixture.Sync(0);WorldSnapshot snapshot{};Check(SnapshotWorld(fixture.owner,snapshot));
    chr::render::world::Lifecycle life;chr::render::world::OwnerTicket owner{};chr::render::world::Work work{};
    Check(life.Observe(snapshot.lifecycle,owner));Check(life.Acquire(work));std::vector<uint8_t> result{3,4,5};
    Check(EvaluateWorldBundle(snapshot,work.ticket,result));Check(worldMockFaceCallsTest==1&&worldMockStyleCallsTest==4);
    const auto* face=FindFaceTemplate(30);size_t start=0;
    for(size_t i=0;i<face->positionBytes;++i)Check(result[start+i]==WorldPositionByte(i,0));start+=face->positionBytes;
    for(const auto pair:{std::array<uint32_t,2>{3,4},{7,2},{2,0},{5,2}}){const auto* record=FindStyle(pair[0],pair[1]);
        for(size_t i=0;i<record->positionBytes;++i)Check(result[start+i]==WorldPositionByte(i,pair[0]*100+pair[1]));start+=record->positionBytes;
    }
#ifdef CHR_FACE_RENDER_WORLD_EYE_TRANSFORM
    {const auto layout=WorldEyeLayout(*FindStyle(2,0),start);Check(layout.total==result.size()&&layout.ringBase>=start&&layout.ringBase%16==0);
     for(size_t i=start;i<result.size();++i)Check(result[i]==0);} // reserved world-space slots start zeroed
#else
    Check(start==result.size());
#endif
    const auto saved=result;
    worldMockRefuseFamilyTest=5;Check(!EvaluateWorldBundle(snapshot,work.ticket,result));Check(result==saved);worldMockRefuseFamilyTest=0;
    auto invalid=snapshot;invalid.owner.editorActive=true;Check(!EvaluateWorldBundle(invalid,work.ticket,result));Check(result==saved);
    for(unsigned i=0;i<7;++i){invalid=snapshot;switch(i){case 0:invalid.geometry.brow.selector++;break;case 1:invalid.geometry.bodySelector++;break;
        case 2:invalid.geometry.meshes[0].streams[0].offset++;break;case 3:invalid.lifecycle.bindings[1].context++;break;
        case 4:invalid.owner.face[0x31]++;break;case 5:invalid.geometry.avatar=fixture.owner.actor;break;default:invalid.geometry.eye.meshes[0].streams[0].record++;}
        Check(!EvaluateWorldBundle(invalid,work.ticket,result));Check(result==saved);
    }
    Check(!EvaluateWorldBundle(snapshot,{},result));Check(result==saved);
    auto wrapper=gpuWrappers[0];Put(wrapper,0x20,uintptr_t{0x445566});Put(wrapper,0x28,GeneralArenaBytes());
    ArenaSlice slice{wrapper,4096,static_cast<uint32_t>(result.size())};Patch patch{PatchRetention::ProcessRetainedThumbnail};
    Check(BuildWorldPatch(snapshot,slice,patch));Check(ValidatePlan(patch)&&patch.count==10&&!patch.enabled.load());
    for(size_t i=0;i<4;++i){const auto index=face->selectedMesh[i];const auto& source=face->meshes[index];
        Check(patch.bindings[i].mesh==fixture.parts.meshes+index*0x60);Check(patch.bindings[i].streamRecord==fixture.parts.streams+source.streamIndex[0]*0x40);
        Check(patch.bindings[i].vertexCount==source.vertexCount&&patch.bindings[i].sourceByteOffset==source.offset[0]);
        Check(patch.bindings[i].targetByteOffset==slice.byteOffset+face->targetOffsets[i]);
    }
    Check(life.Publish(work.ticket,&patch)==chr::render::world::PublishResult::Accepted);Check(Enable(patch));
    void* cache=reinterpret_cast<void*>(uintptr_t{123});void* indirect=&cache;void* context[]{nullptr,indirect};
    for(size_t i=0;i<patch.count;++i){const auto& binding=patch.bindings[i];Descriptor descriptor{0,binding.sourceByteOffset,0,0,binding.streamRecord,binding.mesh,nullptr};
        expectedBindOffset=binding.targetByteOffset;Check(BindPosition(&patch,context,&descriptor));descriptor.streamIndex=1;Check(!BindPosition(&patch,context,&descriptor));
    }
    Check(life.Retire(owner));Check(!life.Select(work.ticket,snapshot.lifecycle,chr::render::world::Role::Face,snapshot.geometry.model,snapshot.geometry.resource,snapshot.faceContext));
    const auto& retained=patch.bindings[0];Descriptor pending{0,retained.sourceByteOffset,0,0,retained.streamRecord,retained.mesh,nullptr};
    expectedBindOffset=retained.targetByteOffset;Check(BindPosition(&patch,context,&pending)); // Borrowed immutable helper remains valid.
    Patch refused;refused.count=1;refused.bindings[0].targetByteOffset=999;
    for(unsigned i=0;i<4;++i){auto bad=slice;switch(i){case 0:bad.wrapper=nullptr;break;case 1:bad.byteOffset++;break;case 2:bad.byteCount--;break;default:bad.byteOffset=GeneralArenaBytes()-16;}
        Check(!BuildWorldPatch(snapshot,bad,refused));Check(refused.count==1&&refused.bindings[0].targetByteOffset==999);
    }
    Check(!BuildWorldPatch(snapshot,slice,patch)); // No rewriting enabled immutable helpers.
    generalTemplateEvaluationTestHook=nullptr;generalBrowEvaluationTestHook=nullptr;generalLashEvaluationTestHook=nullptr;
    generalEyeEvaluationTestHook=nullptr;generalAccessoryEvaluationTestHook=nullptr;
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
    generalBeardEvaluationTestHook=nullptr;
#endif
}
#ifdef CHR_FACE_RENDER_WORLD_STYLE_DATA_DIR
void RunWorldRealCpuParityTests() {
    // Exact same immutable contexts and full130 coefficients as the accepted
    // evaluator, while independent WORLD tickets retain publication authority.
    std::vector<uint64_t> handles;
    for(const auto& record:chr_style_variants::kRecords){if(!record.meshCount)continue;
        std::wstring file=CHR_FACE_RENDER_WORLD_STYLE_DATA_DIR;file+=L"/";for(const char* p=record.payloadFile;*p;++p)file+=wchar_t(*p);
        const auto data=ReadAppearanceTestData(file,8*1024*1024);uint64_t handle=0;
        Check(ChrFaceGenStyleCreateV1(ChrFaceGenStyleSchemaV1,record.family,record.selector,data.data(),data.size(),&handle)==0&&handle);
        handles.push_back(handle);if(record.family==3)generalBrowStyles[record.selector]=handle;if(record.family==7)generalLashStyles[record.selector]=handle;
        if(record.family==2)generalEyeContext=handle;if(record.family==5)generalAccessoryStyles[record.selector]=handle;
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
        if(record.family==4)generalBeardStyles[record.selector]=handle;
#endif
    }
    for(const auto selection:{std::array<uint32_t,2>{0,30},{1,142},{0,0}}){WorldFixture fixture(selection[0],selection[1]);
        fixture.parts.SetAccessory(selection[0]?10u:2u);fixture.Sync(selection[0]);WorldSnapshot snapshot{};Check(SnapshotWorld(fixture.owner,snapshot));
        chr::render::world::Lifecycle life;chr::render::world::OwnerTicket owner{};chr::render::world::Work work{};
        Check(life.Observe(snapshot.lifecycle,owner)&&life.Acquire(work));std::vector<uint8_t> actual,accepted;
        Check(EvaluateWorldBundle(snapshot,work.ticket,actual));
        Check(EvaluateThumbnailBundle(snapshot.geometry,snapshot.owner.face,{work.ticket.owner.epoch,work.ticket.owner.bindingSerial,0},accepted));
        Check(!actual.empty()&&WorldBundleMatches(actual,accepted));
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
        for(uint32_t beard=0;beard<12;++beard){fixture.parts.SetBeard(beard,true);fixture.Sync(selection[0]);Check(SnapshotWorld(fixture.owner,snapshot));
            Check(EvaluateWorldBundle(snapshot,work.ticket,actual));
            Check(EvaluateThumbnailBundle(snapshot.geometry,snapshot.owner.face,{work.ticket.owner.epoch,work.ticket.owner.bindingSerial,0},accepted));
            Check(WorldBundleMatches(actual,accepted)&&WorldBundleSize(actual,FindFaceTemplate(FaceTemplateSelector(selection[1]))->positionBytes+
                FindStyle(3,4)->positionBytes+FindStyle(7,2)->positionBytes+FindStyle(2,0)->positionBytes+
                FindStyle(5,selection[0]?10u:2u)->positionBytes+FindStyle(4,beard)->positionBytes));
        }
#endif
        const auto before=actual;fixture.owner.face[0x30]^=127;memcpy(fixture.data+0x590,fixture.owner.face.data(),fixture.owner.face.size());
        Check(SnapshotWorld(fixture.owner,snapshot));Check(life.Observe(snapshot.lifecycle,owner));Check(life.Abandon(work.ticket));
        Check(life.Acquire(work)&&EvaluateWorldBundle(snapshot,work.ticket,actual));Check(actual!=before);
    }
#ifdef CHR_FACE_RENDER_WORLD_CENSUS_HEADER
    WorldFixture measured;memcpy(measured.parts.avatar+0x258,chr_world_census_test::face.data(),FaceDraftBytes);measured.Sync(0);
    WorldSnapshot current{};Check(SnapshotWorld(measured.owner,current));chr::render::world::WorkTicket ticket{{91,92},93,94};
    std::vector<uint8_t> actual,accepted;Check(EvaluateWorldBundle(current,ticket,actual));
    Check(EvaluateThumbnailBundle(current.geometry,current.owner.face,{91,92,0},accepted));Check(WorldBundleMatches(actual,accepted)&&!actual.empty());
#endif
    for(auto handle:handles)Check(ChrFaceGenStyleDestroyV1(handle)==0);
}
#endif
void RunWorldContractTests(){RunWorldSnapshotContractTests();RunWorldCpuContractTests();
#ifdef CHR_FACE_RENDER_WORLD_STYLE_DATA_DIR
    RunWorldRealCpuParityTests();
#endif
}
