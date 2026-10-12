#pragma once
#include <cstddef>
#include <cstdint>

// Original CPU-only interface. This does not establish live actor eligibility.
// Caller must independently prove the owner uses fc_m_0000 and FG_A_0100.
inline constexpr std::uint32_t ChrFaceGenRuntimeSchemaV1 = 1;
inline constexpr std::uint32_t ChrFaceGenRuntimeTypeA = 0;

// ABI version1, x64: six pointer/count pairs, 96bytes. Counts are elements,
// except byte buffers. All six output ranges must be disjoint and valid.
struct ChrFaceGenRuntimeOutputV1 {
    float* coefficients; std::size_t coefficientCount;       //130float32
    float* prePositions; std::size_t prePositionCount;       //5775float32
    float* finalPositions; std::size_t finalPositionCount;   //5775float32
    std::uint8_t* packedNormals; std::size_t packedNormalBytes; //7700bytes
    float* attachments; std::size_t attachmentCount;         //40float32
    std::uint8_t* selectedPositions; std::size_t selectedPositionBytes; //25392bytes
};

// 0success,1refusal. On refusal outHandle/output buffers remain unchanged.
// Input pointers must be valid for supplied bounded lengths throughout a call.
// Four immutable contexts maximum; handles never reused during process life.
extern "C" __declspec(dllexport) int ChrFaceGenRuntimeCreateV1(
    std::uint32_t schemaVersion, const std::uint8_t* payload,
    std::size_t payloadBytes, std::uint64_t* outHandle) noexcept;

// Thread-safe CPU evaluation. Scratch results are committed only on success.
// Caller must serialize access to the same output buffers, and never use this
// synchronous evaluator in a frame-critical callback. No file/engine/GPU calls.
extern "C" __declspec(dllexport) int ChrFaceGenRuntimeEvaluateV1(
    std::uint64_t handle, const std::uint8_t* face, std::size_t faceBytes,
    std::uint32_t bodyType, const ChrFaceGenRuntimeOutputV1* output,
    std::size_t outputStructBytes) noexcept;

// Removes future access; already-entered evaluations retain context ownership.
// A missing/stale handle returns1. No game/graphics resources are involved.
extern "C" __declspec(dllexport) int ChrFaceGenRuntimeDestroyV1(std::uint64_t handle) noexcept;
