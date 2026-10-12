#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstring>
#include "position_patch.h"

namespace chr::render {
namespace {
// Borrowed native aggregates do not own their children. A future integration
// must retain this object; a destructor request can disable but cannot free it.
void* Disable(Patch* self, std::uint32_t) {
    if (self) self->enabled.store(false, std::memory_order_release);
    return self;
}
// Native destroy requests do not own process-retained thumbnail allocations.
// This callback never admits a new draw or reads a retired engine owner.
void* RetainThumbnail(Patch* self, std::uint32_t) { return self; }
bool Other(Patch*, void*, const void*) { return false; }
bool Query(Patch*) { return false; }
const Vtable Methods{Disable, BindPosition, Other, Query};
const Vtable ThumbnailMethods{RetainThumbnail, BindPosition, Other, Query};

bool ReadArguments(void* context, const Descriptor* source, Descriptor& desc, void*& cache) noexcept {
    if (!context || !source) return false;
    __try {
        std::memcpy(&desc, source, sizeof(desc));
        void** indirect = *reinterpret_cast<void***>(static_cast<unsigned char*>(context) + 8);
        cache = indirect ? *indirect : nullptr;
        return cache != nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
}

Patch::Patch(PatchRetention retention) noexcept
    : vtable(retention == PatchRetention::DisableOnDestroy ? &Methods
        : retention == PatchRetention::ProcessRetainedThumbnail ? &ThumbnailMethods : nullptr) {}

bool ValidatePlan(const Patch& patch) noexcept {
    if ((patch.vtable != &Methods && patch.vtable != &ThumbnailMethods)
        || !patch.bind || !patch.count || patch.count > MaxMeshes) return false;
    for (std::size_t i = 0; i < patch.count; ++i) {
        const auto& b = patch.bindings[i];
        const std::uint64_t end = std::uint64_t(b.targetByteOffset) + std::uint64_t(b.vertexCount) * 12;
        if (!b.mesh || !b.streamRecord || !b.buffer || !b.vertexCount || !b.bufferBytes
            || end > b.bufferBytes || b.targetByteOffset % 4 || b.sourceByteOffset % 4) return false;
        if (b.ringSlots) {
            const std::uint64_t ringEnd = std::uint64_t(b.ringByteOffset) + std::uint64_t(b.ringSlots) * b.ringStride;
            if (!b.ringStride || b.ringStride % 16 || b.ringStride < b.vertexCount * 12ull || b.ringByteOffset % 16
                || ringEnd > b.bufferBytes) return false;
        }
        for (std::size_t j = 0; j < i; ++j) {
            // One position stream per mesh in this narrow contract. Ambiguity
            // is rejected rather than making array order choose the result.
            if (b.mesh == patch.bindings[j].mesh || b.streamRecord == patch.bindings[j].streamRecord)
                return false;
        }
    }
    return true;
}

bool BindPosition(Patch* self, void* context, const Descriptor* source) noexcept {
    if (!self || !self->enabled.load(std::memory_order_acquire)
        || !self->bind || !self->count || self->count > MaxMeshes) return false;
    Descriptor desc{};
    void* cache = nullptr;
    if (!ReadArguments(context, source, desc, cache) || desc.streamIndex != 0 || desc.reserved != 0)
        return false;
    for (std::size_t i = 0; i < self->count; ++i) {
        const auto& b = self->bindings[i];
        if (desc.mesh != b.mesh || desc.streamRecord != b.streamRecord
            || desc.byteOffset != b.sourceByteOffset || desc.instanceIndex != b.instanceIndex) continue;
        const std::uint32_t stride = 12;
        // Only the cache-consistent native binder belongs here. Allocation,
        // file I/O, mesh evaluation and GPU synchronization belong elsewhere.
        std::uint32_t offset = b.targetByteOffset;
        if (self->prepare && b.ringSlots) {
            const std::uint32_t alternate = self->prepare(self, b, context);
            if (alternate) offset = alternate;
        }
        self->bind(cache, 0, 1, &b.buffer, &stride, &offset);
        if(self->observe)self->observe(self,b,context,cache);
        return true;
    }
    return false;
}
bool Enable(Patch& patch) noexcept {
    if (!ValidatePlan(patch)) {
        patch.enabled.store(false, std::memory_order_release);
        return false;
    }
    patch.enabled.store(true, std::memory_order_release);
    return true;
}
} // namespace chr::render
