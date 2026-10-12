#include "thumbnail_marker.h"
#include <cmath>
#include <cstring>
#include <limits>

namespace chr::render::thumbnail {
bool ApplyThumbnailMarkerV1(std::uint8_t* bytes,std::size_t size,
    const std::array<MarkerSpanV1,MarkerSpanCount>& spans) noexcept {
    if(!bytes||!size||size>MarkerMaximumBundleBytes||
        reinterpret_cast<std::uintptr_t>(bytes)>(std::numeric_limits<std::uintptr_t>::max)()-size)return false;
    for(std::size_t i=0;i<spans.size();++i){
        const auto& span=spans[i];const auto end=std::uint64_t(span.byteOffset)+std::uint64_t(span.vertexCount)*12;
        if(!span.vertexCount||span.byteOffset%4||end>size)return false;
        for(std::size_t j=0;j<i;++j){
            const auto& other=spans[j];const auto otherEnd=std::uint64_t(other.byteOffset)+std::uint64_t(other.vertexCount)*12;
            if(span.byteOffset<otherEnd&&other.byteOffset<end)return false;
        }
        for(std::uint32_t vertex=0;vertex<span.vertexCount;++vertex){
            float xyz[3]{};std::memcpy(xyz,bytes+span.byteOffset+std::size_t(vertex)*12,sizeof(xyz));
            if(!std::isfinite(xyz[0])||!std::isfinite(xyz[1])||!std::isfinite(xyz[2])||!std::isfinite(xyz[0]+MarkerDeltaX))return false;
        }
    }
    // Input is owned/stable and every possible refusal has already been checked.
    for(const auto& span:spans)for(std::uint32_t vertex=0;vertex<span.vertexCount;++vertex){
        auto* target=bytes+span.byteOffset+std::size_t(vertex)*12;float x{};std::memcpy(&x,target,sizeof(x));
        x+=MarkerDeltaX;std::memcpy(target,&x,sizeof(x));
    }
    return true;
}
} // namespace chr::render::thumbnail
