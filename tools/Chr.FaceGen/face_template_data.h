#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

inline constexpr std::uint32_t ChrFaceGenFaceTemplateSchemaV1=1;
struct ChrFaceGenFaceTemplateSectionV1 { std::uint32_t offset,count,scalarBytes; };
struct ChrFaceGenFaceTemplateRecordV1 {
    std::uint32_t selector,vertexCount,payloadBytes,positionBytes;
    std::array<ChrFaceGenFaceTemplateSectionV1,6> sections;
    std::array<std::uint8_t,32> sha256;
};
// CPU-only immutable dataset API. Private metadata comes from the build's
// pinned face_template_manifest.h, never from a caller-selected record.
// Payloads and pointers must remain valid and unchanged during each call.
// All outputs remain untouched on refusal (return1); success returns0.
extern "C" __declspec(dllexport) int ChrFaceGenFaceTemplateCreateV1(
    std::uint32_t schema,std::uint32_t faceSelector,
    const std::uint8_t* geometryPayload,std::size_t geometryBytes,
    const std::uint8_t* coefficientPayload,std::size_t coefficientBytes,
    std::uint64_t* outHandle) noexcept;
// Native bodyType0/1 is validated but does not replace FACE's gender control.
// Caller proves actual actor/resource ownership separately. FACE and both
// output ranges must be disjoint; counts are130floats and exact selected bytes.
// Not for frame-critical callbacks. No engine, graphics or filesystem calls.
extern "C" __declspec(dllexport) int ChrFaceGenFaceTemplateEvaluateV1(
    std::uint64_t handle,const std::uint8_t* face,std::size_t faceBytes,
    std::uint32_t nativeBodyType,float* coefficients,std::size_t coefficientCount,
    std::uint8_t* positions,std::size_t positionBytes) noexcept;
// Invalidates future calls; already-entered evaluations retain shared ownership.
// Up to32live contexts, monotonic handles, persistent late-CRT-safe registry.
extern "C" __declspec(dllexport) int ChrFaceGenFaceTemplateDestroyV1(std::uint64_t handle) noexcept;
