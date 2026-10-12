#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include "cosmetic_selection.h"

namespace chr::render {
struct StyleBindingMesh {
    std::uint32_t vertexCount{},sourceOffset{},secondaryOffset{},wrapperBytes{},targetOffset{},positionBytes{};
    std::uint32_t secondaryStride=32;
};
struct StyleBindingRecord {
    std::uint32_t family{},selector{},meshCount{},positionBytes{};
    const wchar_t* name{};
    const char* binderSha256{};
    const char* payloadFile{};
    std::array<StyleBindingMesh,4> meshes{};
};
inline std::uint32_t StyleSelector(const std::uint8_t* face,std::uint32_t family) noexcept {
    std::uint32_t value=~0u;
    if(face && (family==2 || family==3 || family==4 || family==5 || family==7))
        std::memcpy(&value,face+(family==2?0x14:(family==3?0x18:(family==4?0x1c:(family==5?0x20:0x28)))),4);
    return value;
}
constexpr bool IsVerifiedStyleSelector(std::uint32_t family,std::uint32_t selector) noexcept {
    return (family==2 && selector==0) || (family==3 && selector<17) ||
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
        (family==4 && selector<12) ||
#endif
        (family==5 && IsVerifiedAccessorySelector(selector)) || (family==7 && selector<4);
}
} // namespace chr::render
