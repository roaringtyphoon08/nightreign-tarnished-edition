#pragma once
#include "face_eligibility.h"
// Original CPU worker bridge. No engine pointer, GPU object, file I/O or threads.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "face_work_queue.h"
#include <string_view>

namespace chr::render {
namespace FacePacketV1 {
inline constexpr std::size_t Coefficients=0, PrePositions=520, FinalPositions=23620;
inline constexpr std::size_t PackedNormals=46720, Attachments=54420, SelectedPositions=54580;
inline constexpr std::size_t Bytes=79972, SelectedBytes=25392;
}

// All fields are caller-supplied evidence, not a live actor validation performed
// by this component. The reference must belong to the exact admitted resource
// selection; controls and verified numeric material/body fields and RGB may vary.
struct FaceEvaluationEligibility {
    FaceOwnerKey owner{};
    std::uint32_t slot{};
    std::string_view bodyResource{},faceResource{};
    FaceDraft resourceReference{};
    bool verifiedHairStyles=false; // Caller proves the selected original hair owner separately.
    bool verifiedStyleVariants=false; // Caller proves loaded brow/lash name/layout/ownership.
    bool verifiedAppearanceVariants=false; // Exact face template/body resource and owner verified separately.
    bool verifiedCosmeticVariants=false; // Caller qualifies accessory morph and decal ownership separately.
};
enum class FaceEvaluationStatus { Success, InvalidWork, UnsupportedResources, CpuRefused };
class FaceCpuContext;
FaceEvaluationStatus EvaluateFaceWork(std::shared_ptr<const FaceCpuContext>,
    const FaceWorkItem&,const FaceEvaluationEligibility&,FaceCompletedWork& out) noexcept;

// Create once outside callbacks and share across preview workers. No raw handle
// escapes; a call retains context ownership through completion, even if the
// scheduler drops its reference. Keep the containing module loaded until done.
class FaceCpuContext final {
public:
    static std::shared_ptr<const FaceCpuContext> Create(const std::uint8_t*,std::size_t) noexcept;
    ~FaceCpuContext() noexcept;
    FaceCpuContext(const FaceCpuContext&)=delete;
    FaceCpuContext& operator=(const FaceCpuContext&)=delete;
private:
    explicit FaceCpuContext(std::uint64_t handle) noexcept:handle_(handle){}
    friend FaceEvaluationStatus EvaluateFaceWork(std::shared_ptr<const FaceCpuContext>,
        const FaceWorkItem&,const FaceEvaluationEligibility&,FaceCompletedWork&) noexcept;
    std::uint64_t handle_{};
};

// Success produces immutable owned packet bytes and preserves the input ticket.
// Any refusal leaves out unchanged. Does not Publish or retry: the scheduler
// must submit to FaceWorkQueue::Publish, which rejects stale generations.
} // namespace chr::render
