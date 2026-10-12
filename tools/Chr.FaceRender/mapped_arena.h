// Original bounded upload arena. Native entry/context verification belongs to
// the caller; this file contains no game addresses or installation code.
#pragma once
#include "buffer_upload.h"
#include <d3d12.h>

namespace chr::render {
#ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
constexpr std::uint32_t MaxMappedArenaBytes = 512u * 1024u * 1024u;
#else
constexpr std::uint32_t MaxMappedArenaBytes = 64u * 1024u * 1024u;
#endif
enum class ArenaState : std::uint32_t { Empty, Pending, Executing, Ready, Failed, Rejected };
enum class ArenaFailure : std::uint32_t {
    None, Capacity, FactoryMissing, FactoryStatus, WrapperMissing, WrapperRead,
    WrapperSize, ResourceMissing, ResourceDescription, HeapQuery, HeapDescription,
    GpuAddress, MapCall, MapPointer, CopyFault
};
enum class ArenaExecution : std::uint32_t { NotPending, Failed, Ready };
struct ArenaDiagnostics {
    ArenaState state;
    ArenaFailure failure;
    std::uint32_t requestedBytes, wrapperBytes, factoryCalls, mapCalls;
    std::uint32_t nativeStatus;
    HRESULT heapResult, mapResult;
    std::uint64_t resourceWidth, gpuAddress;
    std::uint32_t heapType, usedBytes, appendedSlices;
    D3D12_RESOURCE_DESC resourceDesc{};
    D3D12_HEAP_PROPERTIES heapProperties{};
    D3D12_HEAP_FLAGS heapFlags = D3D12_HEAP_FLAG_NONE;
};
struct ArenaSlice {
    void* wrapper = nullptr;
    std::uint32_t byteOffset = 0, byteCount = 0;
};

class MappedUploadArena {
public:
    MappedUploadArena() = default;
    MappedUploadArena(const MappedUploadArena&) = delete;
    MappedUploadArena& operator=(const MappedUploadArena&) = delete;
    // The arena object, genuine wrapper and mapping must remain alive until
    // process exit. Destruction deliberately does not Release or Unmap.
    // No reset, retry, reuse, or resource-retirement operation is provided.
    bool prepare(std::uint32_t capacity) noexcept;
    // Exactly once, only at a caller-proven native allocation context after
    // the original allocation succeeds. No claim of arbitrary thread safety.
    // Native/COM calls must be valid; their faults are not swallowed. Ready
    // proves allocation/Map validation, not actual GPU vertex consumption.
    ArenaExecution executePending(void* deviceLike, BufferFactory factory);
    ArenaState state() const noexcept { return state_.load(std::memory_order_acquire); }
    void* publishedBuffer() const noexcept;
    // Diagnostic retention access requires terminal initialization state.
    void* retainedBuffer() const noexcept;
    ID3D12Resource* retainedResource() const noexcept;
    void* retainedMapping() const noexcept;
    ArenaDiagnostics diagnostics() const noexcept;

    // Optional later CPU-worker use: source must be owned, stable and readable.
    // Nonblocking single-writer admission; false consumes no bytes unless a
    // copy fault occurs, which permanently closes this arena to new appends.
    // Writes once into fresh 16-byte-aligned slices; no reads from WC memory.
    // On success output is complete, SFENCE has run, and counters release-
    // publish. The caller must separately release-publish its immutable helper
    // after epoch validation. GPU readers may retain every previous slice.
    bool append(const void* source, std::uint32_t bytes, ArenaSlice& output) noexcept;
private:
    bool fail(ArenaFailure reason) noexcept;
    std::atomic<ArenaState> state_{ArenaState::Empty};
    std::atomic_flag writing_ = ATOMIC_FLAG_INIT;
    std::atomic<std::uint32_t> used_{0}, slices_{0};
    std::atomic<ArenaFailure> failure_{ArenaFailure::None};
    std::uint32_t capacity_ = 0, wrapperBytes_ = 0, calls_ = 0, maps_ = 0;
    std::uint32_t nativeStatus_ = 0, heapType_ = 0;
    HRESULT heapResult_ = E_PENDING, mapResult_ = E_PENDING;
    std::uint64_t width_ = 0, address_ = 0;
    void* wrapper_ = nullptr;
    ID3D12Resource* resource_ = nullptr;
    void* mapping_ = nullptr;
    D3D12_RESOURCE_DESC resourceDesc_{};
    D3D12_HEAP_PROPERTIES heapProperties_{};
    D3D12_HEAP_FLAGS heapFlags_ = D3D12_HEAP_FLAG_NONE;
};
} // namespace chr::render
