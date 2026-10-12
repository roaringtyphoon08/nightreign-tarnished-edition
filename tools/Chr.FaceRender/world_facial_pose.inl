// Original narrowly scoped adapter. No parent-array writes, native calls,
// allocations or filesystem work. The native mapper owns the output temporary.
namespace facepose=chr::world::facepose;
std::atomic<uint64_t> worldFacialCorrected{0},worldFacialRefused{0};
bool WorldFacialName(uintptr_t table,uint32_t index,const char16_t* expected,int16_t parent) noexcept {
    const auto node=table+uintptr_t(index)*0x40;
    const auto name=WorldRead<uintptr_t>(node,0x20);
    if(!name||WorldRead<int16_t>(node,0x2c)!=parent)return false;
    for(size_t i=0;i<32;++i){const auto unit=WorldRead<char16_t>(name,i*2);
        if(unit!=expected[i])return false;if(!unit)return true;}
    return false;
}
bool WorldCorrectFacialGet(const WorldOwner& owner,void* source,void* destination,uint32_t index) noexcept {
    if(owner.editorActive||index<80||index>85||!destination||reinterpret_cast<uintptr_t>(destination)%16||!WorldSourceHeader(owner))return false;
    __try {
        if(!WorldOwnerLiveMatches(owner))return false;
        const auto provider=reinterpret_cast<uintptr_t>(source),wrapper=owner.parentModel;
        const auto model=WorldRead<uintptr_t>(wrapper,0x10);
        if(!provider||WorldRead<uintptr_t>(provider)!=base+0x2c8fd20||WorldRead<uintptr_t>(wrapper,0x120)!=provider||
            !model||WorldRead<uintptr_t>(model)!=base+0x2c932b8)return false;
        const auto resource=WorldRead<uintptr_t>(model,0x70);
        if(!resource||WorldRead<uintptr_t>(provider,0x68)!=resource+0x4e0||WorldRead<uintptr_t>(provider,0x78)!=owner.actor+0x688||
            WorldRead<uint16_t>(resource,0x4e0)!=facepose::reference::CompactCount||
            WorldRead<uint16_t>(resource,0x4e2)!=facepose::reference::TotalCount)return false;
        const auto table=WorldRead<uintptr_t>(resource,0x4e8),data=WorldRead<uintptr_t>(provider,0x80);
        if(!table||!data||data%16)return false;
        // Head's parent is not changed. Its exact name and every corrected
        // child's source hierarchy must match the generated installed reference.
        const auto headName=WorldRead<uintptr_t>(table+facepose::reference::HeadIndex*0x40,0x20);
        if(!headName||WorldRead<char16_t>(headName)!=u'H'||WorldRead<char16_t>(headName,2)!=u'e'||
            WorldRead<char16_t>(headName,4)!=u'a'||WorldRead<char16_t>(headName,6)!=u'd'||WorldRead<char16_t>(headName,8))return false;
        for(const auto& bone:facepose::reference::Bones)
            if(!WorldFacialName(table,bone.index,bone.name,static_cast<int16_t>(bone.parent)))return false;
        const auto outputAddress=reinterpret_cast<uintptr_t>(destination);
        if(outputAddress>=data&&outputAddress<data+facepose::reference::CompactCount*48u)return false;
        facepose::Affine head{},jaw{},output{};
        memcpy(&head,reinterpret_cast<void*>(data+facepose::reference::HeadIndex*48u),48);
        memcpy(&jaw,reinterpret_cast<void*>(data+84u*48u),48);memcpy(&output,destination,48);
        if(!facepose::CorrectTranslation(head,jaw,facepose::reference::HeadIndex,facepose::reference::Bones,6,index,output))return false;
        if(!WorldOwnerLiveMatches(owner)||WorldRead<uintptr_t>(wrapper,0x120)!=provider||WorldRead<uintptr_t>(wrapper,0x10)!=model||
            WorldRead<uintptr_t>(model,0x70)!=resource||WorldRead<uintptr_t>(provider,0x80)!=data)return false;
        memcpy(destination,&output,48);return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool WorldLocalFacialProvider(void* actor,void* provider) noexcept {
    // Cheap negative filter only. A match still receives every full existing
    // owner/FACE/name/resource/output check in WorldCorrectFacialGet.
    if(!actor||!provider)return false;
    __try {
        const auto address=reinterpret_cast<uintptr_t>(actor);
        if(WorldRead<uintptr_t>(address)!=base+0x2c307f8)return false;
        const auto wrapper=WorldRead<uintptr_t>(address,0x58);
        return wrapper&&WorldRead<uintptr_t>(wrapper,0x120)==reinterpret_cast<uintptr_t>(provider);
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
void WorldFacialGet(void* provider,void* output,uint32_t index) noexcept {
    if(!StandaloneActive()||!worldController||chr::world::native::EditorActive())return;
    WorldOwner owner{};void* actor=nullptr;
    __try {const auto manager=Read<uintptr_t>(base+0x3c0f0a8);actor=manager?reinterpret_cast<void*>(Read<uintptr_t>(manager,0x174e8)):nullptr;}
    __except(EXCEPTION_EXECUTE_HANDLER){return;}
    if(!WorldLocalFacialProvider(actor,provider))return;
    if(!ReadWorldInputs(actor,owner))return;
    if(WorldCorrectFacialGet(owner,provider,output,index)){
        if(!worldFacialCorrected.fetch_add(1,std::memory_order_relaxed))worldStateDirty.store(1,std::memory_order_release);
    }else worldFacialRefused.fetch_add(1,std::memory_order_relaxed);
}
