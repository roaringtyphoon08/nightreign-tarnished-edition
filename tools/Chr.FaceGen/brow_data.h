#pragma once
#include <cstddef>
#include <cstdint>

// Original CPU-only adapter for the pinned private FG_A_2003 dataset. Neither
// this API nor TypeA0 establishes live model ownership or GPU stream identity.
inline constexpr std::uint32_t ChrFaceGenBrowSchemaV1 = 1;
inline constexpr std::uint32_t ChrFaceGenBrowTypeA = 0;
inline constexpr std::size_t ChrFaceGenBrowCoefficientCountV1 = 130;
inline constexpr std::size_t ChrFaceGenBrowPositionBytesV1 = 12320;

// Four immutable contexts maximum. Copies and validates the complete pinned
// payload before admitting a handle. Handles are never reused in process life.
// Returns0 on success,1 on refusal; outHandle remains unchanged on refusal.
extern "C" __declspec(dllexport) int ChrFaceGenBrowCreateV1(
    std::uint32_t schemaVersion, const std::uint8_t* payload,
    std::size_t payloadBytes, std::uint64_t* outHandle) noexcept;

// Caller supplies the same130 coefficients used by the face's accepted draft.
// All80 geometry coefficients are consumed;50 texture coefficients are checked
// for finiteness, then left to the native material path. Exact F2TR gathers are
// packed as mesh0:1368 bytes at0, mesh1:10944 bytes at1376, with8 zero padding
// bytes. One surface Z reflection, no fitting or additional coordinate changes.
// Pointer ranges must remain valid for the bounded call. Inputs and output must
// be disjoint. Thread-safe contexts; caller serializes access to its own output.
// Output remains unchanged on refusal. No file, game, process or graphics calls.
extern "C" __declspec(dllexport) int ChrFaceGenBrowEvaluateV1(
    std::uint64_t handle, const float* coefficients, std::size_t coefficientCount,
    std::uint32_t bodyType, std::uint8_t* positions, std::size_t positionBytes) noexcept;

// Entered evaluations retain context ownership. Missing/stale handle returns1.
extern "C" __declspec(dllexport) int ChrFaceGenBrowDestroyV1(std::uint64_t handle) noexcept;
