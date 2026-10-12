// Original per-record native snapshot. No engine calls, writes or worker pointer traversal.
const StyleBindingRecord* FindStyle(uint32_t family,uint32_t selector) noexcept {
    for(const auto& record:chr_style_variants::kRecords)
        if(record.family==family && record.selector==selector) return &record;
    return nullptr;
}
bool SnapshotStyle(const Identity& face,uint32_t family,BrowIdentity& out) noexcept {
    __try {
        BrowIdentity value{};value.selector=StyleSelector(reinterpret_cast<const uint8_t*>(face.avatar+0x258),family);
        const auto* record=FindStyle(family,value.selector);if(!record) return false;
        value.meshCount=record->meshCount;
        if(record->meshCount>4)return false;
        value.part=Read<uintptr_t>(face.assembly,family==2?0xf0:(family==3?0xf8:(family==4?0x108:(family==5?0x110:0x100))));
        // Genuine empty style may be absent or an original zero-mesh model.
        if(!value.part) { if(record->meshCount) return false;out=value;return true; }
        if(value.part==face.part || (family==7 && value.part==face.brow.part) ||
            Read<uint32_t>(value.part,0x148)!=(family==2?25u:(family==3?26u:(family==4?28u:(family==5?29u:27u))))) return false;
        value.model=Read<uintptr_t>(value.part,0x10);
        if(!value.model) { if(record->meshCount) return false;out=value;return true; }
        if(value.model==face.model || (family==7 && value.model==face.brow.model) ||
            Read<uintptr_t>(value.model)!=base+0x2c932b8 || Read<uint8_t>(value.model,0x6a2) ||
            Read<uintptr_t>(value.model,0x10) || Read<uintptr_t>(value.model,0x660)) return false;
        const auto name=Read<uintptr_t>(value.model,0x6b8),capacity=Read<uint64_t>(value.model,0x6d0);
        if(!name || Read<uint64_t>(value.model,0x6c8)!=9 || capacity<9 || capacity>1048576 ||
            memcmp(reinterpret_cast<void*>(name),record->name,20)) return false;
        value.resource=Read<uintptr_t>(value.model,0x70);value.context=Read<uintptr_t>(value.model,0x78);
        if(family==2 && (value.part==face.brow.part || value.part==face.lash.part ||
            value.model==face.brow.model || value.model==face.lash.model ||
            value.resource==face.brow.resource || value.resource==face.lash.resource)) return false;
        if(!value.resource || value.resource==face.resource || (family==7 && value.resource==face.brow.resource) ||
            Read<uint32_t>(value.resource,0xa8)!=record->meshCount || Read<uint8_t>(value.resource,0x328)) return false;
        value.meshTable=Read<uintptr_t>(value.resource,0xb0);value.streamTable=Read<uintptr_t>(value.resource,0x298);
        if(!record->meshCount) { out=value;return true; }
        if(!value.meshTable || !value.streamTable) return false;
        uintptr_t common=0;
        for(size_t i=0;i<record->meshCount;++i) {
            const auto& expected=record->meshes[i];auto& mesh=value.meshes[i];mesh.mesh=value.meshTable+i*0x60;
            if(Read<uint16_t>(mesh.mesh,0x1a)!=2) return false;
            mesh.indices=Read<uintptr_t>(mesh.mesh,0x28);if(!mesh.indices) return false;
            for(size_t j=0;j<2;++j) {
                const auto index=Read<uint32_t>(mesh.indices,j*4);if(index!=i*2+j) return false;
                auto& stream=mesh.streams[j];stream.record=value.streamTable+index*0x40;
                stream.stride=Read<uint32_t>(stream.record,8);stream.factor=Read<uint32_t>(stream.record,12);
                stream.wrapper=Read<uintptr_t>(stream.record,16);stream.offset=Read<uint32_t>(stream.record,24);
                if(!stream.wrapper || stream.factor || stream.stride!=(j?expected.secondaryStride:12u) ||
                    stream.offset!=(j?expected.secondaryOffset:expected.sourceOffset)) return false;
                stream.gpu=Read<uintptr_t>(stream.wrapper,0x20);stream.bytes=Read<uint32_t>(stream.wrapper,0x28);
                if(!stream.gpu || stream.bytes!=expected.wrapperBytes ||
                    uint64_t(stream.offset)+uint64_t(stream.stride)*expected.vertexCount>stream.bytes) return false;
                if(!common) common=stream.wrapper;
                if(common!=stream.wrapper) return false;
            }
        }
        out=value;return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
