// Original offline contracts and private fixture comparisons. No game calls.
#include "face_template_data.h"
#include "face_template_manifest.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>
namespace {
unsigned checks=0;
void Check(bool value) { ++checks;if(!value) throw std::runtime_error("Template check"+std::to_string(checks)); }
std::vector<uint8_t> Read(const std::filesystem::path& path,size_t exact) {
    std::ifstream file(path,std::ios::binary|std::ios::ate);Check(bool(file));Check(file.tellg()==static_cast<std::streamoff>(exact));
    file.seekg(0);std::vector<uint8_t> bytes(exact);file.read(reinterpret_cast<char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()));Check(bool(file));return bytes;
}
std::string Part(uint32_t selector) { char text[32]{};std::snprintf(text,sizeof(text),"fg_a_%04u",selector+100);return text; }
void SetSelector(std::vector<uint8_t>& face,uint32_t selector) { std::memcpy(face.data()+12,&selector,4); }
struct LateCleanup {
    uint64_t handle=0;
    ~LateCleanup() { if(handle && ChrFaceGenFaceTemplateDestroyV1(handle)!=0) std::abort(); }
} lateCleanup; // Constructed before registry; destruction order must be safe.
}
int main(int argc,char** argv) {
    try {
        Check(argc==3);const std::filesystem::path directory=argv[1];
        auto coefficientData=Read(argv[2],1945936);uint64_t largestHandle=0;
        for(const auto& record:chr_face_templates::kTemplates) {
            auto geometry=Read(directory/(Part(record.selector)+".bin"),record.payloadBytes);
            uint64_t handle=0;Check(ChrFaceGenFaceTemplateCreateV1(1,record.selector,geometry.data(),geometry.size(),coefficientData.data(),coefficientData.size(),&handle)==0);
            Check(handle>largestHandle);largestHandle=handle;
            // Caller-owned payload mutation after creation cannot change context.
            geometry[0]^=1;coefficientData[0]^=1;
            for(const auto* state:{"reference","brow0","brow255"}) {
                auto face=Read(directory/(std::string(state)+"-face.bin"),288);
                const auto expectedCoefficients=Read(directory/(std::string(state)+"-coefficients.bin"),520);
                const auto expectedPositions=Read(directory/(Part(record.selector)+"-"+state+"-positions.bin"),record.positionBytes);
                for(uint32_t muscle=0;muscle<2;++muscle) for(uint32_t body=0;body<2;++body) {
                    SetSelector(face,record.selector+muscle*100);
                    std::array<float,130> coefficients;coefficients.fill(123.0f);
                    std::vector<uint8_t> positions(record.positionBytes,0xa5);
                    Check(ChrFaceGenFaceTemplateEvaluateV1(handle,face.data(),face.size(),body,coefficients.data(),130,positions.data(),positions.size())==0);
                    Check(std::memcmp(coefficients.data(),expectedCoefficients.data(),520)==0 && positions==expectedPositions);
                }
            }
            geometry[0]^=1;coefficientData[0]^=1;
            auto face=Read(directory/"reference-face.bin",288);SetSelector(face,record.selector);
            std::array<float,130> output{};output.fill(123.0f);std::vector<uint8_t> positions(record.positionBytes,0xa5);
            const auto sentinel=output;const auto oldPositions=positions;
            auto refused=[&](const std::vector<uint8_t>& draft,uint32_t body,size_t count,size_t bytes) {
                Check(ChrFaceGenFaceTemplateEvaluateV1(handle,draft.data(),draft.size(),body,output.data(),count,positions.data(),bytes)==1);
                Check(output==sentinel && positions==oldPositions);
            };
            refused(face,2,130,positions.size());refused(face,0,129,positions.size());refused(face,0,130,positions.size()-1);
            for(const auto invalid:{3u,9u,53u,60u,99u,153u,200u,0xffffffffu}) {auto bad=face;SetSelector(bad,invalid);refused(bad,0,130,positions.size());}
            auto wrong=face;SetSelector(wrong,record.selector==0?1u:0u);refused(wrong,0,130,positions.size());
            for(size_t offset:{size_t{0},size_t{4},size_t{8}}) {auto bad=face;bad[offset]^=1;refused(bad,0,130,positions.size());}
            const auto oldFace=face;
            Check(ChrFaceGenFaceTemplateEvaluateV1(handle,face.data(),287,0,output.data(),130,positions.data(),positions.size())==1);
            Check(ChrFaceGenFaceTemplateEvaluateV1(handle,face.data(),288,0,output.data(),130,reinterpret_cast<uint8_t*>(output.data()),positions.size())==1);
            Check(ChrFaceGenFaceTemplateEvaluateV1(handle,face.data(),288,0,reinterpret_cast<float*>(face.data()),130,positions.data(),positions.size())==1);
            Check(ChrFaceGenFaceTemplateEvaluateV1(handle,face.data(),288,0,output.data(),130,face.data(),positions.size())==1);
            Check(output==sentinel && positions==oldPositions && face==oldFace);
            Check(ChrFaceGenFaceTemplateDestroyV1(handle)==0);Check(ChrFaceGenFaceTemplateDestroyV1(handle)==1);
            Check(ChrFaceGenFaceTemplateEvaluateV1(handle,face.data(),288,0,output.data(),130,positions.data(),positions.size())==1);
            Check(output==sentinel && positions==oldPositions);
            uint64_t untouched=0xabcdef;
            geometry[geometry.size()/2]^=1;
            Check(ChrFaceGenFaceTemplateCreateV1(1,record.selector,geometry.data(),geometry.size(),coefficientData.data(),coefficientData.size(),&untouched)==1 && untouched==0xabcdef);
        }
        const auto& record=chr_face_templates::kTemplates[0];
        auto geometry=Read(directory/(Part(record.selector)+".bin"),record.payloadBytes);
        uint64_t untouched=0xabcdef;
        auto badCreate=[&](uint32_t schema,uint32_t selector,size_t geomBytes,size_t coeffBytes) {
            Check(ChrFaceGenFaceTemplateCreateV1(schema,selector,geometry.data(),geomBytes,coefficientData.data(),coeffBytes,&untouched)==1 && untouched==0xabcdef);
        };
        badCreate(0,record.selector,geometry.size(),coefficientData.size());badCreate(1,3,geometry.size(),coefficientData.size());
        badCreate(1,100,geometry.size(),coefficientData.size());badCreate(1,record.selector,geometry.size()-1,coefficientData.size());
        badCreate(1,record.selector,geometry.size(),coefficientData.size()-1);
        coefficientData.back()^=1;badCreate(1,record.selector,geometry.size(),coefficientData.size());coefficientData.back()^=1;
        const auto originalGeometry=geometry;
        Check(ChrFaceGenFaceTemplateCreateV1(1,record.selector,geometry.data(),geometry.size(),coefficientData.data(),coefficientData.size(),reinterpret_cast<uint64_t*>(geometry.data()))==1);
        Check(geometry==originalGeometry);
        Check(ChrFaceGenFaceTemplateCreateV1(1,record.selector,nullptr,geometry.size(),coefficientData.data(),coefficientData.size(),&untouched)==1 && untouched==0xabcdef);
        std::array<uint64_t,32> handles{};
        for(auto& handle:handles) {Check(ChrFaceGenFaceTemplateCreateV1(1,record.selector,geometry.data(),geometry.size(),coefficientData.data(),coefficientData.size(),&handle)==0);Check(handle>largestHandle);largestHandle=handle;}
        badCreate(1,record.selector,geometry.size(),coefficientData.size());
        auto face=Read(directory/"reference-face.bin",288);SetSelector(face,record.selector);
        const auto expected=Read(directory/(Part(record.selector)+"-reference-positions.bin"),record.positionBytes);
        std::array<std::future<bool>,4> evaluations;
        for(auto& evaluation:evaluations) evaluation=std::async(std::launch::async,[&,handle=handles[0]] {
            std::array<float,130> coefficients{};std::vector<uint8_t> positions(record.positionBytes);
            return ChrFaceGenFaceTemplateEvaluateV1(handle,face.data(),288,1,coefficients.data(),130,positions.data(),positions.size())==0 && positions==expected;
        });
        for(auto& evaluation:evaluations) Check(evaluation.get());
        for(auto handle:handles) Check(ChrFaceGenFaceTemplateDestroyV1(handle)==0);
        Check(ChrFaceGenFaceTemplateCreateV1(1,record.selector,geometry.data(),geometry.size(),coefficientData.data(),coefficientData.size(),&lateCleanup.handle)==0);
        Check(lateCleanup.handle>largestHandle);
        std::cout<<"{\"passed\":"<<checks<<",\"templates\":18,\"states\":3,\"bodyTypes\":2,\"muscleSelectors\":2,\"engineCalls\":false}\n";return 0;
    } catch(const std::exception& error) {std::cerr<<error.what()<<"\n";return 1;}
}
