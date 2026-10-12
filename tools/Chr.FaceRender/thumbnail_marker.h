#pragma once
// Original optional visibility diagnostic. Caller supplies a stable owned CPU
// bundle and exact selected face/brow/lash/eye spans from its pinned registry.
#include <array>
#include <cstddef>
#include <cstdint>

namespace chr::render::thumbnail {
struct MarkerSpanV1 {std::uint32_t byteOffset{},vertexCount{};};
inline constexpr std::size_t MarkerSpanCount=9;
inline constexpr std::size_t MarkerMaximumBundleBytes=108352;
inline constexpr float MarkerDeltaX=0.025f;
constexpr bool MarkerScopeV1(std::uint32_t index,std::uint32_t bodyType,std::uint32_t appearanceSelector) noexcept {
    return index==0&&bodyType==0&&appearanceSelector==0;
}
// Validate all spans/coordinates/prospective results before any write. Only X
// floats in the nine supplied spans change; Y/Z and all padding stay byte exact.
// Every refusal preserves the entire input bundle. No engine or GPU operation.
bool ApplyThumbnailMarkerV1(std::uint8_t* ownedBundle,std::size_t bundleBytes,
    const std::array<MarkerSpanV1,MarkerSpanCount>& spans) noexcept;
} // namespace chr::render::thumbnail
