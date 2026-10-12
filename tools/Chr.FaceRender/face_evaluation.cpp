#include "face_evaluation.h"
#include "../Chr.FaceGen/runtime_data.h"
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
struct Scratch {
    std::array<float,130> coefficients{};
    std::array<float,5775> pre{},final{};
    std::array<std::uint8_t,7700> normals{};
    std::array<float,40> attachments{};
    std::array<std::uint8_t,25392> selected{};
};
static_assert(FacePacketV1::Bytes<=MaxFaceResultBytes,"Queue packet cap");
static_assert(FacePacketV1::SelectedPositions+FacePacketV1::SelectedBytes==FacePacketV1::Bytes,"Packet layout");
}

std::shared_ptr<const FaceCpuContext> FaceCpuContext::Create(const std::uint8_t* payload,std::size_t bytes) noexcept {
    std::uint64_t handle{};
    if(ChrFaceGenRuntimeCreateV1(ChrFaceGenRuntimeSchemaV1,payload,bytes,&handle)!=0) return {};
    auto* context=new(std::nothrow) FaceCpuContext(handle);
    if(!context) { ChrFaceGenRuntimeDestroyV1(handle);return {}; }
    // shared_ptr's pointer constructor deletes context if its allocation fails.
    try { return std::shared_ptr<const FaceCpuContext>(context); }
    catch(...) { return {}; }
}
FaceCpuContext::~FaceCpuContext() noexcept { ChrFaceGenRuntimeDestroyV1(handle_); }

FaceEvaluationStatus EvaluateFaceWork(std::shared_ptr<const FaceCpuContext> context,
    const FaceWorkItem& input,const FaceEvaluationEligibility& eligibility,FaceCompletedWork& out) noexcept {
    const auto& ticket=input.ticket;
    if(!context || !ticket || !ticket.attemptSerial || ticket.slot>=FaceWorkSlots ||
        !ticket.owner.editorEpoch || !ticket.owner.previewRevision || !ticket.owner.generationOrdinal ||
        ticket.slot!=eligibility.slot || !Equal(ticket.owner,eligibility.owner) || !Header(input.draft))
        return FaceEvaluationStatus::InvalidWork;
    if(eligibility.bodyResource!="fc_m_0000" || eligibility.faceResource!="FG_A_0100" || !Header(eligibility.resourceReference))
        return FaceEvaluationStatus::UnsupportedResources;
    // Admit controls and verified numeric material/body fields and RGB triplets.
    // Resource selectors and every other non-control byte remain pinned.
    if(!CompatibleGeneralFaceDraft(input.draft.data(),eligibility.resourceReference.data(),eligibility.verifiedHairStyles,eligibility.verifiedStyleVariants))
        return FaceEvaluationStatus::UnsupportedResources;
    try {
        auto scratch=std::make_unique<Scratch>();auto& s=*scratch;
        ChrFaceGenRuntimeOutputV1 descriptor{s.coefficients.data(),s.coefficients.size(),s.pre.data(),s.pre.size(),
            s.final.data(),s.final.size(),s.normals.data(),s.normals.size(),s.attachments.data(),s.attachments.size(),
            s.selected.data(),s.selected.size()};
        if(ChrFaceGenRuntimeEvaluateV1(context->handle_,input.draft.data(),input.draft.size(),ChrFaceGenRuntimeTypeA,
            &descriptor,sizeof(descriptor))!=0) return FaceEvaluationStatus::CpuRefused;
        FaceResultBytes bytes(FacePacketV1::Bytes);
        // Typed scratch avoids float-object lifetime/alignment assumptions about
        // vector<uint8_t>. Consumers likewise copy/decode fields rather than cast.
        std::memcpy(bytes.data()+FacePacketV1::Coefficients,s.coefficients.data(),sizeof(s.coefficients));
        std::memcpy(bytes.data()+FacePacketV1::PrePositions,s.pre.data(),sizeof(s.pre));
        std::memcpy(bytes.data()+FacePacketV1::FinalPositions,s.final.data(),sizeof(s.final));
        std::memcpy(bytes.data()+FacePacketV1::PackedNormals,s.normals.data(),sizeof(s.normals));
        std::memcpy(bytes.data()+FacePacketV1::Attachments,s.attachments.data(),sizeof(s.attachments));
        std::memcpy(bytes.data()+FacePacketV1::SelectedPositions,s.selected.data(),sizeof(s.selected));
        // Construct the const vector itself; no mutable alias is published.
        FaceCompletedWork result{ticket,std::make_shared<const FaceResultBytes>(std::move(bytes))};
        out=std::move(result);return FaceEvaluationStatus::Success;
    } catch(...) { return FaceEvaluationStatus::CpuRefused; }
}
} // namespace chr::render
