#pragma once
#include <cstddef>
#include <cstdint>
#include "hair_selection.h"
#include "style_selection.h"
#include "appearance_selection.h"
#include "cosmetic_selection.h"

namespace chr::render {
// FACE v4 only. The pinned NR material table classifies these20 disjoint
// triplets as RGB (type5). Its type5 reader consumes exactly three bytes.
// They exclude resource selectors0C..2B and derived body geometry AC..B2.
// Native materials consume them; this module only keeps geometry compatible.
inline constexpr std::size_t GeneralFaceMaterialRgbStarts[]{
    0xb3,0xba,0xbe,0xc2,0xc6,0xca,0xce,0xd5,0xdb,0xde,
    0xe3,0xe6,0xea,0xef,0xf2,0xf6,0xfc,0x102,0x108,0x10b
};
// Native type0 scalars, type1 decal position and the seven
// continuous body-shape bytes. They do not select a face morph resource.
inline constexpr std::size_t GeneralFaceNumericBytes[]{
    0xac,0xad,0xae,0xaf,0xb0,0xb1,0xb2,
    0xb6,0xb7,0xb8,0xb9,0xbd,0xc1,0xc5,0xc9,0xcd,
    0xd1,0xd2,0xd3,0xd4,0xd8,0xd9,0xda,0xe1,0xe2,0xe9,0xed,0xee,0xf5,
    0xf9,0xfa,0xfb,0xff,0x100,0x101,0x105,0x106,0x107
};
constexpr bool IsGeneralFaceMutableByte(std::size_t offset) noexcept {
    if(offset>=0x2c && offset<0xac) return true;
    for(const auto first:GeneralFaceMaterialRgbStarts)
        if(offset>=first && offset<first+3) return true;
    for(const auto numeric:GeneralFaceNumericBytes)
        if(offset==numeric) return true;
    return false;
}
// Caller separately validates FACE header/version, resource names and owner.
inline bool CompatibleGeneralFaceDraft(const std::uint8_t* draft,
    const std::uint8_t* reference,bool verifiedHairStyles=false,bool verifiedStyleVariants=false,
    bool verifiedAppearanceVariants=false,bool verifiedCosmeticVariants=false) noexcept {
    if(!draft || !reference) return false;
    if(verifiedCosmeticVariants && (!verifiedAppearanceVariants ||
        !IsVerifiedAccessorySelector(CosmeticSelector(draft,false)) ||
        !IsVerifiedAccessorySelector(CosmeticSelector(reference,false)) ||
        !IsVerifiedDecalSelector(CosmeticSelector(draft,true)) ||
        !IsVerifiedDecalSelector(CosmeticSelector(reference,true)))) return false;
    if(verifiedAppearanceVariants && (!IsAppearanceSelector(AppearanceSelector(draft)) ||
        !IsAppearanceSelector(AppearanceSelector(reference)) ||
        !IsAdmittedPrototypeBeardSelector(PrototypeBeardSelector(draft)) ||
        !IsAdmittedPrototypeBeardSelector(PrototypeBeardSelector(reference)))) return false;
    if(verifiedHairStyles && (!IsVerifiedHairSelector(HairSelector(draft)) ||
        !IsVerifiedHairSelector(HairSelector(reference)))) return false;
    if(verifiedStyleVariants) for(const auto family:{3u,7u})
        if(!IsVerifiedStyleSelector(family,StyleSelector(draft,family)) ||
            !IsVerifiedStyleSelector(family,StyleSelector(reference,family))) return false;
    for(std::size_t i=0;i<0x120;++i)
        if(!IsGeneralFaceMutableByte(i) && !(verifiedAppearanceVariants && i>=0x0c && i<0x10) &&
            !(verifiedAppearanceVariants && i>=0x1c && i<0x20) &&
            !(verifiedCosmeticVariants && i>=0x20 && i<0x28) &&
            !(verifiedHairStyles && i>=0x10 && i<0x14) &&
            !(verifiedStyleVariants && ((i>=0x18 && i<0x1c) || (i>=0x28 && i<0x2c))) &&
            draft[i]!=reference[i]) return false;
    return true;
}
} // namespace chr::render
