#pragma once
// Original optional CPU-output evidence. This component never receives engine
// objects, mapped GPU memory or a pointer derived from a native actor.
#include <array>
#include <cstddef>
#include <cstdint>

namespace chr::render::thumbnail {
using ProofDigest=std::array<std::uint8_t,32>;
struct CpuProofV1 {
    ProofDigest draft{},coefficients{},facePositions{},bundle{};
    std::uint32_t faceBytes{},bundleBytes{};
    bool available=false;
};
inline constexpr std::size_t ProofCoefficientCount=130;
inline constexpr std::size_t ProofDraftBytes=288;
inline constexpr std::size_t ProofMaximumFaceBytes=26512;
inline constexpr std::size_t ProofMaximumBundleBytes=108352
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
    +101696
#endif
    ;
// Owned, stable, readable CPU buffers only. SHA256 consumes bytes without
// editing them. A validation/provider refusal leaves output unchanged. A failed
// proof is diagnostic only: callers must not change geometry or admission.
bool BuildCpuProofV1(const std::array<std::uint8_t,ProofDraftBytes>& draft,
    const float* coefficients,std::size_t coefficientCount,
    const std::uint8_t* bundle,std::size_t bundleBytes,
    std::size_t faceBytes,CpuProofV1& output) noexcept;
void ProofHex(const ProofDigest&,char (&output)[65]) noexcept;
} // namespace chr::render::thumbnail
