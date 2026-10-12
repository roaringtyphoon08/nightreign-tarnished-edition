#include "palette_selection.h"
#include <new>

namespace chr::render {
namespace {
constexpr std::uint32_t Counts[]{822,648,517,128};
constexpr std::uint32_t Offsets[]{0,9872,17648,23856};
bool Equal(const OwnerKey& a, const OwnerKey& b) noexcept {
    return a.avatar == b.avatar && a.model == b.model &&
        a.resource == b.resource && a.generation == b.generation;
}
bool Valid(const OwnerKey& key) noexcept {
    return key.avatar && key.model && key.resource && key.generation;
}
}
PaletteSelection::PaletteSelection(void* buffer, std::uint32_t bytes, Bind binder,
    std::uint32_t ownerCount) noexcept
    : buffer_(buffer), bytes_(bytes), binder_(binder),
      ownerCount_(ownerCount <= PaletteOwners ? ownerCount : 0),
      owners_(ownerCount_ ? new (std::nothrow) Owner[ownerCount_] : nullptr) {}

bool PaletteSelection::PrepareOwner(std::uint32_t index, const OwnerKey& key,
    const SourceBinding (&sources)[PaletteMeshes]) noexcept {
    if (!owners_ || index >= ownerCount_ || !Valid(key) || !buffer_ || !binder_ || bytes_ != PaletteBytes ||
        disabled_.load(std::memory_order_acquire) || preparing_.test_and_set(std::memory_order_acquire)) return false;
    struct Release { std::atomic_flag& flag; ~Release() { flag.clear(std::memory_order_release); } } release{preparing_};
    for (std::size_t i = 0; i < ownerCount_; ++i) {
        const auto state = owners_[i].state.load(std::memory_order_acquire);
        // All preparation is serialized; initialized keys are never rewritten.
        if (state && (i == index || owners_[i].key.avatar == key.avatar || owners_[i].key.model == key.model)) return false;
    }
    for (std::size_t i = 0; i < PaletteMeshes; ++i) {
        const auto& source = sources[i];
        if (source.meshIndex != 13 + i || source.vertexCount != Counts[i] ||
            source.instanceIndex != 0 || !source.mesh || !source.streamRecord || source.sourceByteOffset % 4) return false;
        for (std::size_t j = 0; j < i; ++j)
            if (source.mesh == sources[j].mesh || source.streamRecord == sources[j].streamRecord) return false;
    }
    auto& owner = owners_[index];
    std::uint32_t empty = 0;
    if (!owner.state.compare_exchange_strong(empty, 1, std::memory_order_acq_rel)) return false;
    owner.key = key;
    for (std::size_t scalar = 0; scalar < PaletteStates; ++scalar) {
        auto& patch = owner.patches[scalar];
        patch.bind = binder_; patch.count = PaletteMeshes;
        for (std::size_t i = 0; i < PaletteMeshes; ++i) {
            const auto& s = sources[i];
            patch.bindings[i] = Binding{s.mesh, s.streamRecord, s.sourceByteOffset, 0,
                buffer_, bytes_, static_cast<std::uint32_t>(scalar) * PaletteStateBytes + Offsets[i], Counts[i]};
        }
        if (!Enable(patch)) { RetireOwner(index); return false; }
    }
    if (disabled_.load(std::memory_order_acquire)) { RetireOwner(index); return false; }
    std::uint32_t preparing = 1;
    if (!owner.state.compare_exchange_strong(preparing, 2, std::memory_order_release)) {
        RetireOwner(index); return false;
    }
    // Disable may race publication; selection remains globally gated either way.
    return !disabled_.load(std::memory_order_acquire);
}
Patch* PaletteSelection::Select(std::uint32_t index, const OwnerKey& key,
    std::uint32_t scalar, bool fingerprintMatches) noexcept {
    if (!owners_ || index >= ownerCount_ || scalar >= PaletteStates || !fingerprintMatches ||
        disabled_.load(std::memory_order_acquire)) return nullptr;
    auto& owner = owners_[index];
    if (owner.state.load(std::memory_order_acquire) != 2 || !Equal(owner.key, key)) return nullptr;
    auto& patch = owner.patches[scalar];
    return patch.enabled.load(std::memory_order_acquire) ? &patch : nullptr;
}
void PaletteSelection::RetireOwner(std::uint32_t index) noexcept {
    if (!owners_ || index >= ownerCount_) return;
    auto& owner = owners_[index];
    owner.state.exchange(3, std::memory_order_acq_rel);
    for (auto& patch : owner.patches) patch.enabled.store(false, std::memory_order_release);
}
void PaletteSelection::Disable() noexcept {
    disabled_.store(true, std::memory_order_release);
    for (std::uint32_t i = 0; i < ownerCount_; ++i) RetireOwner(i);
}
} // namespace chr::render
