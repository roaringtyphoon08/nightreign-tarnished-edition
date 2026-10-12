#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace chr::render {
// Verified native decimal packing: ones=age, tens=bone structure,
// hundreds=musculature. Body type lives separately on the preview actor.
constexpr bool IsAppearanceSelector(std::uint32_t value) noexcept {
    return value<200 && value%10<=2 && (value/10)%10<=5;
}
inline std::uint32_t AppearanceSelector(const std::uint8_t* face) noexcept {
    std::uint32_t value=~0u;if(face)std::memcpy(&value,face+0x0c,4);return value;
}
constexpr std::uint32_t FaceTemplateSelector(std::uint32_t value) noexcept { return value%100; }
constexpr std::uint32_t BodyShapeSelector(std::uint32_t value) noexcept { return value-10*((value%100)/10); }
// Only after native ownership qualification:0 is the verified empty FG3000;
// diagnostic baseline1 is an intentionally absent, unimported nonempty beard.
// This does not enable other beard geometry or treat1 as an empty source asset.
constexpr bool IsAdmittedPrototypeBeardSelector(std::uint32_t value) noexcept {
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
    return value<12;
#else
    return value<=1;
#endif
}
inline std::uint32_t PrototypeBeardSelector(const std::uint8_t* face) noexcept {
    std::uint32_t value=~0u;if(face)std::memcpy(&value,face+0x1c,4);return value;
}
struct AppearanceMeshContract {
    std::uint32_t vertexCount{},streamCount{},wrapperBytes{};
    std::uint32_t streamIndex[2]{},stride[2]{},offset[2]{};
};
struct FaceTemplateRecord {
    std::uint32_t selector{},meshCount{},positionBytes{};
    const wchar_t* name{};const char* narrowName{};const char* binderSha256{};const char* payloadFile{};
    const AppearanceMeshContract* meshes{};
    std::uint32_t selectedMesh[4]{},targetOffsets[4]{};
};
struct BodyShapeRecord {
    std::uint32_t bodyType{},selector{};
    const wchar_t* name{};const char* narrowName{};const char* binderSha256{};
};
} // namespace chr::render
