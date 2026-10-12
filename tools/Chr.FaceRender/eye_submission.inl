// Called only after exact existing Eye selection. Unknown reads never affect forwarding.
EyeSubmissionCensus eyeSubmissionCensus;
EyeRasterCensus eyeRasterCensus;
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
bool eyeRasterObserveTestEnabled=false;
#endif
bool ReadEyeRaster(void* context,const EyeBindingMetadata& metadata,const Binding& binding,EyeRasterSample& out) noexcept {
    if(!context||!metadata.owner||!metadata.meshes[0]||!metadata.meshes[1]||metadata.meshes[0]==metadata.meshes[1])return false;
    const uint32_t index=binding.mesh==metadata.meshes[0]?0u:binding.mesh==metadata.meshes[1]?1u:2u;
    if(index>1)return false;
    __try {
        const auto address=reinterpret_cast<uintptr_t>(context),state=Read<uintptr_t>(address,0x120);
        if(!state)return false;
        EyeRasterSample value{};value.owner=metadata.owner;value.meshIndex=index;
        value.stateWord=Read<uint16_t>(state,0x10);value.flags=Read<uint32_t>(address,0x1a0);
        value.mode=Read<uint32_t>(address,0x1a4);value.selector=Read<uint32_t>(address,0x24);out=value;return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
void ObserveEyeRaster(const Patch* patch,const Binding& binding,void* context,void*) noexcept {
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
    if(!eyeRasterObserveTestEnabled)return; // Other tests use deliberately tiny synthetic render contexts.
#endif
    const auto* metadata=static_cast<const EyeBindingMetadata*>(patch->observationData);
    if(!metadata||(binding.mesh!=metadata->meshes[0]&&binding.mesh!=metadata->meshes[1]))return;
    EyeRasterSample sample{};
    if(ReadEyeRaster(context,*metadata,binding,sample))eyeRasterCensus.Record(sample);
    else eyeRasterCensus.Fault();
}
bool ReadEyeSubmission(const Submission& args,const EyeSubmissionOwner& owner,EyeSubmissionSample& out) noexcept {
    if(!owner||owner.model!=reinterpret_cast<uintptr_t>(args.model)||!args.context||!args.descriptor)return false;
    __try {
        const auto interfaceAddress=reinterpret_cast<uintptr_t>(args.resourceInterface);
        if(Read<uintptr_t>(owner.model)!=base+0x2c932b8||Read<uintptr_t>(owner.model,0x70)!=owner.resource||
           Read<uintptr_t>(interfaceAddress)!=base+0x2c93388||Read<uintptr_t>(interfaceAddress,8)!=owner.resource||
           Read<uintptr_t>(interfaceAddress,16)!=owner.sourceContext)return false;
        const auto descriptor=reinterpret_cast<uintptr_t>(args.descriptor);
        EyeSubmissionSample value{};value.owner=owner;
        value.pass=Read<uint32_t>(reinterpret_cast<uintptr_t>(args.context),0x114);
        value.dispatch=Read<uint8_t>(descriptor,8);value.dispatchD=Read<uint8_t>(descriptor,0xd);
        value.flagsOverride=Read<uintptr_t>(descriptor,0xc8);
        value.flags=Read<uint32_t>(value.flagsOverride?value.flagsOverride:owner.resource+0x338,0x38);
        value.table=Read<uintptr_t>(descriptor,0xb0);value.material=Read<uintptr_t>(descriptor,0x28);
        value.nativeHelper=Read<uintptr_t>(descriptor,0x30);
        out=value;return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
void FlushEyeSubmissionCensus() {
    // Existing worker only; fixed copy, no locks held across filesystem work.
    EyeSubmissionReport report{};if(!eyeSubmissionCensus.Copy(report)||!report.used)return;
    char text[1024];sprintf_s(text,"EyeSubmission rows=%llu overflow=%llu busy=%llu faults=%llu",
        static_cast<unsigned long long>(report.used),static_cast<unsigned long long>(report.overflow),
        static_cast<unsigned long long>(report.busy),static_cast<unsigned long long>(report.faults));Log(text);
    for(size_t i=0;i<report.used;++i){const auto& row=report.rows[i];const auto& s=row.sample;
        sprintf_s(text,"EyeSubmission domain=%u slot=%u generation=%llu binding=%llu model=0x%llx resource=0x%llx sourceContext=0x%llx pass=%u flags=0x%x dispatch=%u dispatchD=%u flagsOverride=0x%llx table=0x%llx material=0x%llx nativeHelper=0x%llx calls=%llu injections=%llu",
            s.owner.domain,s.owner.slot,static_cast<unsigned long long>(s.owner.generation),static_cast<unsigned long long>(s.owner.binding),
            static_cast<unsigned long long>(s.owner.model),static_cast<unsigned long long>(s.owner.resource),static_cast<unsigned long long>(s.owner.sourceContext),
            s.pass,s.flags,s.dispatch,s.dispatchD,static_cast<unsigned long long>(s.flagsOverride),static_cast<unsigned long long>(s.table),
            static_cast<unsigned long long>(s.material),static_cast<unsigned long long>(s.nativeHelper),
            static_cast<unsigned long long>(row.calls),static_cast<unsigned long long>(row.injections));Log(text);
    }
    EyeRasterReport raster{};if(!eyeRasterCensus.Copy(raster))return;
    sprintf_s(text,"EyeRaster rows=%llu overflow=%llu busy=%llu faults=%llu",
        static_cast<unsigned long long>(raster.used),static_cast<unsigned long long>(raster.overflow),
        static_cast<unsigned long long>(raster.busy),static_cast<unsigned long long>(raster.faults));Log(text);
    for(size_t i=0;i<raster.used;++i){const auto& row=raster.rows[i];const auto& s=row.sample;
        sprintf_s(text,"EyeRaster domain=%u slot=%u generation=%llu binding=%llu model=0x%llx resource=0x%llx mesh=%u flags=0x%x mode=%u selector=%u state=0x%x binds=%llu",
            s.owner.domain,s.owner.slot,static_cast<unsigned long long>(s.owner.generation),static_cast<unsigned long long>(s.owner.binding),
            static_cast<unsigned long long>(s.owner.model),static_cast<unsigned long long>(s.owner.resource),s.meshIndex,s.flags,s.mode,s.selector,
            unsigned(s.stateWord),static_cast<unsigned long long>(row.binds));Log(text);
    }
}
