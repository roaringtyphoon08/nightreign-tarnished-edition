// Original portable byte-span tests. No game process, engine or GPU dependency.
#include "thumbnail_marker.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>
using namespace chr::render::thumbnail;
unsigned checks=0;
void Check(bool value){++checks;if(!value){std::fprintf(stderr,"FAIL thumbnail marker %u\n",checks);std::exit(1);}}
void FloatAt(std::vector<std::uint8_t>& bytes,std::size_t offset,float value){std::memcpy(bytes.data()+offset,&value,4);}
int main(){
    Check(MarkerScopeV1(0,0,0));
    for(std::uint32_t index=0;index<15;++index)for(std::uint32_t body=0;body<3;++body)
        for(std::uint32_t selector:{0u,1u,10u,100u,0xffffffffu})Check(MarkerScopeV1(index,body,selector)==(index==0&&body==0&&selector==0));
    std::array<MarkerSpanV1,9> spans{};std::vector<std::uint8_t> original(512,0xad);std::size_t next=16;
    for(std::size_t i=0;i<9;++i){spans[i]={static_cast<std::uint32_t>(next),static_cast<std::uint32_t>(i%3+1)};
        for(std::uint32_t j=0;j<spans[i].vertexCount;++j){const auto offset=next+j*12;FloatAt(original,offset,float(i)-4.5f);FloatAt(original,offset+4,float(j)+1.25f);FloatAt(original,offset+8,-float(i+j)-0.125f);}
        next=(next+spans[i].vertexCount*12+15)&~std::size_t{15};
    }
    auto expected=original;for(const auto& span:spans)for(std::uint32_t j=0;j<span.vertexCount;++j){const auto offset=span.byteOffset+j*12;float x{};std::memcpy(&x,expected.data()+offset,4);FloatAt(expected,offset,x+0.025f);}
    auto result=original;Check(ApplyThumbnailMarkerV1(result.data(),result.size(),spans));
    for(std::size_t i=0;i<result.size();++i)Check(result[i]==expected[i]);
    // Span order is irrelevant; adjacent or separated exact byte intervals work.
    auto reversed=spans;for(std::size_t i=0;i<4;++i)std::swap(reversed[i],reversed[8-i]);result=original;
    Check(ApplyThumbnailMarkerV1(result.data(),result.size(),reversed)&&result==expected);
    for(std::size_t index=0;index<9;++index)for(unsigned kind=0;kind<6;++kind){
        auto bad=spans;
        if(kind==0)bad[index].vertexCount=0;
        if(kind==1)++bad[index].byteOffset;
        if(kind==2)bad[index].byteOffset=512;
        if(kind==3)bad[index].vertexCount=(std::numeric_limits<std::uint32_t>::max)();
        if(kind==4)bad[index].byteOffset=0xfffffffc;
        if(kind==5)bad[index]=spans[(index+1)%9];
        result=original;Check(!ApplyThumbnailMarkerV1(result.data(),result.size(),bad)&&result==original);
    }
    // A late invalid coordinate cannot partially shift any earlier span.
    for(std::size_t index=0;index<9;++index)for(std::size_t axis=0;axis<3;++axis)
        for(float value:{(std::numeric_limits<float>::quiet_NaN)(),(std::numeric_limits<float>::infinity)(),-(std::numeric_limits<float>::infinity)()}){
            auto malformed=original;FloatAt(malformed,spans[index].byteOffset+(spans[index].vertexCount-1)*12+axis*4,value);
            result=malformed;Check(!ApplyThumbnailMarkerV1(result.data(),result.size(),spans)&&result==malformed);
        }
    result=original;Check(!ApplyThumbnailMarkerV1(nullptr,result.size(),spans));
    Check(!ApplyThumbnailMarkerV1(result.data(),0,spans)&&result==original);
    Check(!ApplyThumbnailMarkerV1(result.data(),MarkerMaximumBundleBytes+1,spans)&&result==original);
    Check(!ApplyThumbnailMarkerV1(result.data(),spans.back().byteOffset+spans.back().vertexCount*12-1,spans)&&result==original);
    // Non-coordinate bytes, even NaN bit patterns, are opaque padding.
    auto padding=original;FloatAt(padding,0,(std::numeric_limits<float>::quiet_NaN)());result=padding;
    Check(ApplyThumbnailMarkerV1(result.data(),result.size(),spans));Check(!std::memcmp(result.data(),padding.data(),16));
    auto atLimit=std::vector<std::uint8_t>(MarkerMaximumBundleBytes,0xad);auto terminal=spans;
    for(std::size_t i=0;i<9;++i){terminal[i]={static_cast<std::uint32_t>(MarkerMaximumBundleBytes-16*(i+1)),1};FloatAt(atLimit,terminal[i].byteOffset,0.5f);FloatAt(atLimit,terminal[i].byteOffset+4,1.0f);FloatAt(atLimit,terminal[i].byteOffset+8,-2.0f);}
    Check(ApplyThumbnailMarkerV1(atLimit.data(),atLimit.size(),terminal));
    std::printf("PASS %u thumbnail visibility-marker checks\n",checks);
}
