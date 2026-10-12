// Original bounded adapter for captured FG_A_2003 assembly26, no engine calls.
constexpr uint32_t BrowVertices[]{114,912};
constexpr uint32_t BrowSourceOffsets[]{4960,20960};
constexpr uint32_t BrowSecondaryOffsets[]{6336,31904};
constexpr uint32_t BrowTargetOffsets[]{0,1376};
constexpr uint32_t BrowNativeBufferBytes=61088;
bool SnapshotBrow(const Identity& face,BrowIdentity& out) noexcept {
    __try {
        BrowIdentity b{};
        b.part=Read<uintptr_t>(face.assembly,0xf8);
        if(!b.part || b.part==face.part || Read<uint32_t>(b.part,0x148)!=26) return false;
        b.model=Read<uintptr_t>(b.part,0x10);
        if(!b.model || b.model==face.model || Read<uintptr_t>(b.model)!=base+0x2c932b8 ||
            Read<uint8_t>(b.model,0x6a2) || Read<uintptr_t>(b.model,0x10) || Read<uintptr_t>(b.model,0x660)) return false;
        const auto name=Read<uintptr_t>(b.model,0x6b8),capacity=Read<uint64_t>(b.model,0x6d0);
        if(!name || Read<uint64_t>(b.model,0x6c8)!=9 || capacity<9 || capacity>1048576 ||
            memcmp(reinterpret_cast<void*>(name),L"FG_A_2003",20)) return false;
        b.resource=Read<uintptr_t>(b.model,0x70);b.context=Read<uintptr_t>(b.model,0x78);
        if(!b.resource || b.resource==face.resource || Read<uint32_t>(b.resource,0xa8)!=2 || Read<uint8_t>(b.resource,0x328)) return false;
        b.meshTable=Read<uintptr_t>(b.resource,0xb0);b.streamTable=Read<uintptr_t>(b.resource,0x298);
        if(!b.meshTable || !b.streamTable) return false;
        uintptr_t common=0;
        for(size_t i=0;i<2;++i) {
            auto& mesh=b.meshes[i];mesh.mesh=b.meshTable+i*0x60;
            if(Read<uint16_t>(mesh.mesh,0x1a)!=2) return false;
            mesh.indices=Read<uintptr_t>(mesh.mesh,0x28);if(!mesh.indices) return false;
            for(size_t j=0;j<2;++j) {
                const auto index=Read<uint32_t>(mesh.indices,j*4);if(index!=i*2+j) return false;
                auto& s=mesh.streams[j];s.record=b.streamTable+index*0x40;
                s.stride=Read<uint32_t>(s.record,8);s.factor=Read<uint32_t>(s.record,12);
                s.wrapper=Read<uintptr_t>(s.record,16);s.offset=Read<uint32_t>(s.record,24);
                if(!s.wrapper || s.factor || s.stride!=(j?32u:12u) || s.offset!=(j?BrowSecondaryOffsets[i]:BrowSourceOffsets[i])) return false;
                s.gpu=Read<uintptr_t>(s.wrapper,0x20);s.bytes=Read<uint32_t>(s.wrapper,0x28);
                if(!s.gpu || s.bytes!=BrowNativeBufferBytes || uint64_t(s.offset)+uint64_t(s.stride)*BrowVertices[i]>s.bytes) return false;
                if(!common) common=s.wrapper;
                if(s.wrapper!=common) return false;
            }
        }
        out=b;return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool EqualBrow(const BrowIdentity& a,const BrowIdentity& b) noexcept {
#ifdef CHR_FACE_RENDER_STYLE_VARIANTS
    if(a.selector!=b.selector || a.meshCount!=b.meshCount) return false;
#endif
    if(a.part!=b.part || a.model!=b.model || a.resource!=b.resource || a.context!=b.context ||
        a.meshTable!=b.meshTable || a.streamTable!=b.streamTable) return false;
    for(size_t i=0;i<2;++i) {
        if(a.meshes[i].mesh!=b.meshes[i].mesh || a.meshes[i].indices!=b.meshes[i].indices) return false;
        for(size_t j=0;j<2;++j) {
            const auto& x=a.meshes[i].streams[j];const auto& y=b.meshes[i].streams[j];
            if(x.record!=y.record || x.wrapper!=y.wrapper || x.gpu!=y.gpu || x.stride!=y.stride ||
                x.factor!=y.factor || x.offset!=y.offset || x.bytes!=y.bytes) return false;
        }
    }
    return true;
}
