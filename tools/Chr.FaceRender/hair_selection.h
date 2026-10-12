#pragma once
#include <cstdint>
#include <cstring>

namespace chr::render {
// Installed ER CharMakeMenuListItemParam700..736, decoded exact schema.
// FACE10 is a complete little-endian selector, not four independently mutable
// bytes.255 is the native no-model sentinel, but is not an offered hair choice.
constexpr bool IsVerifiedHairSelector(std::uint32_t selector) noexcept {
    return selector<=10 || (selector>=100 && selector<=125);
}
inline std::uint32_t HairSelector(const std::uint8_t* face) noexcept {
    std::uint32_t selector{};std::memcpy(&selector,face+0x10,sizeof(selector));return selector;
}
struct HairStyleRecord {
    std::uint32_t selector,meshCount;
    const wchar_t* name;
    const char* binderSha256;
};
} // namespace chr::render
