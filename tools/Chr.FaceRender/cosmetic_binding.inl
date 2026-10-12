// Original read-only ownership adapter. Native decal textures have no model or
// vertex streams; never treat assembly3A0 as a FLVER resource.
const chr_cosmetic_resources::ResourceRecord* FindCosmeticResource(uint32_t family,uint32_t selector) noexcept {
    for(const auto& record:chr_cosmetic_resources::kResources)
        if(record.family==family && record.selector==selector) return &record;
    return nullptr;
}
bool SnapshotCosmetics(Identity& face) noexcept {
    __try {
        if(!SnapshotStyle(face,5,face.accessory)) return false;
        const auto& accessory=face.accessory;
        for(const auto* child:{&face.brow,&face.lash,&face.eye}) {
            if((accessory.part && accessory.part==child->part) ||
                (accessory.model && accessory.model==child->model) ||
                (accessory.resource && accessory.resource==child->resource)) return false;
        }
        if((accessory.part && (accessory.part==face.bodyPart || accessory.part==face.hair.part)) ||
            (accessory.model && (accessory.model==face.bodyModel || accessory.model==face.hair.model)) ||
            (accessory.resource && (accessory.resource==face.bodyResource || accessory.resource==face.hair.resource))) return false;
        DecalIdentity decal{};
        decal.selector=CosmeticSelector(reinterpret_cast<const uint8_t*>(face.avatar+0x258),true);
        if(!IsVerifiedDecalSelector(decal.selector) || !FindCosmeticResource(6,decal.selector)) return false;
        // ADF6C0 publishes the first loader30 texture at3A0; its78 field is
        // forwarded to the native material setter. These fields are used only
        // as post-update lifetime/cache identities, never for a virtual call,
        // GPU write or claim of a reconstructed texture-name/type layout.
        decal.texture=Read<uintptr_t>(face.assembly,0x3a0);
        if(!decal.texture) return false;
        decal.materialResource=Read<uintptr_t>(decal.texture,0x78);
        if(!decal.materialResource) return false;
        face.decal=decal;return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
