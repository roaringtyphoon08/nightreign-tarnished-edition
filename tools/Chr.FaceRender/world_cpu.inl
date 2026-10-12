#ifdef CHR_FACE_RENDER_WORLD_EYE_TRANSFORM
// The engine's pre-transformed eye shader expects world-space positions. The bundle therefore reserves a small rotating
// set of destination slots per eye mesh; WORLD draws fill the next slot with model-space positions times the staged matrix.
constexpr uint32_t WorldEyeRingSlots=32;
struct WorldEyeRingLayout {uint32_t ringBase,stride,total;};
inline WorldEyeRingLayout WorldEyeLayout(const StyleBindingRecord& eye,uint64_t baseCount) noexcept {
    uint32_t stride=0;for(uint32_t i=0;i<eye.meshCount;++i){const uint32_t bytes=(eye.meshes[i].vertexCount*12u+15u)&~15u;if(bytes>stride)stride=bytes;}
    const uint32_t ringStart=static_cast<uint32_t>((baseCount+15u)&~15ull);
    return {ringStart,stride,static_cast<uint32_t>(ringStart+uint64_t(eye.meshCount)*WorldEyeRingSlots*stride)};
}
#endif
// Original WORLD-only owned CPU bundle evaluator and immutable plan builder.
// Includes no engine reads, main-editor queue admission, thumbnail marker/proof,
// allocation calls, publication or lifecycle callbacks.
bool EvaluateWorldBundle(const WorldSnapshot& snapshot,chr::render::world::WorkTicket ticket,std::vector<uint8_t>& bytes) noexcept {
    if(!ticket||!WorldSnapshotContract(snapshot))return false;
    try {
        const auto& identity=snapshot.geometry;const auto* face=FindFaceTemplate(FaceTemplateSelector(identity.appearanceSelector));
        const auto* body=FindBodyShape(identity.bodyType,identity.bodySelector);
        const auto* brow=FindStyle(3,identity.brow.selector);const auto* lash=FindStyle(7,identity.lash.selector);
        const auto* eye=FindStyle(2,identity.eye.selector);const auto* accessory=FindStyle(5,identity.accessory.selector);
        if(!face||!body||!brow||!lash||!eye||!accessory||identity.appearanceSelector!=snapshot.lifecycle.appearanceSelector||
            identity.bodyType!=snapshot.owner.bodyType||face->meshCount!=identity.resourceMeshCount)return false;
        FaceWorkItem work{};work.draft=snapshot.owner.face;
        // Pure evaluator key normalization is not a registration in the editor
        // registry or any of its four work slots. WORLD ticket owns publication.
        work.ticket={{ticket.owner.epoch,1,ticket.owner.bindingSerial},ticket.owner.bindingSerial,ticket.draftSerial,ticket.attemptSerial,0};
        FaceEvaluationEligibility eligibility{work.ticket.owner,0,body->narrowName,face->narrowName,{}};
        memcpy(eligibility.resourceReference.data(),chr_face_source::kReferenceFaceBytes,FaceDraftBytes);
        eligibility.verifiedAppearanceVariants=eligibility.verifiedHairStyles=eligibility.verifiedStyleVariants=eligibility.verifiedCosmeticVariants=true;
        FaceCompletedWork output{};FaceEvaluationStatus status;
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
        if(generalTemplateEvaluationTestHook)status=generalTemplateEvaluationTestHook(
            generalFaceTemplates[FaceTemplateIndex(face->selector)],work,eligibility,identity.bodyType,face->positionBytes,output);
        else
#endif
        status=EvaluateFaceTemplateWork(generalFaceTemplates[FaceTemplateIndex(face->selector)],work,eligibility,identity.bodyType,face->positionBytes,output);
        if(status!=FaceEvaluationStatus::Success||!output.bytes||output.bytes->size()!=FaceTemplatePacketV1::SelectedPositions+face->positionBytes)return false;
        std::array<float,130> coefficients{};memcpy(coefficients.data(),output.bytes->data()+FaceTemplatePacketV1::Coefficients,sizeof(coefficients));
        const StyleBindingRecord* records[]{brow,lash,eye,accessory
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
            ,FindStyle(4,identity.beard.selector)
#endif
        };uint32_t offsets[std::size(records)]{};uint64_t count=face->positionBytes;
        for(size_t i=0;i<std::size(records);++i){if(!records[i])return false;offsets[i]=static_cast<uint32_t>(count);count+=records[i]->positionBytes;}
        if(!count||count>GeneralBundleCapacity)return false;
#ifdef CHR_FACE_RENDER_WORLD_EYE_TRANSFORM
        count=WorldEyeLayout(*eye,count).total;
#endif
        std::vector<uint8_t> result(static_cast<size_t>(count));memcpy(result.data(),output.bytes->data()+FaceTemplatePacketV1::SelectedPositions,face->positionBytes);
        for(size_t i=0;i<std::size(records);++i){const auto* record=records[i];if(!record->meshCount)continue;
            const auto context=StyleContext(record->family,record->selector);if(!context)return false;int evaluated;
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
#ifdef CHR_FACE_RENDER_EYE_INFLATE_DIAG
            // Visibility experiment only: scale each WORLD eyeball 30x about its centroid. Never packaged as a fix.
            if(record->family==2)for(size_t m=0;m<record->meshCount;++m){
                const auto& spec=record->meshes[m];const uint64_t begin=uint64_t(offsets[i])+spec.targetOffset,bytesUsed=uint64_t(spec.vertexCount)*12;
                if(!spec.vertexCount||begin+bytesUsed>result.size())continue;
                float c[3]{};for(uint32_t v=0;v<spec.vertexCount;++v){float p[3];memcpy(p,result.data()+begin+v*12,12);for(int a=0;a<3;++a)c[a]+=p[a];}
                for(int a=0;a<3;++a)c[a]/=static_cast<float>(spec.vertexCount);
                for(uint32_t v=0;v<spec.vertexCount;++v){float p[3];memcpy(p,result.data()+begin+v*12,12);for(int a=0;a<3;++a)p[a]=c[a]+(p[a]-c[a])*30.0f;memcpy(result.data()+begin+v*12,p,12);}
            }
#endif
        }
        bytes=std::move(result);return true;
    } catch(...){return false;} // Owned C++ computation only; no native call inside.
}
bool BuildWorldPatch(const WorldSnapshot& snapshot,const ArenaSlice& slice,Patch& patch) noexcept {
    if(!WorldSnapshotContract(snapshot)||patch.enabled.load(std::memory_order_acquire))return false;
    const auto& identity=snapshot.geometry;const auto* face=FindFaceTemplate(FaceTemplateSelector(identity.appearanceSelector));
    const StyleBindingRecord* records[]{FindStyle(3,identity.brow.selector),FindStyle(7,identity.lash.selector),FindStyle(2,identity.eye.selector),FindStyle(5,identity.accessory.selector)
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
        ,FindStyle(4,identity.beard.selector)
#endif
    };
    if(!face||!face->meshes||!slice.wrapper||slice.byteOffset%16||face->meshCount!=identity.resourceMeshCount)return false;
    uint32_t offsets[std::size(records)]{};uint64_t count=face->positionBytes;
    for(size_t i=0;i<std::size(records);++i){if(!records[i]||records[i]->meshCount>4)return false;offsets[i]=static_cast<uint32_t>(count);count+=records[i]->positionBytes;}
#ifdef CHR_FACE_RENDER_WORLD_EYE_TRANSFORM
    const auto eyeLayout=WorldEyeLayout(*records[2],count);
    if(count>GeneralBundleCapacity||eyeLayout.total!=slice.byteCount||uint64_t(slice.byteOffset)+eyeLayout.total>GeneralArenaBytes())return false;
#else
    if(count!=slice.byteCount||count>GeneralBundleCapacity||uint64_t(slice.byteOffset)+count>GeneralArenaBytes())return false;
#endif
    Patch plan;plan.bind=&BindingHook;plan.count=4;
    for(size_t i=0;i<4;++i){const auto index=face->selectedMesh[i];if(index>=face->meshCount)return false;
        const auto& mesh=identity.meshes[index];const auto& source=face->meshes[index];
        plan.bindings[i]={reinterpret_cast<void*>(mesh.mesh),reinterpret_cast<void*>(mesh.streams[0].record),source.offset[0],0,
            slice.wrapper,GeneralArenaBytes(),slice.byteOffset+face->targetOffsets[i],source.vertexCount};
    }
    const BrowIdentity* children[]{&identity.brow,&identity.lash,&identity.eye,&identity.accessory
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
        ,&identity.beard
#endif
    };
    for(size_t k=0;k<std::size(records);++k)for(size_t i=0;i<records[k]->meshCount;++i){if(plan.count==MaxMeshes)return false;
#ifdef CHR_FACE_RENDER_WORLD_EYE_NATIVE_DIAG
        // Diagnostic only: the WORLD eye draw uses the engine's pre-transformed (Trans) shader, which expects world-space
        // positions. Leave eye streams to the engine to test whether native eyes draw in place.
        if(k==2)continue;
#endif
        const auto& mesh=children[k]->meshes[i];const auto& source=records[k]->meshes[i];
        plan.bindings[plan.count++]={reinterpret_cast<void*>(mesh.mesh),reinterpret_cast<void*>(mesh.streams[0].record),source.sourceOffset,0,
            slice.wrapper,GeneralArenaBytes(),slice.byteOffset+offsets[k]+source.targetOffset,source.vertexCount};
#ifdef CHR_FACE_RENDER_WORLD_EYE_TRANSFORM
        if(k==2){auto& bound=plan.bindings[plan.count-1];bound.ringByteOffset=slice.byteOffset+eyeLayout.ringBase+static_cast<uint32_t>(i)*WorldEyeRingSlots*eyeLayout.stride;
            bound.ringSlots=WorldEyeRingSlots;bound.ringStride=eyeLayout.stride;}
#endif
    }
    if(!ValidatePlan(plan))return false;
    // Failed validation leaves the unpublished caller patch unchanged. Caller
    // chooses retained-helper policy and enables only after current-ticket check.
    patch.bind=plan.bind;patch.count=plan.count;memcpy(patch.bindings,plan.bindings,sizeof(plan.bindings));return true;
}
