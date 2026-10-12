// Conditional observation only. Include inside the runtime namespace before
// general_standalone.inl. Main ownership/evaluation is never altered.
void Log(const char* message);
chr::render::thumbnail::Observer thumbnailObserver;
bool ThumbnailRead(void*,uintptr_t address,void* out,size_t bytes) noexcept {
    if(address<0x10000 || !out || !bytes || bytes>4096 || address>UINTPTR_MAX-bytes)return false;
    __try {memcpy(out,reinterpret_cast<void*>(address),bytes);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool ThumbnailLayout(void*,uint32_t selector,chr::render::thumbnail::Layout& out) noexcept {
    const auto* face=FindFaceTemplate(FaceTemplateSelector(selector));
    if(!face || !IsAppearanceSelector(selector)||face->meshCount>MeshCount)return false;
    out.name=face->name;out.meshCount=face->meshCount;
    for(size_t i=0;i<4;i++){
        const auto index=face->selectedMesh[i];if(index>=face->meshCount)return false;
        const auto& source=face->meshes[index];auto& target=out.selected[i];
        target.index=index;target.vertexCount=source.vertexCount;target.streamCount=source.streamCount;target.wrapperBytes=source.wrapperBytes;
        for(size_t j=0;j<2;j++){target.indices[j]=source.streamIndex[j];target.strides[j]=source.stride[j];target.offsets[j]=source.offset[j];}
    }
    return true;
}
void ObserveThumbnailBefore(void* pointer) noexcept {
    const chr::render::thumbnail::Reader reader{nullptr,ThumbnailRead,ThumbnailLayout};
    thumbnailObserver.Before(reader,base,reinterpret_cast<uintptr_t>(pointer));
}
void FlushThumbnailObservations() noexcept {
    // Existing startup worker only: records contain copied POD, not leases on
    // engine objects. No engine pointer is dereferenced here and no frame does IO.
    using namespace chr::render::thumbnail;
    constexpr char digits[]="0123456789abcdef";
    for(size_t index=0;index<Count;index++){
        Record value{};if(!thumbnailObserver.Drain(index,value))continue;
        char prefix[1024]{};
        sprintf_s(prefix,"ThumbnailObservation049 index=%u result=%u actor=0x%llx interface=0x%llx state=%u next=%u reset=%u attempts=%u nativeGender=%u assembly=0x%llx target=0x%llx faceGenWrapper=0x%llx drawA18=0x%llx selector=%u stable=%u sourceLoadedMetadata=%u sourceMatches=%u; native resource-ready predicates NOT called",
            value.index,unsigned(value.result),static_cast<unsigned long long>(value.actor),static_cast<unsigned long long>(value.interfaceAddress),
            value.state,value.nextState,value.resetCounter,value.attempt,unsigned(value.nativeGender),static_cast<unsigned long long>(value.assembly),
            static_cast<unsigned long long>(value.target),static_cast<unsigned long long>(value.faceGenWrapper),static_cast<unsigned long long>(value.drawA18),
            value.appearanceSelector,unsigned(value.stable),unsigned(value.sourceLoadedMetadata),unsigned(value.sourceMatches));Log(prefix);
        sprintf_s(prefix,"ThumbnailObservation049 index=%u flags830To835=%u,%u,%u,%u,%u,%u",
            value.index,unsigned(value.flags830To835[0]),unsigned(value.flags830To835[1]),unsigned(value.flags830To835[2]),
            unsigned(value.flags830To835[3]),unsigned(value.flags830To835[4]),unsigned(value.flags830To835[5]));Log(prefix);
        const Face* copies[]{&value.candidate,&value.current,&value.descriptor};const char* labels[]{"candidate708","current258","descriptor870"};
        for(size_t i=0;i<3;i++){
            char line[768]{};const auto n=sprintf_s(line,"ThumbnailObservation049 index=%u %s=",value.index,labels[i]);
            if(n<0)continue;
            for(size_t j=0;j<FaceBytes;j++){line[n+j*2]=digits[(*copies[i])[j]>>4];line[n+j*2+1]=digits[(*copies[i])[j]&15];}
            line[n+FaceBytes*2]=0;Log(line);
        }
        const Model* models[]{&value.face,&value.body};const char* names[]{"face","body"};
        for(size_t i=0;i<2;i++){
            const auto& m=*models[i];char name[16]{};
            for(size_t j=0;j<9;j++)name[j]=m.name[j]>=32&&m.name[j]<=126?static_cast<char>(m.name[j]):'?';
            sprintf_s(prefix,"ThumbnailObservation049 index=%u role=%s name=%s category=%u part=0x%llx model=0x%llx resource=0x%llx context=0x%llx raw10=0x%llx raw660=0x%llx flag6A2=%u resourceFlag328=%u meshCount=%u meshTable=0x%llx streamTable=0x%llx",
                value.index,names[i],name,m.category,static_cast<unsigned long long>(m.part),static_cast<unsigned long long>(m.address),
                static_cast<unsigned long long>(m.resource),static_cast<unsigned long long>(m.context),static_cast<unsigned long long>(m.raw10),
                static_cast<unsigned long long>(m.raw660),unsigned(m.flag6A2),unsigned(m.resourceFlag328),m.meshCount,
                static_cast<unsigned long long>(m.meshTable),static_cast<unsigned long long>(m.streamTable));Log(prefix);
        }
        for(const auto& mesh:value.selected)for(size_t j=0;j<mesh.streamCount && j<2;j++){
            const auto& s=mesh.streams[j];
            sprintf_s(prefix,"ThumbnailObservation049 index=%u mesh=%u meshAddress=0x%llx sourceVertexCount=%u streamSlot=%u streamIndex=%u record=0x%llx stride=%u factor=%u offset=%u wrapper=0x%llx gpu=0x%llx wrapperBytes=%u",
                value.index,mesh.index,static_cast<unsigned long long>(mesh.address),mesh.vertexCount,static_cast<unsigned>(j),s.index,
                static_cast<unsigned long long>(s.record),s.stride,s.factor,s.offset,static_cast<unsigned long long>(s.wrapper),
                static_cast<unsigned long long>(s.gpu),s.wrapperBytes);Log(prefix);
        }
    }
}
