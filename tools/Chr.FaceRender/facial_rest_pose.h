#pragma once
#include <cstddef>
#include <cstdint>
#include <cmath>

namespace chr::world::facepose {
struct Affine { float value[12]{}; };
static_assert(sizeof(Affine)==48);
struct Reference {uint32_t index{},parent{};const char16_t* name{};float local[3]{};};
inline bool FiniteBasis(const Affine& a) noexcept {
    for(float value:a.value)if(!std::isfinite(value))return false;
    const auto* m=a.value;
    const double determinant=double(m[0])*(double(m[5])*m[10]-double(m[6])*m[9])-
        double(m[1])*(double(m[4])*m[10]-double(m[6])*m[8])+double(m[2])*(double(m[4])*m[9]-double(m[5])*m[8]);
    return std::isfinite(determinant)&&std::abs(determinant)>1e-8;
}
// Supply only qualified original native pose values. This changes caller-owned
// output translations; rotations, Head, source arrays and all other bones stay intact.
inline bool CorrectTranslation(const Affine& head,const Affine& jaw,uint32_t headIndex,
    const Reference* references,size_t count,uint32_t index,Affine& output) noexcept {
    if(!references||count!=6||!FiniteBasis(head)||!FiniteBasis(jaw)||!FiniteBasis(output))return false;
    const Reference* selected=nullptr;const Reference* jawReference=nullptr;
    for(size_t i=0;i<count;++i){
        const auto& r=references[i];
        for(float v:r.local)if(!std::isfinite(v))return false;
        if(r.index==index){if(selected)return false;selected=&r;}
        if(r.index==references[5].parent)jawReference=&r;
    }
    if(!selected||selected->index==headIndex||!jawReference||jawReference->parent!=headIndex)return false;
    float target[3]{};
    if(selected->parent==headIndex){
        for(size_t row=0;row<3;++row){const auto* h=head.value+row*4;
            target[row]=h[3]+h[0]*selected->local[0]+h[1]*selected->local[1]+h[2]*selected->local[2];}
    } else if(selected->parent==jawReference->index){
        for(size_t row=0;row<3;++row){const auto* h=head.value+row*4;const auto* j=jaw.value+row*4;
            const float jawPosition=h[3]+h[0]*jawReference->local[0]+h[1]*jawReference->local[1]+h[2]*jawReference->local[2];
            target[row]=jawPosition+j[0]*selected->local[0]+j[1]*selected->local[1]+j[2]*selected->local[2];}
    } else return false;
    for(float value:target)if(!std::isfinite(value))return false;
    for(size_t row=0;row<3;++row)output.value[row*4+3]=target[row];
    return true;
}
}
