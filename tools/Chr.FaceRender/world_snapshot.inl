// Original WORLD-only read adapter, included inside the runtime namespace after
// shared registry/name/identity helpers. Never uses editor membership or offsets.
// Caller supplies an owned committed FACE and independently scoped local owner.
template<class T>T WorldRead(uintptr_t pointer,size_t offset=0) noexcept {
    return *reinterpret_cast<const volatile T*>(pointer+offset);
}
struct WorldOwner {
    uintptr_t actor{},data{},assembly{},equipment{},loader{},parentModel{},localActor{},currentData{};
    uint32_t heroId{},presetId{},nativeGender{},bodyType{};
    FaceDraft face{};
    bool exactPlayerIns=false,stable=false,editorActive=false,committedSource=false;
};
struct WorldSnapshot {
    WorldOwner owner{};
    Identity geometry{}; // avatar/id/slot remain zero, never preview authority.
    chr::render::world::Snapshot lifecycle{};
    uintptr_t faceContext{};
};
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
void (*worldAfterFirstSnapshotTestHook)()=nullptr;
#endif
bool WorldOwnerHeader(const WorldOwner& owner) noexcept {
    if(!owner.exactPlayerIns||!owner.stable||owner.editorActive||!owner.committedSource||
       !owner.actor||owner.actor!=owner.localActor||!owner.data||owner.data!=owner.currentData||
       !owner.assembly||!owner.equipment||!owner.loader||!owner.parentModel||!chr::world::hero::IsCustom(owner.heroId,owner.presetId)||
       owner.nativeGender>1||owner.bodyType!=(owner.nativeGender?0u:1u))return false;
    uint32_t version{},size{};memcpy(&version,owner.face.data()+4,4);memcpy(&size,owner.face.data()+8,4);
    return !memcmp(owner.face.data(),"FACE",4)&&version==4&&size==FaceDraftBytes&&
        IsAppearanceSelector(AppearanceSelector(owner.face.data()))&&
        CompatibleGeneralFaceDraft(owner.face.data(),chr_face_source::kReferenceFaceBytes,true,true,true,true);
}
bool WorldOwnerLiveMatches(const WorldOwner& o) noexcept {
    // Shared native current-data pointer can contain in-progress editor edits.
    // This comparison does not promote it to a committed source; Header above
    // requires the separately owned committed contract and editing barrier.
    if(!(WorldRead<uintptr_t>(o.actor)==base+0x2c307f8&&WorldRead<uintptr_t>(o.actor,0x5a0)==o.data&&
        WorldRead<uintptr_t>(o.actor,0x680)==o.assembly&&WorldRead<uintptr_t>(o.actor,0x670)==o.equipment&&
        WorldRead<uintptr_t>(o.actor,0x678)==o.loader&&WorldRead<uintptr_t>(o.actor,0x58)==o.parentModel&&
        WorldRead<uint8_t>(o.data,0xbe)==o.nativeGender&&WorldRead<uint8_t>(o.data,0xc7)==o.heroId&&
        WorldRead<uint32_t>(o.data,0xe8)==o.presetId))return false;
    for(size_t i=0;i<o.face.size();++i)if(WorldRead<uint8_t>(o.data,0x590+i)!=o.face[i])return false;
    return true;
}
bool WorldResourceName(uintptr_t model,const wchar_t* expected) noexcept {
    // Only exact nine-character resource leaves are case-insensitive, and only
    // ASCII A-Z. No locale folding, Unicode equivalence, path or prefix match.
    const auto name=WorldRead<uintptr_t>(model,0x6b8),capacity=WorldRead<uint64_t>(model,0x6d0);
    if(!name||!expected||WorldRead<uint64_t>(model,0x6c8)!=9||capacity<9||capacity>1048576)return false;
    for(size_t i=0;i<9;++i){auto actual=WorldRead<wchar_t>(name,i*sizeof(wchar_t));auto wanted=expected[i];
        if(actual>127||wanted>127)return false;
        if(actual>=L'A'&&actual<=L'Z')actual=wchar_t(actual+(L'a'-L'A'));
        if(wanted>=L'A'&&wanted<=L'Z')wanted=wchar_t(wanted+(L'a'-L'A'));
        if(actual!=wanted)return false;
    }
    return WorldRead<wchar_t>(name,9*sizeof(wchar_t))==0&&expected[9]==0;
}
bool WorldModel(uintptr_t part,uint32_t category,const wchar_t* name,bool cpu,uintptr_t& model,
                uintptr_t& resource,uintptr_t& context) noexcept {
    if(!part||WorldRead<uint32_t>(part,0x148)!=category)return false;
    model=WorldRead<uintptr_t>(part,0x10);
    if(!model||WorldRead<uintptr_t>(model)!=base+0x2c932b8||!WorldResourceName(model,name))return false;
    if(cpu&&(WorldRead<uint8_t>(model,0x6a2)||WorldRead<uintptr_t>(model,0x10)||WorldRead<uintptr_t>(model,0x660)))return false;
    resource=WorldRead<uintptr_t>(model,0x70);context=WorldRead<uintptr_t>(model,0x78);
    return resource&&(!cpu||!WorldRead<uint8_t>(resource,0x328));
}
bool WorldStream(uintptr_t streamTable,uint32_t index,uint32_t stride,uint32_t offset,uint32_t capacity,
                 uint32_t vertices,uintptr_t& common,StreamIdentity& output) noexcept {
    StreamIdentity value{};value.record=streamTable+uintptr_t(index)*0x40;
    value.stride=WorldRead<uint32_t>(value.record,8);value.factor=WorldRead<uint32_t>(value.record,12);
    value.wrapper=WorldRead<uintptr_t>(value.record,16);value.offset=WorldRead<uint32_t>(value.record,24);
    if(!value.wrapper||value.factor||value.stride!=stride||value.offset!=offset)return false;
    value.gpu=WorldRead<uintptr_t>(value.wrapper,0x20);value.bytes=WorldRead<uint32_t>(value.wrapper,0x28);
    if(!value.gpu||value.bytes!=capacity||uint64_t(offset)+uint64_t(stride)*vertices>capacity)return false;
    if(common&&common!=value.wrapper)return false;common=value.wrapper;output=value;return true;
}
bool WorldStyle(const Identity& face,const FaceDraft& source,uint32_t family,BrowIdentity& output) noexcept {
    BrowIdentity value{};value.selector=StyleSelector(source.data(),family);const auto* record=FindStyle(family,value.selector);
    if(!record||record->meshCount>4)return false;value.meshCount=record->meshCount;
    const auto offset=family==2?0xf0u:family==3?0xf8u:family==4?0x108u:family==5?0x110u:0x100u;
    const auto category=family==2?25u:family==3?26u:family==4?28u:family==5?29u:27u;
    value.part=WorldRead<uintptr_t>(face.assembly,offset);
    if(!value.part){if(record->meshCount)return false;output=value;return true;}
    if(WorldRead<uint32_t>(value.part,0x148)!=category)return false;
    value.model=WorldRead<uintptr_t>(value.part,0x10);
    if(!value.model){if(record->meshCount)return false;output=value;return true;}
    if(!WorldModel(value.part,category,record->name,true,value.model,value.resource,value.context)||
        WorldRead<uint32_t>(value.resource,0xa8)!=record->meshCount)return false;
    value.meshTable=WorldRead<uintptr_t>(value.resource,0xb0);value.streamTable=WorldRead<uintptr_t>(value.resource,0x298);
    if(record->meshCount&&(!value.meshTable||!value.streamTable))return false;
    uintptr_t common=0;
    for(size_t i=0;i<record->meshCount;++i){const auto& expected=record->meshes[i];auto& mesh=value.meshes[i];
        mesh.mesh=value.meshTable+i*0x60;if(WorldRead<uint16_t>(mesh.mesh,0x1a)!=2)return false;
        mesh.indices=WorldRead<uintptr_t>(mesh.mesh,0x28);if(!mesh.indices)return false;
        for(size_t j=0;j<2;++j){const auto index=WorldRead<uint32_t>(mesh.indices,j*4);if(index!=i*2+j)return false;
            if(!WorldStream(value.streamTable,index,j?expected.secondaryStride:12u,j?expected.secondaryOffset:expected.sourceOffset,
                expected.wrapperBytes,expected.vertexCount,common,mesh.streams[j]))return false;
        }
    }
    output=value;return true;
}
bool WorldNativeHairAndBeard(const FaceDraft& source,Identity& value) noexcept {
    HairIdentity hair{};hair.selector=0;memcpy(&hair.selector,source.data()+0x10,4);
    const auto* hairRecord=FindHairStyle(hair.selector);if(!hairRecord)return false;
    hair.part=WorldRead<uintptr_t>(value.assembly,0x58);
    if(hair.part){if(WorldRead<uint32_t>(hair.part,0x148)!=6)return false;hair.model=WorldRead<uintptr_t>(hair.part,0x10);}
    if(!hair.model){if(hairRecord->meshCount)return false;}
    else if(!WorldModel(hair.part,6,hairRecord->name,false,hair.model,hair.resource,hair.context)||
        WorldRead<uint32_t>(hair.resource,0xa8)!=hairRecord->meshCount)return false;
    value.hair=hair;
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
    if(!WorldStyle(value,source,4,value.beard))return false;
#else
    PrototypeBeardIdentity beard{};beard.selector=PrototypeBeardSelector(source.data());
    if(!IsAdmittedPrototypeBeardSelector(beard.selector))return false;
    beard.part=WorldRead<uintptr_t>(value.assembly,0x108);
    if(beard.part){if(WorldRead<uint32_t>(beard.part,0x148)!=28)return false;beard.model=WorldRead<uintptr_t>(beard.part,0x10);}
    if(beard.model&&(beard.selector!=0||!WorldModel(beard.part,28,L"FG_A_3000",true,beard.model,beard.resource,beard.context)||
        WorldRead<uint32_t>(beard.resource,0xa8)!=0))return false;
    value.beard=beard;
#endif
    return true;
}
bool WorldGeometryOnce(const WorldOwner& owner,Identity& output) noexcept {
    Identity value{};value.assembly=owner.assembly;value.nativeGender=owner.nativeGender;value.bodyType=owner.bodyType;
    value.appearanceSelector=AppearanceSelector(owner.face.data());value.bodySelector=BodyShapeSelector(value.appearanceSelector);
    const auto* face=FindFaceTemplate(FaceTemplateSelector(value.appearanceSelector));const auto* body=FindBodyShape(value.bodyType,value.bodySelector);
    if(!face||!body||!face->meshes||!face->meshCount||face->meshCount>MeshCount)return false;
    value.bodyPart=WorldRead<uintptr_t>(value.assembly,0x30);
    // Body geometry/masks/materials stay native: only the existing appearance
    // body's name/model/resource precondition is reused, not two-stream rules.
    if(!WorldModel(value.bodyPart,1,body->name,false,value.bodyModel,value.bodyResource,value.bodyContext))return false;
    value.part=WorldRead<uintptr_t>(value.assembly,0x28);
    uintptr_t context=0;if(!WorldModel(value.part,0,face->name,true,value.model,value.resource,context)||
        WorldRead<uint32_t>(value.resource,0xa8)!=face->meshCount)return false;
    value.resourceMeshCount=face->meshCount;value.meshTable=WorldRead<uintptr_t>(value.resource,0xb0);value.streamTable=WorldRead<uintptr_t>(value.resource,0x298);
    if(!value.meshTable||!value.streamTable)return false;uintptr_t common=0;
    for(size_t i=0;i<face->meshCount;++i){const auto& expected=face->meshes[i];auto& mesh=value.meshes[i];mesh.mesh=value.meshTable+i*0x60;
        if(expected.streamCount<1||expected.streamCount>2||WorldRead<uint16_t>(mesh.mesh,0x1a)!=expected.streamCount)return false;
        mesh.indices=WorldRead<uintptr_t>(mesh.mesh,0x28);if(!mesh.indices)return false;
        for(size_t j=0;j<expected.streamCount;++j){const auto index=WorldRead<uint32_t>(mesh.indices,j*4);if(index!=expected.streamIndex[j])return false;
            if(!WorldStream(value.streamTable,index,expected.stride[j],expected.offset[j],expected.wrapperBytes,expected.vertexCount,common,mesh.streams[j]))return false;
        }
    }
    if(!WorldStyle(value,owner.face,3,value.brow)||!WorldStyle(value,owner.face,7,value.lash)||!WorldStyle(value,owner.face,2,value.eye)||
        !WorldStyle(value,owner.face,5,value.accessory)||!WorldNativeHairAndBeard(owner.face,value))return false;
    value.decal.selector=CosmeticSelector(owner.face.data(),true);
    if(!IsVerifiedDecalSelector(value.decal.selector)||!FindCosmeticResource(6,value.decal.selector))return false;
    // No decal buffers are replaced. Native ADF6C0 owns texture publication;
    // these optional numeric identities are retained only for change detection.
    value.decal.texture=WorldRead<uintptr_t>(value.assembly,0x3a0);
    if(value.decal.texture)value.decal.materialResource=WorldRead<uintptr_t>(value.decal.texture,0x78);
    const uintptr_t parts[]{value.bodyPart,value.part,value.brow.part,value.lash.part,value.eye.part,value.accessory.part,value.hair.part,value.beard.part};
    const uintptr_t models[]{value.bodyModel,value.model,value.brow.model,value.lash.model,value.eye.model,value.accessory.model,value.hair.model,value.beard.model};
    const uintptr_t resources[]{value.bodyResource,value.resource,value.brow.resource,value.lash.resource,value.eye.resource,value.accessory.resource,value.hair.resource,value.beard.resource};
    for(size_t i=0;i<8;++i)for(size_t j=0;j<i;++j)if((parts[i]&&parts[i]==parts[j])||(models[i]&&models[i]==models[j])||(resources[i]&&resources[i]==resources[j]))return false;
    output=value;return true;
}
chr::render::world::Binding WorldBinding(uintptr_t part,uintptr_t model,uintptr_t resource,uintptr_t context) noexcept {
    return model?chr::render::world::Binding{part,model,resource,context}:chr::render::world::Binding{};
}
chr::render::world::Snapshot WorldLifecycleSnapshot(const WorldOwner& owner,const Identity& g,uintptr_t context) noexcept {
    chr::render::world::Snapshot s{};
    s.localActor=owner.localActor;s.currentData=owner.currentData;s.actor=owner.actor;s.data=owner.data;s.assembly=owner.assembly;
    s.equipment=owner.equipment;s.loader=owner.loader;s.parentModel=owner.parentModel;s.heroId=owner.heroId;s.presetId=owner.presetId;
    s.nativeGender=owner.nativeGender;s.bodyType=owner.bodyType;s.appearanceSelector=g.appearanceSelector;s.face=owner.face;
    s.bindings[0]=WorldBinding(g.bodyPart,g.bodyModel,g.bodyResource,g.bodyContext);s.bindings[1]=WorldBinding(g.part,g.model,g.resource,context);
    const BrowIdentity* children[]{&g.brow,&g.lash,&g.eye,&g.accessory};
    for(size_t i=0;i<4;++i)s.bindings[i+2]=WorldBinding(children[i]->part,children[i]->model,children[i]->resource,children[i]->context);
    s.bindings[6]=WorldBinding(g.hair.part,g.hair.model,g.hair.resource,g.hair.context);s.bindings[7]=WorldBinding(g.beard.part,g.beard.model,g.beard.resource,g.beard.context);
    s.exactPlayerIns=s.stable=s.sourcesQualified=s.streamsQualified=s.committedSource=true;return s;
}
bool WorldCopiedStream(const StreamIdentity& stream,uintptr_t streamTable,uint32_t index,uint32_t stride,uint32_t offset,
    uint32_t capacity,uint32_t vertices,uintptr_t& common) noexcept {
    if(stream.record!=streamTable+uintptr_t(index)*0x40||!stream.wrapper||!stream.gpu||stream.factor||
        stream.stride!=stride||stream.offset!=offset||stream.bytes!=capacity||uint64_t(offset)+uint64_t(stride)*vertices>capacity)return false;
    if(common&&common!=stream.wrapper)return false;common=stream.wrapper;return true;
}
bool WorldSnapshotContract(const WorldSnapshot& snapshot) noexcept {
    // Worker-side POD checks only. This is not a new engine observation or a
    // substitute for native source/lifetime qualification before the copy.
    const auto& o=snapshot.owner;const auto& g=snapshot.geometry;
    if(!WorldOwnerHeader(o)||!chr::render::world::Qualified(snapshot.lifecycle)||o.face!=snapshot.lifecycle.face||g.avatar||g.id||g.slot||
        g.assembly!=o.assembly||g.nativeGender!=o.nativeGender||g.bodyType!=o.bodyType||g.appearanceSelector!=AppearanceSelector(o.face.data())||
        g.bodySelector!=BodyShapeSelector(g.appearanceSelector)||!chr::render::world::SameOwner(snapshot.lifecycle,WorldLifecycleSnapshot(o,g,snapshot.faceContext)))return false;
    const auto* face=FindFaceTemplate(FaceTemplateSelector(g.appearanceSelector));
    if(!face||!face->meshes||face->meshCount>MeshCount||g.resourceMeshCount!=face->meshCount||!g.meshTable||!g.streamTable)return false;
    uintptr_t common=0;
    for(size_t i=0;i<face->meshCount;++i){const auto& expected=face->meshes[i];const auto& mesh=g.meshes[i];
        if(mesh.mesh!=g.meshTable+i*0x60||!mesh.indices||expected.streamCount<1||expected.streamCount>2)return false;
        for(size_t j=0;j<expected.streamCount;++j)if(!WorldCopiedStream(mesh.streams[j],g.streamTable,expected.streamIndex[j],expected.stride[j],
            expected.offset[j],expected.wrapperBytes,expected.vertexCount,common))return false;
    }
    const uint32_t families[]{3,7,2,5
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
        ,4
#endif
    };const BrowIdentity* children[]{&g.brow,&g.lash,&g.eye,&g.accessory
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
        ,&g.beard
#endif
    };
    for(size_t k=0;k<std::size(families);++k){const auto& child=*children[k];const auto* record=FindStyle(families[k],StyleSelector(o.face.data(),families[k]));
        if(!record||record->meshCount>4||record->selector!=child.selector||record->meshCount!=child.meshCount)return false;common=0;
        for(size_t i=0;i<record->meshCount;++i){const auto& expected=record->meshes[i];const auto& mesh=child.meshes[i];
            if(!child.meshTable||!child.streamTable||mesh.mesh!=child.meshTable+i*0x60||!mesh.indices)return false;
            for(size_t j=0;j<2;++j)if(!WorldCopiedStream(mesh.streams[j],child.streamTable,static_cast<uint32_t>(i*2+j),j?expected.secondaryStride:12u,
                j?expected.secondaryOffset:expected.sourceOffset,expected.wrapperBytes,expected.vertexCount,common))return false;
        }
    }
    uint32_t hair=0;memcpy(&hair,o.face.data()+0x10,4);
    return g.hair.selector==hair&&g.beard.selector==PrototypeBeardSelector(o.face.data())&&g.decal.selector==CosmeticSelector(o.face.data(),true);
}
bool SnapshotWorld(const WorldOwner& owner,WorldSnapshot& output) noexcept {
    if(!WorldOwnerHeader(owner))return false;
    __try {
        if(!WorldOwnerLiveMatches(owner))return false;
        WorldSnapshot value{};value.owner=owner;Identity again{};
        if(!WorldGeometryOnce(owner,value.geometry))return false;
        value.faceContext=WorldRead<uintptr_t>(value.geometry.model,0x78);
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
        if(worldAfterFirstSnapshotTestHook)worldAfterFirstSnapshotTestHook();
#endif
        if(!WorldGeometryOnce(owner,again)||!Equal(value.geometry,again)||value.faceContext!=WorldRead<uintptr_t>(again.model,0x78)||!WorldOwnerLiveMatches(owner))return false;
        const auto& g=value.geometry;value.lifecycle=WorldLifecycleSnapshot(owner,g,value.faceContext);
        // Face context is not an Identity field; double-check its exact live
        // value independently before publishing the copied numeric contract.
        if(value.faceContext!=WorldRead<uintptr_t>(g.model,0x78)||!WorldSnapshotContract(value)||!WorldOwnerLiveMatches(owner))return false;
        output=value;return true;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
