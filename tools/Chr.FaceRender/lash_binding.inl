// Exact original FG_A_7002 assembly27 stream contract. Native skinning remains.
constexpr uint32_t LashVertices=2944,LashSourceOffset=45792,LashSecondaryOffset=81120;
constexpr uint32_t LashNativeBufferBytes=175328;
bool SnapshotLash(const Identity& face,BrowIdentity& out) noexcept {
    __try {
        BrowIdentity value{};
        value.part=Read<uintptr_t>(face.assembly,0x100);
        if(!value.part || value.part==face.part || value.part==face.brow.part || Read<uint32_t>(value.part,0x148)!=27) return false;
        value.model=Read<uintptr_t>(value.part,0x10);
        if(!value.model || value.model==face.model || value.model==face.brow.model ||
            Read<uintptr_t>(value.model)!=base+0x2c932b8 || Read<uint8_t>(value.model,0x6a2) ||
            Read<uintptr_t>(value.model,0x10) || Read<uintptr_t>(value.model,0x660)) return false;
        const auto name=Read<uintptr_t>(value.model,0x6b8),capacity=Read<uint64_t>(value.model,0x6d0);
        if(!name || Read<uint64_t>(value.model,0x6c8)!=9 || capacity<9 || capacity>1048576 ||
            memcmp(reinterpret_cast<void*>(name),L"FG_A_7002",20)) return false;
        value.resource=Read<uintptr_t>(value.model,0x70);value.context=Read<uintptr_t>(value.model,0x78);
        if(!value.resource || value.resource==face.resource || value.resource==face.brow.resource ||
            Read<uint32_t>(value.resource,0xa8)!=1 || Read<uint8_t>(value.resource,0x328)) return false;
        value.meshTable=Read<uintptr_t>(value.resource,0xb0);value.streamTable=Read<uintptr_t>(value.resource,0x298);
        if(!value.meshTable || !value.streamTable) return false;
        auto& mesh=value.meshes[0];mesh.mesh=value.meshTable;
        if(Read<uint16_t>(mesh.mesh,0x1a)!=2) return false;
        mesh.indices=Read<uintptr_t>(mesh.mesh,0x28);if(!mesh.indices) return false;
        uintptr_t common=0;
        for(size_t j=0;j<2;++j) {
            if(Read<uint32_t>(mesh.indices,j*4)!=j) return false;
            auto& s=mesh.streams[j];s.record=value.streamTable+j*0x40;
            s.stride=Read<uint32_t>(s.record,8);s.factor=Read<uint32_t>(s.record,12);
            s.wrapper=Read<uintptr_t>(s.record,16);s.offset=Read<uint32_t>(s.record,24);
            if(!s.wrapper || s.factor || s.stride!=(j?32u:12u) || s.offset!=(j?LashSecondaryOffset:LashSourceOffset)) return false;
            s.gpu=Read<uintptr_t>(s.wrapper,0x20);s.bytes=Read<uint32_t>(s.wrapper,0x28);
            if(!s.gpu || s.bytes!=LashNativeBufferBytes || uint64_t(s.offset)+uint64_t(s.stride)*LashVertices>s.bytes) return false;
            if(!common) common=s.wrapper;
            if(common!=s.wrapper) return false;
        }
        out=value;return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
