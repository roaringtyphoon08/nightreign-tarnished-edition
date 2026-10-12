#include "facial_rest_pose.h"
#include <cstdio>
#include <cstring>
#include <limits>
#include <cstdlib>
using namespace chr::world::facepose;
namespace {
size_t checks{};
void Check(bool value){++checks;if(!value){std::fprintf(stderr,"Facial rest check %zu failed\n",checks);std::exit(1);}}
bool Near(float a,float b){return std::abs(a-b)<0.00001f;}
Affine Identity(){return {{1,0,0,0,0,1,0,0,0,0,1,0}};}
}
int main(){
    const Reference refs[]{{80,79,u"A",{1,2,3}},{81,79,u"B",{-1,2,3}},{82,79,u"C",{1,1,3}},
        {83,79,u"D",{-1,1,3}},{84,79,u"Jaw",{.2f,.3f,.4f}},{85,84,u"Lip",{.1f,.2f,.3f}}};
    Affine head{{0,-1,0,10,1,0,0,20,0,0,1,30}},jaw{{1,0,0,50,0,0,-1,60,0,1,0,70}};
    auto output=Identity();output.value[3]=90;output.value[7]=91;output.value[11]=92;
    const auto original=output;
    Check(CorrectTranslation(head,jaw,79,refs,6,80,output));
    Check(Near(output.value[3],8)&&Near(output.value[7],21)&&Near(output.value[11],33));
    for(size_t i=0;i<12;++i)if(i%4!=3)Check(output.value[i]==original.value[i]);
    const auto stableHead=head,stableJaw=jaw;
    Check(CorrectTranslation(head,jaw,79,refs,6,85,output));
    Check(Near(output.value[3],9.8f)&&Near(output.value[7],19.9f)&&Near(output.value[11],30.6f));
    Check(!std::memcmp(&head,&stableHead,48)&&!std::memcmp(&jaw,&stableJaw,48));
    const auto before=output;
    Check(!CorrectTranslation(head,jaw,79,refs,6,79,output));Check(!std::memcmp(&before,&output,48));
    Check(!CorrectTranslation(head,jaw,79,refs,6,150,output));Check(!std::memcmp(&before,&output,48));
    Affine bad=head;bad.value[0]=std::numeric_limits<float>::quiet_NaN();
    Check(!CorrectTranslation(bad,jaw,79,refs,6,84,output));Check(!std::memcmp(&before,&output,48));
    bad={};Check(!CorrectTranslation(bad,jaw,79,refs,6,84,output));Check(!std::memcmp(&before,&output,48));
    Check(!CorrectTranslation(head,jaw,79,nullptr,6,84,output));Check(!std::memcmp(&before,&output,48));
    head=Identity();head.value[0]=2;head.value[5]=3;head.value[10]=4;
    Check(CorrectTranslation(head,jaw,79,refs,6,84,output));
    Check(Near(output.value[3],.4f)&&Near(output.value[7],.9f)&&Near(output.value[11],1.6f));
    std::printf("Facial rest output arithmetic: %zu checks passed.\n",checks);return 0;
}
