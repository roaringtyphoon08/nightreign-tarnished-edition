// Original bounded diagnostic contract. No game addresses, reads or GPU calls.
#pragma once
#include "position_patch.h"
#include <memory>

namespace chr::render {
constexpr std::size_t PaletteOwners = 4, PaletteStates = 256, PaletteMeshes = 4;
constexpr std::uint32_t PaletteStateBytes = 25392, PaletteBytes = 6500352;
static_assert(PaletteBytes == PaletteStates * PaletteStateBytes && PaletteBytes <= 8u * 1024u * 1024u);
struct OwnerKey {
    std::uintptr_t avatar, model, resource, generation;
};
struct SourceBinding {
    std::uint32_t meshIndex, vertexCount, sourceByteOffset, instanceIndex;
    const void* mesh;
    const void* streamRecord;
};

// Caller owns initialized immutable native palette storage and binder lifetime.
// Prepare outside render callbacks. Keep this object, all returned Patch objects,
// the shared GPU wrapper and code alive through every deferred consumer (the
// diagnostic retains them until process exit). Never mutate published patches.
// OwnerKey is an identity supplied by the caller, not proof of native lifetime.
class PaletteSelection {
public:
    PaletteSelection(void* immutableBuffer, std::uint32_t bytes, Bind binder,
        std::uint32_t ownerCount = PaletteOwners) noexcept;
    PaletteSelection(const PaletteSelection&) = delete;
    PaletteSelection& operator=(const PaletteSelection&) = delete;
    bool PrepareOwner(std::uint32_t owner, const OwnerKey&,
        const SourceBinding (&sources)[PaletteMeshes]) noexcept;
    // Called once per submission, with externally validated current ownership
    // and control fingerprint. No allocation, native memory reads or GPU calls.
    // A transient fingerprint mismatch skips this submission, without retiring.
    Patch* Select(std::uint32_t owner, const OwnerKey& current,
        std::uint32_t scalar, bool fingerprintMatches) noexcept;
    void RetireOwner(std::uint32_t owner) noexcept;
    void Disable() noexcept; // Terminal; no reenabling or owner-slot reuse.
private:
    struct Owner {
        std::atomic<std::uint32_t> state{0}; // empty, preparing, ready, retired
        OwnerKey key{};
        Patch patches[PaletteStates];
    };
    void* const buffer_;
    const std::uint32_t bytes_;
    const Bind binder_;
    std::atomic<bool> disabled_{false};
    std::atomic_flag preparing_ = ATOMIC_FLAG_INIT;
    const std::uint32_t ownerCount_;
    std::unique_ptr<Owner[]> owners_;
};
} // namespace chr::render
