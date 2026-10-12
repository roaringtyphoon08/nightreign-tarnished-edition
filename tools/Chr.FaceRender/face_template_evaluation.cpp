#include "face_template_evaluation.h"
#include "../Chr.FaceGen/face_template_data.h"
#include <cstring>
#include <new>

namespace chr::render {
namespace {
bool Equal(FaceOwnerKey a,FaceOwnerKey b) noexcept {
    return a.editorEpoch==b.editorEpoch && a.previewRevision==b.previewRevision && a.generationOrdinal==b.generationOrdinal;
}
bool Header(const FaceDraft& face) noexcept {
    std::uint32_t version{},size{};
    std::memcpy(&version,face.data()+4,4);std::memcpy(&size,face.data()+8,4);
    return std::memcmp(face.data(),"FACE",4)==0 && version==4 && size==FaceDraftBytes;
}
bool ResourceName(std::string_view name,const char* prefix,std::uint32_t selector,std::uint32_t add) noexcept {
    if(name.size()!=9 || name.substr(0,5)!=prefix) return false;
    const auto number=selector+add;
    return name[5]==char('0'+number/1000) && name[6]==char('0'+number/100%10) &&
        name[7]==char('0'+number/10%10) && name[8]==char('0'+number%10);
}
static_assert(FaceTemplatePacketV1::SelectedPositions+FaceTemplatePacketV1::MaximumSelectedBytes<=MaxFaceResultBytes);
}

std::shared_ptr<const FaceTemplateCpuContext> FaceTemplateCpuContext::Create(std::uint32_t selector,
    const std::uint8_t* geometry,std::size_t geometryBytes,const std::uint8_t* coefficients,std::size_t coefficientBytes) noexcept {
    std::uint64_t handle{};
    if(ChrFaceGenFaceTemplateCreateV1(ChrFaceGenFaceTemplateSchemaV1,selector,geometry,geometryBytes,
        coefficients,coefficientBytes,&handle)!=0) return {};
    auto* context=new(std::nothrow) FaceTemplateCpuContext(handle,selector);
    if(!context) { ChrFaceGenFaceTemplateDestroyV1(handle);return {}; }
    try { return std::shared_ptr<const FaceTemplateCpuContext>(context); }
    catch(...) { return {}; }
}
FaceTemplateCpuContext::~FaceTemplateCpuContext() noexcept { ChrFaceGenFaceTemplateDestroyV1(handle_); }

FaceEvaluationStatus EvaluateFaceTemplateWork(std::shared_ptr<const FaceTemplateCpuContext> context,
    const FaceWorkItem& input,const FaceEvaluationEligibility& eligibility,std::uint32_t nativeBodyType,
    std::size_t selectedBytes,FaceCompletedWork& out) noexcept {
    const auto& ticket=input.ticket;
    if(!context || !ticket || !ticket.attemptSerial || ticket.slot>=FaceWorkSlots ||
        !ticket.owner.editorEpoch || !ticket.owner.previewRevision || !ticket.owner.generationOrdinal ||
        ticket.slot!=eligibility.slot || !Equal(ticket.owner,eligibility.owner) || !Header(input.draft))
        return FaceEvaluationStatus::InvalidWork;
    const auto selector=AppearanceSelector(input.draft.data());
    if(nativeBodyType>1 || !eligibility.verifiedAppearanceVariants || !Header(eligibility.resourceReference) ||
        !IsAppearanceSelector(selector) || context->selector()!=FaceTemplateSelector(selector) ||
        selectedBytes<25136 || selectedBytes>FaceTemplatePacketV1::MaximumSelectedBytes || selectedBytes%16 ||
        !ResourceName(eligibility.faceResource,"FG_A_",FaceTemplateSelector(selector),100) ||
        !ResourceName(eligibility.bodyResource,nativeBodyType==0?"fc_m_":"fc_f_",BodyShapeSelector(selector),0) ||
        !CompatibleGeneralFaceDraft(input.draft.data(),eligibility.resourceReference.data(),eligibility.verifiedHairStyles,
            eligibility.verifiedStyleVariants,true,eligibility.verifiedCosmeticVariants)) return FaceEvaluationStatus::UnsupportedResources;
    try {
        std::array<float,130> coefficients{};
        FaceResultBytes positions(selectedBytes);
        if(ChrFaceGenFaceTemplateEvaluateV1(context->handle_,input.draft.data(),input.draft.size(),nativeBodyType,
            coefficients.data(),coefficients.size(),positions.data(),positions.size())!=0) return FaceEvaluationStatus::CpuRefused;
        FaceResultBytes bytes(FaceTemplatePacketV1::SelectedPositions+selectedBytes);
        std::memcpy(bytes.data()+FaceTemplatePacketV1::Coefficients,coefficients.data(),sizeof(coefficients));
        std::memcpy(bytes.data()+FaceTemplatePacketV1::SelectedPositions,positions.data(),positions.size());
        FaceCompletedWork result{ticket,std::make_shared<const FaceResultBytes>(std::move(bytes))};
        out=std::move(result);return FaceEvaluationStatus::Success;
    } catch(...) { return FaceEvaluationStatus::CpuRefused; }
}
}
