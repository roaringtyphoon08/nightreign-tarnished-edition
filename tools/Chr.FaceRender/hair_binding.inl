// Hair draws stay entirely native. This snapshot ties the admitted FACE10
// selector to its actual editor-owned original resource before accepting work.
// It never rewrites hair streams, skeletons, physics or existing helpers.
const HairStyleRecord* FindHairStyle(uint32_t selector) noexcept {
    for(const auto& record:chr_hair_styles::kRecords) if(record.selector==selector) return &record;
    return nullptr;
}
bool SnapshotHair(const Identity& face,HairIdentity& out) noexcept {
    __try {
        HairIdentity hair{};hair.selector=Read<uint32_t>(face.avatar,0x258+0x10);
        const auto* record=FindHairStyle(hair.selector);if(!record) return false;
        hair.part=Read<uintptr_t>(face.assembly,0x58);
        // The realHR_A_0000 source contains zero meshes. A loader may retain an
        // empty model or omit it; admit absence only for that exact empty source.
        if(!hair.part) { if(record->meshCount) return false;out=hair;return true; }
        if(hair.part==face.part || Read<uint32_t>(hair.part,0x148)!=6) return false;
        hair.model=Read<uintptr_t>(hair.part,0x10);
        if(!hair.model) { if(record->meshCount) return false;out=hair;return true; }
        if(hair.model==face.model || Read<uintptr_t>(hair.model)!=base+0x2c932b8) return false;
        const auto name=Read<uintptr_t>(hair.model,0x6b8),capacity=Read<uint64_t>(hair.model,0x6d0);
        if(!name || Read<uint64_t>(hair.model,0x6c8)!=9 || capacity<9 || capacity>1048576 ||
            memcmp(reinterpret_cast<void*>(name),record->name,20)) return false;
        hair.resource=Read<uintptr_t>(hair.model,0x70);hair.context=Read<uintptr_t>(hair.model,0x78);
        if(!hair.resource || hair.resource==face.resource || Read<uint32_t>(hair.resource,0xa8)!=record->meshCount) return false;
        out=hair;return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool EqualHair(const HairIdentity& a,const HairIdentity& b) noexcept {
    return a.part==b.part && a.model==b.model && a.resource==b.resource && a.context==b.context && a.selector==b.selector;
}
