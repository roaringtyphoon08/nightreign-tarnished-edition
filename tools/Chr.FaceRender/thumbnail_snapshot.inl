// Original explicit-domain snapshot adapter. Main Snapshot/SnapshotAppearance are untouched.
// Include inside runtime namespace after general_standalone.inl. Never call for
// an unscoped object: thumbnails additionally require exact native table ownership.
enum class PreviewDomain : uint32_t { Main,Thumbnail };
bool SnapshotThumbnailAppearance(void* avatarPointer,uint32_t slot,Identity& out) noexcept {
    if(!avatarPointer || slot!=0) return false;
    __try {
        Identity value{};value.avatar=reinterpret_cast<uintptr_t>(avatarPointer);value.slot=slot;
        if(Read<uintptr_t>(value.avatar)!=base+0x2c97ee0) return false;
        value.id=Read<uint32_t>(value.avatar,0xaa0);if(value.id>=15 || Read<uintptr_t>(base+0x3c160a0+8*value.id)!=value.avatar) return false;
        // CFB280 passes37C toADA590's naming argument:1=M,0=F.
        // A9C remains the reset counter, independently guarded by caller.
        value.nativeGender=Read<uint8_t>(value.avatar,0x37c);if(value.nativeGender>1) return false;
        value.bodyType=value.nativeGender?0u:1u;
        value.appearanceSelector=Read<uint32_t>(value.avatar,0x258+0x0c);
        if(!IsAppearanceSelector(value.appearanceSelector)) return false;
        value.bodySelector=BodyShapeSelector(value.appearanceSelector);
        const auto* face=FindFaceTemplate(FaceTemplateSelector(value.appearanceSelector));
        const auto* body=FindBodyShape(value.bodyType,value.bodySelector);
        if(!face || !body || !face->meshes || !face->meshCount || face->meshCount>MeshCount) return false;
        value.resourceMeshCount=face->meshCount;
        value.assembly=Read<uintptr_t>(value.avatar,0x858);if(!value.assembly) return false;
        value.bodyPart=Read<uintptr_t>(value.assembly,0x30);
        if(!value.bodyPart || Read<uint32_t>(value.bodyPart,0x148)!=1) return false;
        value.bodyModel=Read<uintptr_t>(value.bodyPart,0x10);
        if(!value.bodyModel || Read<uintptr_t>(value.bodyModel)!=base+0x2c932b8) return false;
        const auto bodyName=Read<uintptr_t>(value.bodyModel,0x6b8),bodyCapacity=Read<uint64_t>(value.bodyModel,0x6d0);
        if(!bodyName || Read<uint64_t>(value.bodyModel,0x6c8)!=9 || bodyCapacity<9 || bodyCapacity>1048576 ||
            memcmp(reinterpret_cast<void*>(bodyName),body->name,20)) return false;
        value.bodyResource=Read<uintptr_t>(value.bodyModel,0x70);value.bodyContext=Read<uintptr_t>(value.bodyModel,0x78);
        if(!value.bodyResource) return false;
        value.part=Read<uintptr_t>(value.assembly,0x28);
        if(!value.part || value.part==value.bodyPart || Read<uint32_t>(value.part,0x148)!=0) return false;
        value.model=Read<uintptr_t>(value.part,0x10);
        if(!value.model || value.model==value.bodyModel || Read<uintptr_t>(value.model)!=base+0x2c932b8 ||
            Read<uint8_t>(value.model,0x6a2) || Read<uintptr_t>(value.model,0x10) || Read<uintptr_t>(value.model,0x660)) return false;
        const auto name=Read<uintptr_t>(value.model,0x6b8),capacity=Read<uint64_t>(value.model,0x6d0);
        if(!name || Read<uint64_t>(value.model,0x6c8)!=9 || capacity<9 || capacity>1048576 ||
            memcmp(reinterpret_cast<void*>(name),face->name,20)) return false;
        value.resource=Read<uintptr_t>(value.model,0x70);
        if(!value.resource || value.resource==value.bodyResource || Read<uint32_t>(value.resource,0xa8)!=face->meshCount ||
            Read<uint8_t>(value.resource,0x328)) return false;
        value.meshTable=Read<uintptr_t>(value.resource,0xb0);value.streamTable=Read<uintptr_t>(value.resource,0x298);
        if(!value.meshTable || !value.streamTable) return false;
        uintptr_t commonWrapper=0;
        for(size_t i=0;i<face->meshCount;++i) {
            const auto& expected=face->meshes[i];auto& mesh=value.meshes[i];mesh.mesh=value.meshTable+i*0x60;
            if(expected.streamCount<1 || expected.streamCount>2 || Read<uint16_t>(mesh.mesh,0x1a)!=expected.streamCount) return false;
            mesh.indices=Read<uintptr_t>(mesh.mesh,0x28);if(!mesh.indices) return false;
            for(size_t j=0;j<expected.streamCount;++j) {
                const auto index=Read<uint32_t>(mesh.indices,j*4);if(index!=expected.streamIndex[j]) return false;
                auto& stream=mesh.streams[j];stream.record=value.streamTable+index*0x40;
                stream.stride=Read<uint32_t>(stream.record,8);stream.factor=Read<uint32_t>(stream.record,12);
                stream.wrapper=Read<uintptr_t>(stream.record,16);stream.offset=Read<uint32_t>(stream.record,24);
                if(!stream.wrapper || stream.factor || stream.stride!=expected.stride[j] || stream.offset!=expected.offset[j]) return false;
                stream.gpu=Read<uintptr_t>(stream.wrapper,0x20);stream.bytes=Read<uint32_t>(stream.wrapper,0x28);
                if(!stream.gpu || stream.bytes!=expected.wrapperBytes || uint64_t(stream.offset)+uint64_t(stream.stride)*expected.vertexCount>stream.bytes) return false;
                if(!commonWrapper) commonWrapper=stream.wrapper;
                if(commonWrapper!=stream.wrapper) return false;
            }
        }
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
        if(!SnapshotStyle(value,4,value.beard))return false;
#else
        if(!SnapshotPrototypeBeard(value,value.beard)) return false;
#endif
        if(Read<uintptr_t>(value.avatar)!=base+0x2c97ee0 || Read<uintptr_t>(base+0x3c160a0+8*value.id)!=value.avatar) return false;
        out=value;return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
}

bool SnapshotDomain(void* avatar,uint32_t slot,PreviewDomain domain,Identity& out) noexcept {
    if(domain==PreviewDomain::Main)return Snapshot(avatar,slot,out);
    if(domain==PreviewDomain::Thumbnail)return SnapshotThumbnailAppearance(avatar,slot,out);
    return false;
}
