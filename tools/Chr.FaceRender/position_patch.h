// Original position-only adapter contract. No game hooks or engine addresses.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace chr::render {
constexpr std::size_t MaxMeshes = 64;
struct Descriptor {
    std::uint32_t streamIndex, byteOffset, instanceIndex, reserved;
    const void* streamRecord;
    const void* mesh;
    const void* unknown;
};
static_assert(sizeof(Descriptor) == 0x28);
static_assert(offsetof(Descriptor, streamRecord) == 0x10);
static_assert(offsetof(Descriptor, mesh) == 0x18);

using Bind = void (*)(void* cache, std::uint32_t slot, std::uint32_t count,
    void* const* buffers, const std::uint32_t* strides, const std::uint32_t* offsets);
struct Binding {
    // Match identities only. A deferred callback never dereferences these.
    const void* mesh;
    const void* streamRecord;
    std::uint32_t sourceByteOffset;
    std::uint32_t instanceIndex;
    // Initialized native wrapper supplied by the eventual allocation adapter.
    void* buffer;
    std::uint32_t bufferBytes, targetByteOffset, vertexCount;
    // Optional rotating destination for per-draw prepared (e.g. world-space) positions. Zero slots = unused.
    std::uint32_t ringByteOffset = 0, ringSlots = 0, ringStride = 0;
};
struct Patch;
enum class PatchRetention {
    DisableOnDestroy,
    // Thumbnail jobs may keep a borrowed helper after their actor is retired.
    // Requires immutable process-retained Patch, bindings and GPU allocation.
    // Retirement removes future lookup admission rather than this helper.
    ProcessRetainedThumbnail
};
struct Vtable {
    void* (*destroy)(Patch*, std::uint32_t);
    bool (*position)(Patch*, void*, const Descriptor*);
    bool (*other)(Patch*, void*, const void*);
    bool (*query)(Patch*);
};
static_assert(sizeof(Vtable) == 0x20);
static_assert(offsetof(Vtable, position) == 8);

struct Patch {
    const Vtable* vtable;
    // The plan, bindings and binder are immutable after publication.
    // Main helpers disable before detaching. Thumbnail helpers can continue
    // servicing already-submitted descriptors after lookup retirement. Neither
    // policy frees memory; no release boundary is implemented here.
    std::atomic<bool> enabled{false};
    Bind bind = nullptr;
    std::size_t count = 0;
    Binding bindings[MaxMeshes]{};
    // Optional original diagnostic, immutable before Enable. Metadata and code
    // have the same retained lifetime as this helper. It observes a successfully
    // matched position bind and cannot replace rendering or engine arguments.
    const void* observationData = nullptr;
    void (*observe)(const Patch*,const Binding&,void* renderContext,void* cache) noexcept = nullptr;
    // Optional: returns an alternate arena byte offset to bind for this draw (0 keeps the binding's target).
    // Runs on the draw thread inside BindPosition; must not allocate, perform I/O or call the engine.
    std::uint32_t (*prepare)(const Patch*,const Binding&,void* renderContext) noexcept = nullptr;
    explicit Patch(PatchRetention retention = PatchRetention::DisableOnDestroy) noexcept;
    Patch(const Patch&) = delete;
    Patch& operator=(const Patch&) = delete;
};
static_assert(offsetof(Patch, vtable) == 0);

// Validation concerns the bounded plan, not pointer lifetime or GPU readiness.
bool ValidatePlan(const Patch& patch) noexcept;
// Caller must finish the immutable plan and own all lifetimes before this.
bool Enable(Patch& patch) noexcept;
// Explicit native ABI entry, exercised through vtable in an isolated harness.
bool BindPosition(Patch*, void* renderContext, const Descriptor*) noexcept;
} // namespace chr::render
