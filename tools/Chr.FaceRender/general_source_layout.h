// Pinned stream layout metadata, not vertex data or a captured appearance.
#pragma once
#include <cstdint>
#include "appearance_reference.h"
namespace chr_face_source {
struct MeshRecord { std::uint32_t meshIndex, vertexCount, sourceByteOffset, targetByteOffset, byteCount; };
inline constexpr MeshRecord kMeshes[17] = {
    {0u, 488u, 16896u, 0u, 5856u},
    {1u, 115u, 46464u, 5856u, 1380u},
    {2u, 144u, 58384u, 7248u, 1728u},
    {3u, 496u, 90544u, 8976u, 5952u},
    {4u, 214u, 125936u, 14928u, 2568u},
    {5u, 392u, 154672u, 17504u, 4704u},
    {6u, 234u, 185776u, 22208u, 2808u},
    {7u, 210u, 206560u, 25024u, 2520u},
    {8u, 1894u, 276208u, 27552u, 22728u},
    {9u, 601u, 403952u, 50288u, 7212u},
    {10u, 466u, 460272u, 57504u, 5592u},
    {11u, 324u, 498048u, 63104u, 3888u},
    {12u, 1502u, 565072u, 66992u, 18024u},
    {13u, 822u, 664016u, 85024u, 9864u},
    {14u, 648u, 721776u, 94896u, 7776u},
    {15u, 517u, 767632u, 102672u, 6204u},
    {16u, 128u, 796704u, 108880u, 1536u},
};
// A zeroed upload sentinel preserves startup ordering. General rendering only
// binds evaluated geometry from the separately generated runtime datasets.
alignas(16) inline constexpr std::uint8_t kPositionBytes[16] = {};
inline constexpr auto& kSourceMeshes=kMeshes;
inline constexpr unsigned kAnchorValue=118,kStateCount=256,kStateStride=25392;
}
