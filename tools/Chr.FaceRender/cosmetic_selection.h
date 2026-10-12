#pragma once
#include <cstdint>
#include <cstring>

namespace chr::render {
// Whole FACE v4 selectors from the installed creator menus. The native255
// sentinel is not offered by these menus and is not admitted by this adapter.
constexpr bool IsVerifiedAccessorySelector(std::uint32_t value) noexcept {
    return value==0 || value==1 || value==2 || value==10;
}
constexpr bool IsVerifiedDecalSelector(std::uint32_t value) noexcept {
    return value<=38 && value!=19;
}
inline std::uint32_t CosmeticSelector(const std::uint8_t* face,bool decal) noexcept {
    std::uint32_t value=~0u;
    if(face) std::memcpy(&value,face+(decal?0x24:0x20),sizeof(value));
    return value;
}
}
