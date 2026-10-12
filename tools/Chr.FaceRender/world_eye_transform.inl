// Original WORLD-only eye position preparation. The engine draws WORLD eyes with its pre-transformed ("Trans") shaders,
// which add no matrix to POSITION, so the mod's model-space eye positions must be supplied in world space. At each eye
// draw this multiplies the retained model-space positions by the staged eye affine and binds a fresh rotating slot.
// No engine calls, allocation or file I/O. Any read problem leaves the original binding untouched.
bool ReadEyeStagedAffine(const EyeBindingMetadata& metadata,float (&out)[12]) noexcept {
    __try {
        const uintptr_t model=metadata.owner.model,resource=metadata.owner.resource;
        if(!model||!resource||Read<uintptr_t>(model)!=base+0x2c932b8||Read<uintptr_t>(model,0x70)!=resource)return false;
        const uintptr_t provider=Read<uintptr_t>(model,0x640);
        if(!provider||Read<uintptr_t>(provider)!=base+0x2c90718||Read<uintptr_t>(provider,0x110)!=resource+0x4e0)return false;
        const uintptr_t state=provider+0xb0;
        if(Read<uintptr_t>(state,0x50)!=resource)return false;
        const uint32_t ringCount=Read<uint32_t>(state,0x34),selected=Read<uint32_t>(state,0x30),stored=Read<uint32_t>(state,0x38);
        if(Read<uint32_t>(resource,0x1c)!=2||stored!=2||ringCount<1||ringCount>2||selected>=ringCount)return false;
        const uintptr_t record=Read<uintptr_t>(state,static_cast<size_t>(selected)*8);
        if(!record||record%16)return false;
        float first[12],second[12];
        memcpy(first,reinterpret_cast<const void*>(record),sizeof(first));memcpy(second,reinterpret_cast<const void*>(record),sizeof(second));
        if(memcmp(first,second,sizeof(first)))return false;
        for(float value:first)if(!(value>-1.0e6f&&value<1.0e6f))return false;
        memcpy(out,first,sizeof(first));return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
std::atomic<uint32_t> worldEyeTransformSlot{0},worldEyeTransformCount{0},worldEyeTransformRefused{0};
uint32_t PrepareWorldEye(const Patch* patch,const Binding& binding,void*) noexcept {
    const auto* metadata=static_cast<const EyeBindingMetadata*>(patch->observationData);
    if(!metadata||!metadata->owner)return 0;
    const uint32_t index=binding.mesh==metadata->meshes[0]?0u:binding.mesh==metadata->meshes[1]?1u:2u;
    const float* source=index<2?metadata->source[index]:nullptr;
    auto* mapping=static_cast<uint8_t*>(mappedArena.retainedMapping());
    float t[12];
    if(!source||!mapping||metadata->sourceVertices[index]!=binding.vertexCount||!binding.ringSlots||!ReadEyeStagedAffine(*metadata,t)){
        worldEyeTransformRefused.fetch_add(1,std::memory_order_relaxed);return 0;}
    const uint32_t slot=worldEyeTransformSlot.fetch_add(1,std::memory_order_relaxed)%binding.ringSlots;
    const uint32_t offset=binding.ringByteOffset+slot*binding.ringStride;
    float* destination=reinterpret_cast<float*>(mapping+offset);
    TransformPositions(source,binding.vertexCount,t,destination);
    worldEyeTransformCount.fetch_add(1,std::memory_order_relaxed);
    return offset;
}
void FlushWorldEyeTransform() noexcept {
    char text[128];sprintf_s(text,"WorldEyeTransform applied=%u refused=%u",worldEyeTransformCount.load(std::memory_order_relaxed),worldEyeTransformRefused.load(std::memory_order_relaxed));Log(text);
}
