// Original worker-only bundle evaluation. Inputs/outputs are owned; no engine
// pointer is dereferenced. Reuses the accepted immutable CPU contexts.
bool EvaluateThumbnailBundle(const Identity& identity,const FaceDraft& draft,
    chr::render::thumbnail::Ticket ticket,std::vector<uint8_t>& bytes
#ifdef CHR_FACE_RENDER_THUMBNAIL_PROOF
    ,chr::render::thumbnail::CpuProofV1* proof=nullptr
#endif
#ifdef CHR_FACE_RENDER_THUMBNAIL_MARKER
    ,bool* markerApplied=nullptr
#endif
    ) noexcept {
    try {
        const auto* face=FindFaceTemplate(FaceTemplateSelector(identity.appearanceSelector));
        const auto* body=FindBodyShape(identity.bodyType,identity.bodySelector);
        const auto* brow=FindStyle(3,identity.brow.selector);const auto* lash=FindStyle(7,identity.lash.selector);
        const auto* eye=FindStyle(2,identity.eye.selector);const auto* accessory=FindStyle(5,identity.accessory.selector);
        if(!face||!body||!brow||!lash||!eye||!accessory||!ticket)return false;
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
        const auto* beard=FindStyle(4,identity.beard.selector);if(!beard)return false;
#endif
        FaceWorkItem work{};work.draft=draft;
        // Independent batch ownership. Slot0 is a normalized pure evaluator
        // argument, never a registration in the four main FaceWorkQueue slots.
        work.ticket={{ticket.epoch,1,ticket.bindingSerial},ticket.bindingSerial,1,1,0};
        FaceEvaluationEligibility eligibility{work.ticket.owner,0,body->narrowName,face->narrowName,{}};
        memcpy(eligibility.resourceReference.data(),chr_face_source::kReferenceFaceBytes,FaceDraftBytes);
        eligibility.verifiedAppearanceVariants=true;eligibility.verifiedHairStyles=true;
        eligibility.verifiedStyleVariants=true;eligibility.verifiedCosmeticVariants=true;
        FaceCompletedWork output{};FaceEvaluationStatus status;
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
        if(generalTemplateEvaluationTestHook)status=generalTemplateEvaluationTestHook(
            generalFaceTemplates[FaceTemplateIndex(face->selector)],work,eligibility,identity.bodyType,face->positionBytes,output);
        else
#endif
        status=EvaluateFaceTemplateWork(generalFaceTemplates[FaceTemplateIndex(face->selector)],work,eligibility,
            identity.bodyType,face->positionBytes,output);
        if(status!=FaceEvaluationStatus::Success||!output.bytes||output.bytes->size()!=FaceTemplatePacketV1::SelectedPositions+face->positionBytes)return false;
        std::array<float,130> coefficients{};memcpy(coefficients.data(),output.bytes->data()+FaceTemplatePacketV1::Coefficients,sizeof(coefficients));
        const uint32_t browOffset=face->positionBytes,lashOffset=browOffset+brow->positionBytes;
        const uint32_t eyeOffset=lashOffset+lash->positionBytes,accessoryOffset=eyeOffset+eye->positionBytes;
        const uint32_t beardOffset=accessoryOffset+accessory->positionBytes;
        const uint32_t count=beardOffset
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
            +beard->positionBytes
#endif
            ;
        if(!count||count>GeneralBundleCapacity)return false;
        std::vector<uint8_t> result(count);memcpy(result.data(),output.bytes->data()+FaceTemplatePacketV1::SelectedPositions,face->positionBytes);
        const StyleBindingRecord* records[]{brow,lash,eye,accessory
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
            ,FindStyle(4,identity.beard.selector)
#endif
        };const uint32_t offsets[]{browOffset,lashOffset,eyeOffset,accessoryOffset
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
            ,beardOffset
#endif
        };
        for(size_t i=0;i<std::size(records);i++){
            const auto* record=records[i];if(!record)return false;if(!record->meshCount)continue;
            const auto context=StyleContext(record->family,record->selector);if(!context)return false;
            int evaluated;
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
            auto hook=record->family==2?generalEyeEvaluationTestHook:record->family==3?generalBrowEvaluationTestHook:
                record->family==7?generalLashEvaluationTestHook:
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
                record->family==4?generalBeardEvaluationTestHook:
#endif
                generalAccessoryEvaluationTestHook;
            if(hook)evaluated=hook(context,coefficients.data(),130,0,result.data()+offsets[i],record->positionBytes);
            else
#endif
            evaluated=ChrFaceGenStyleEvaluateV1(context,coefficients.data(),130,0,result.data()+offsets[i],record->positionBytes);
            if(evaluated)return false;
        }
#ifdef CHR_FACE_RENDER_THUMBNAIL_MARKER
        bool applied=false;
        if(chr::render::thumbnail::MarkerScopeV1(ticket.index,identity.bodyType,identity.appearanceSelector)&&
            brow->meshCount==2&&lash->meshCount==1&&eye->meshCount==2){
            std::array<chr::render::thumbnail::MarkerSpanV1,9> spans{};bool exact=true;
            for(size_t i=0;i<4;++i){const auto index=face->selectedMesh[i];
                if(index>=face->meshCount){exact=false;break;}
                spans[i]={face->targetOffsets[i],face->meshes[index].vertexCount};
            }
            size_t cursor=4;
            for(size_t k=0;k<3;++k)for(size_t i=0;i<records[k]->meshCount;++i){
                const auto& mesh=records[k]->meshes[i];spans[cursor++]={offsets[k]+mesh.targetOffset,mesh.vertexCount};
            }
            if(exact&&cursor==spans.size())applied=chr::render::thumbnail::ApplyThumbnailMarkerV1(result.data(),result.size(),spans);
        }
        if(markerApplied)*markerApplied=applied;
        // A rejected diagnostic preserves and publishes the ordinary bundle.
        // Hashing below describes the actual marked or unmarked output.
#endif
#ifdef CHR_FACE_RENDER_THUMBNAIL_PROOF
        if(proof){
            chr::render::thumbnail::CpuProofV1 value{};
            // This is owned CPU memory, before append. Never hash WC GPU memory.
            chr::render::thumbnail::BuildCpuProofV1(draft,coefficients.data(),coefficients.size(),result.data(),result.size(),face->positionBytes,value);
            *proof=value; // Diagnostic unavailability cannot affect geometry success.
        }
#endif
        bytes=std::move(result);return true;
    } catch(...){return false;} // Only owned C++ evaluation/allocation; no engine call is inside this guard.
}
bool BuildThumbnailPatch(const Identity& identity,const ArenaSlice& slice,Patch& patch) noexcept {
    const auto* face=FindFaceTemplate(FaceTemplateSelector(identity.appearanceSelector));
    const auto* brow=FindStyle(3,identity.brow.selector);const auto* lash=FindStyle(7,identity.lash.selector);
    const auto* eye=FindStyle(2,identity.eye.selector);const auto* accessory=FindStyle(5,identity.accessory.selector);
    if(!face||!brow||!lash||!eye||!accessory||!slice.wrapper||slice.byteOffset%16)return false;
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
    if(!FindStyle(4,identity.beard.selector))return false;
#endif
    const uint32_t offsets[]{face->positionBytes,face->positionBytes+brow->positionBytes,
        face->positionBytes+brow->positionBytes+lash->positionBytes,face->positionBytes+brow->positionBytes+lash->positionBytes+eye->positionBytes};
    if(slice.byteCount!=offsets[3]+accessory->positionBytes
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
        +FindStyle(4,identity.beard.selector)->positionBytes
#endif
        ||uint64_t(slice.byteOffset)+slice.byteCount>GeneralArenaBytes())return false;
    patch.bind=&BindingHook;patch.count=4;
    for(size_t i=0;i<4;i++){
        const auto index=face->selectedMesh[i];const auto& mesh=identity.meshes[index];const auto& source=face->meshes[index];
        patch.bindings[i]={reinterpret_cast<void*>(mesh.mesh),reinterpret_cast<void*>(mesh.streams[0].record),source.offset[0],0,
            slice.wrapper,GeneralArenaBytes(),slice.byteOffset+face->targetOffsets[i],source.vertexCount};
    }
    const StyleBindingRecord* records[]{brow,lash,eye,accessory
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
        ,FindStyle(4,identity.beard.selector)
#endif
    };const BrowIdentity* children[]{&identity.brow,&identity.lash,&identity.eye,&identity.accessory
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
        ,&identity.beard
#endif
    };
    for(size_t k=0;k<std::size(records);k++)for(size_t i=0;i<records[k]->meshCount;i++){
        const auto& mesh=children[k]->meshes[i];const auto& source=records[k]->meshes[i];
        if(patch.count==MaxMeshes)return false;
        patch.bindings[patch.count++]={reinterpret_cast<void*>(mesh.mesh),reinterpret_cast<void*>(mesh.streams[0].record),source.sourceOffset,0,
            slice.wrapper,GeneralArenaBytes(),slice.byteOffset+(k==4?offsets[3]+accessory->positionBytes:offsets[k])+source.targetOffset,source.vertexCount};
    }
    return ValidatePlan(patch); // Caller publishes/enables after current-epoch validation.
}
