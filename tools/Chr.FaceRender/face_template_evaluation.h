#pragma once
#include "face_evaluation.h"
#include "appearance_selection.h"

namespace chr::render {
namespace FaceTemplatePacketV1 {
inline constexpr std::size_t Coefficients=0,SelectedPositions=528,MaximumSelectedBytes=26512;
}
class FaceTemplateCpuContext final {
public:
    static std::shared_ptr<const FaceTemplateCpuContext> Create(std::uint32_t selector,
        const std::uint8_t* geometry,std::size_t geometryBytes,
        const std::uint8_t* coefficients,std::size_t coefficientBytes) noexcept;
    ~FaceTemplateCpuContext() noexcept;
    FaceTemplateCpuContext(const FaceTemplateCpuContext&)=delete;
    FaceTemplateCpuContext& operator=(const FaceTemplateCpuContext&)=delete;
    std::uint32_t selector() const noexcept { return selector_; }
private:
    FaceTemplateCpuContext(std::uint64_t handle,std::uint32_t selector) noexcept:handle_(handle),selector_(selector){}
    friend FaceEvaluationStatus EvaluateFaceTemplateWork(std::shared_ptr<const FaceTemplateCpuContext>,
        const FaceWorkItem&,const FaceEvaluationEligibility&,std::uint32_t,std::size_t,FaceCompletedWork&) noexcept;
    std::uint64_t handle_{};std::uint32_t selector_{};
};
FaceEvaluationStatus EvaluateFaceTemplateWork(std::shared_ptr<const FaceTemplateCpuContext>,
    const FaceWorkItem&,const FaceEvaluationEligibility&,std::uint32_t nativeBodyType,
    std::size_t selectedBytes,FaceCompletedWork& output) noexcept;
}
