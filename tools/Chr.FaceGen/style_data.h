#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace chr::facegen {
// Original metadata contract. The registry is generated from private, pinned
// owned-game data; it is not a distributed asset or proof of live GPU identity.
struct StyleSectionV1 { std::uint32_t offset,count,scalarBytes; };
struct StyleMeshV1 {
    std::uint32_t meshIndex,vertexCount,gatherFirst,targetByteOffset,byteCount;
};
struct StyleRecordV1 {
    std::uint32_t family,selector,payloadBytes,vertexCount,meshCount,positionBytes;
    std::array<std::uint8_t,32> payloadSha;
    std::array<StyleSectionV1,6> sections;
    // Private compiled metadata only; never passed through the extern ABI.
    // Legacy two-mesh aggregate registries zero-initialize the remaining rows.
    std::array<StyleMeshV1,4> meshes;
};
static_assert(sizeof(StyleRecordV1)==208,"Private style metadata layout differs");
}

inline constexpr std::uint32_t ChrFaceGenStyleSchemaV1=1;
inline constexpr std::uint32_t ChrFaceGenStyleEyeFamilyV1=2;
inline constexpr std::uint32_t ChrFaceGenStyleEyebrowFamilyV1=3;
inline constexpr std::uint32_t ChrFaceGenStyleBeardFamilyV1=4;
inline constexpr std::uint32_t ChrFaceGenStyleAccessoryFamilyV1=5;
inline constexpr std::uint32_t ChrFaceGenStyleEyelashFamilyV1=7;
inline constexpr std::uint32_t ChrFaceGenStyleTypeAV1=0;
inline constexpr std::size_t ChrFaceGenStyleCoefficientCountV1=130;
inline constexpr std::size_t ChrFaceGenStyleMaximumContextsV1=32;
// Only the pinned34-record beard registry uses this larger process bound.
// Existing19/20/23-record builds retain their original32-context behavior.
inline constexpr std::size_t ChrFaceGenStyleBeardMaximumContextsV1=64;

// Copies and validates the exact registry-pinned payload. Brow/lash selector0 is
// refused: the caller handles the original empty resource without a CPU model.
// Four-byte family/selector arguments identify eye2, eyebrow3, beard4,
// accessory5 or eyelash7. Eye0 is nonempty; accessory0 and beard0 are empty and
// refused by this CPU API. Only the pinned beard registry admits beard1..11,
// preserving all original1..4-mesh layouts. Accessory admits only1,2,10. Handles
// are monotonically assigned and never reused during process life. Return0 on
// success,1 on refusal; outHandle remains unchanged on refusal.
extern "C" __declspec(dllexport) int ChrFaceGenStyleCreateV1(
    std::uint32_t schemaVersion,std::uint32_t family,std::uint32_t selector,
    const std::uint8_t* payload,std::size_t payloadBytes,std::uint64_t* outHandle) noexcept;

// CPU only, all80 geometry coefficients from the caller's exact130 coefficient
// result. One surface reflection, then exact registry mesh gathers with zero
// alignment padding. No fitting, normals/skin/material application or game/GPU
// calls. Buffer pointers must be valid for their lengths throughout the call;
// input/output ranges must be disjoint. The output length must equal the chosen
// record's positionBytes. Complete output remains unchanged on any refusal.
// Shared immutable contexts are thread safe; callers own/serialize outputs.
extern "C" __declspec(dllexport) int ChrFaceGenStyleEvaluateV1(
    std::uint64_t handle,const float* coefficients,std::size_t coefficientCount,
    std::uint32_t bodyType,std::uint8_t* positions,std::size_t positionBytes) noexcept;

// Entered evaluations retain shared ownership after Destroy. Late destruction
// is supported while this module remains loaded. Missing/stale handle returns1.
extern "C" __declspec(dllexport) int ChrFaceGenStyleDestroyV1(std::uint64_t handle) noexcept;
