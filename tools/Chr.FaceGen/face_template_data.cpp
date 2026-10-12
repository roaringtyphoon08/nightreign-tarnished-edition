// Original immutable CPU template adapter. No engine or graphics calls.
#include "face_template_data.h"
#include "context_registry.h"
#include "face_template_manifest.h"
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <vector>
#pragma comment(lib,"bcrypt.lib")

extern "C" int ChrFaceGenCalculateV1(const float*,size_t,const uint16_t*,size_t,const uint8_t*,size_t,int,int,float*,size_t) noexcept;
extern "C" int ChrFaceGenEvaluateGeometryV1(const float*,size_t,const float*,size_t,const float*,size_t,size_t,float*,size_t) noexcept;
extern "C" int ChrFaceGenBuildSurfaceV1(const float*,size_t,const uint32_t*,size_t,const uint32_t*,size_t,size_t,float*,size_t,uint8_t*,size_t) noexcept;
namespace {
constexpr size_t CoefficientPayloadBytes=1945936,MaxGeometryBytes=2*1024*1024;
constexpr std::array<uint8_t,32> CoefficientHash{
    0xff,0x20,0xb0,0x14,0xa2,0x29,0x5d,0xfa,0x5d,0xf5,0x62,0x0e,0xbe,0xa2,0xc4,0x27,
    0x29,0xec,0x7e,0x7f,0xfa,0xf4,0x54,0x18,0x7d,0x2a,0x54,0xa7,0xa7,0xc7,0xc6,0x0b};
void Require(bool value) { if(!value) throw std::invalid_argument("Invalid face template data"); }
struct Range { uintptr_t begin,end; };
Range Buffer(const void* pointer,size_t bytes) {
    const auto begin=reinterpret_cast<uintptr_t>(pointer);
    Require(pointer && bytes && begin<=std::numeric_limits<uintptr_t>::max()-bytes);
    return {begin,begin+bytes};
}
bool Disjoint(Range a,Range b) { return a.end<=b.begin || b.end<=a.begin; }
bool HashMatches(const std::vector<uint8_t>& bytes,const std::array<uint8_t,32>& expected) {
    BCRYPT_ALG_HANDLE algorithm{};
    if(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0) return false;
    std::array<uint8_t,32> digest{};
    const auto status=BCryptHash(algorithm,nullptr,0,const_cast<PUCHAR>(bytes.data()),
        static_cast<ULONG>(bytes.size()),digest.data(),static_cast<ULONG>(digest.size()));
    BCryptCloseAlgorithmProvider(algorithm,0);return status>=0 && digest==expected;
}
bool Selector(uint32_t value) { return value<=152 && value/100<=1 && (value%100)/10<=5 && value%10<=2; }
const ChrFaceGenFaceTemplateRecordV1& Record(uint32_t selector) {
    Require(selector<100 && Selector(selector));
    static_assert(chr_face_templates::kTemplates.size()==18,"Exactly18 face templates required");
    std::array<bool,18> seen{}; const ChrFaceGenFaceTemplateRecordV1* match=nullptr;
    for(const auto& record:chr_face_templates::kTemplates) {
        Require(record.selector<100 && Selector(record.selector));
        const auto index=(record.selector/10)*3+record.selector%10;
        Require(!seen[index]);seen[index]=true;
        if(record.selector==selector) match=&record;
    }
    Require(match!=nullptr);return *match;
}
struct Dataset {
    ChrFaceGenFaceTemplateRecordV1 record;
    std::array<float,8649> coefficients{};
    std::array<uint16_t,77> order{};
    std::vector<float> base,modes;
    std::vector<uint32_t> triangles,quads,gather,selected;
};
template<class T> void Decode(const std::vector<uint8_t>& bytes,
    const ChrFaceGenFaceTemplateSectionV1& section,std::vector<T>& output) {
    Require(section.scalarBytes==sizeof(T));output.resize(section.count);
    if(!output.empty()) std::memcpy(output.data(),bytes.data()+section.offset,output.size()*sizeof(T));
}
template<class T> void Finite(const T& values) { for(auto value:values) Require(std::isfinite(value)); }
std::shared_ptr<const Dataset> Load(const ChrFaceGenFaceTemplateRecordV1& record,
    const std::vector<uint8_t>& bytes,const std::vector<uint8_t>& coefficients) {
    Require(record.vertexCount==1925 || record.vertexCount==1945 || record.vertexCount==1955);
    Require(record.payloadBytes==bytes.size() && record.payloadBytes<=MaxGeometryBytes);
    Require(record.positionBytes>0 && record.positionBytes<=26512 && record.positionBytes%16==0);
    size_t cursor=0;
    for(const auto& s:record.sections) {
        Require(s.scalarBytes==4 && s.offset==((cursor+15)/16)*16 && s.count<=MaxGeometryBytes/4);
        const size_t length=static_cast<size_t>(s.count)*4;
        Require(s.offset<=bytes.size() && length<=bytes.size()-s.offset);
        for(size_t i=cursor;i<s.offset;++i) Require(bytes[i]==0);
        cursor=static_cast<size_t>(s.offset)+length;
    }
    Require(cursor==bytes.size());
    Require(record.sections[0].count==record.vertexCount*3 && record.sections[1].count==record.vertexCount*3*80);
    Require(record.sections[2].count%3==0 && record.sections[3].count%4==0 && record.sections[5].count==20);
    auto result=std::make_shared<Dataset>(); auto& d=*result;d.record=record;
    std::memcpy(d.coefficients.data(),coefficients.data(),sizeof(d.coefficients));
    std::memcpy(d.order.data(),coefficients.data()+34608,sizeof(d.order));
    Finite(d.coefficients);
    for(auto word:d.order) {
        const unsigned index=word&255u,group=word&0xff00u;
        Require(index==255 || (group==0x300 && index<61) || (group==0x400 && index<26) || (group==0x500 && index<36));
    }
    Decode(bytes,record.sections[0],d.base);Decode(bytes,record.sections[1],d.modes);
    Decode(bytes,record.sections[2],d.triangles);Decode(bytes,record.sections[3],d.quads);
    Decode(bytes,record.sections[4],d.gather);Decode(bytes,record.sections[5],d.selected);
    Finite(d.base);Finite(d.modes);
    for(const auto* indices:{&d.triangles,&d.quads,&d.gather})
        for(auto value:*indices) Require(value<record.vertexCount);
    size_t target=0,first=0;
    for(size_t row=0;row<4;++row) {
        const size_t i=row*5;target=(target+15)/16*16;
        const size_t count=d.selected[i+1];
        Require(d.selected[i]==row+(record.selector==0?13:0) && count>0 && count<=1000);
        Require(d.selected[i+2]==first && d.selected[i+3]==target && d.selected[i+4]==count*12);
        Require(first<=d.gather.size() && count<=d.gather.size()-first);
        first+=count;target+=count*12;
    }
    Require(first==d.gather.size() && (target+15)/16*16==record.positionBytes);
    return result;
}
}
extern "C" int ChrFaceGenFaceTemplateCreateV1(uint32_t schema,uint32_t selector,
    const uint8_t* geometry,size_t geometryBytes,const uint8_t* coefficientPayload,size_t coefficientBytes,uint64_t* outHandle) noexcept {
    try {
        Require(schema==ChrFaceGenFaceTemplateSchemaV1 && coefficientBytes==CoefficientPayloadBytes);
        const auto& record=Record(selector);Require(geometryBytes==record.payloadBytes && geometryBytes<=MaxGeometryBytes);
        const auto handleRange=Buffer(outHandle,sizeof(*outHandle));
        Require(Disjoint(handleRange,Buffer(geometry,geometryBytes)) && Disjoint(handleRange,Buffer(coefficientPayload,coefficientBytes)));
        const std::vector<uint8_t> geom(geometry,geometry+geometryBytes),coeff(coefficientPayload,coefficientPayload+coefficientBytes);
        Require(HashMatches(geom,record.sha256) && HashMatches(coeff,CoefficientHash));
        auto dataset=Load(record,geom,coeff);
        auto& registry=chr::facegen::PersistentRegistry<Dataset>();std::lock_guard<std::mutex> lock(registry.mutex);
        Require(registry.contexts.size()<32 && registry.nextHandle!=std::numeric_limits<uint64_t>::max());
        const auto handle=registry.nextHandle++;registry.contexts.emplace(handle,std::move(dataset));*outHandle=handle;return 0;
    } catch(...) { return 1; }
}
extern "C" int ChrFaceGenFaceTemplateEvaluateV1(uint64_t handle,const uint8_t* face,size_t faceBytes,
    uint32_t bodyType,float* outputCoefficients,size_t coefficientCount,uint8_t* outputPositions,size_t positionBytes) noexcept {
    try {
        Require(faceBytes==288 && bodyType<=1 && coefficientCount==130);
        std::shared_ptr<const Dataset> data;
        { auto& registry=chr::facegen::PersistentRegistry<Dataset>();std::lock_guard<std::mutex> lock(registry.mutex);
          const auto found=registry.contexts.find(handle);Require(found!=registry.contexts.end());data=found->second; }
        const auto& d=*data;Require(positionBytes==d.record.positionBytes);
        const std::array<Range,3> ranges{Buffer(face,288),Buffer(outputCoefficients,520),Buffer(outputPositions,positionBytes)};
        for(size_t a=0;a<ranges.size();++a) for(size_t b=a+1;b<ranges.size();++b) Require(Disjoint(ranges[a],ranges[b]));
        std::array<uint8_t,288> draft{};std::memcpy(draft.data(),face,288);
        uint32_t version,size,selector;std::memcpy(&version,draft.data()+4,4);std::memcpy(&size,draft.data()+8,4);std::memcpy(&selector,draft.data()+12,4);
        Require(std::memcmp(draft.data(),"FACE",4)==0 && version==4 && size==288 && Selector(selector) && selector%100==d.record.selector);
        std::array<float,130> coefficients{};
        std::vector<float> pre(d.base.size()),final(d.base.size());std::vector<uint8_t> normals(d.record.vertexCount*4),selected(positionBytes,0);
        Require(ChrFaceGenCalculateV1(d.coefficients.data(),d.coefficients.size(),d.order.data(),d.order.size(),draft.data(),draft.size(),0,255,coefficients.data(),130)==0);
        Require(ChrFaceGenEvaluateGeometryV1(d.base.data(),d.base.size(),d.modes.data(),d.modes.size(),coefficients.data(),80,d.record.vertexCount,pre.data(),pre.size())==0);
        Require(ChrFaceGenBuildSurfaceV1(pre.data(),pre.size(),d.triangles.data(),d.triangles.size(),d.quads.data(),d.quads.size(),d.record.vertexCount,final.data(),final.size(),normals.data(),normals.size())==0);
        for(size_t row=0;row<20;row+=5) for(size_t vertex=0;vertex<d.selected[row+1];++vertex) {
            const auto source=d.gather[d.selected[row+2]+vertex];
            std::memcpy(selected.data()+d.selected[row+3]+vertex*12,final.data()+source*3,12);
        }
        std::memcpy(outputCoefficients,coefficients.data(),520);std::memcpy(outputPositions,selected.data(),selected.size());return 0;
    } catch(...) { return 1; }
}
extern "C" int ChrFaceGenFaceTemplateDestroyV1(uint64_t handle) noexcept {
    try { auto& registry=chr::facegen::PersistentRegistry<Dataset>();std::lock_guard<std::mutex> lock(registry.mutex);
        return registry.contexts.erase(handle)==1?0:1; } catch(...) { return 1; }
}
