// Original immutable CPU style adapter. No renderer, file or engine calls.
#include "style_data.h"
#include "context_registry.h"
#ifndef CHR_FACEGEN_STYLE_REGISTRY_HEADER
#error Define CHR_FACEGEN_STYLE_REGISTRY_HEADER as a verified private registry header.
#endif
#include CHR_FACEGEN_STYLE_REGISTRY_HEADER
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>
#pragma comment(lib,"bcrypt.lib")

extern "C" int ChrFaceGenEvaluateGeometryV1(const float*,size_t,const float*,size_t,
    const float*,size_t,size_t,float*,size_t) noexcept;
extern "C" int ChrFaceGenBuildSurfaceV1(const float*,size_t,const uint32_t*,size_t,
    const uint32_t*,size_t,size_t,float*,size_t,uint8_t*,size_t) noexcept;

namespace {
using chr::facegen::StyleRecordV1;
constexpr size_t MaximumPayloadBytes=8*1024*1024;
constexpr char RegistrySha[]="058c2602b18f1beeb66c0aff92c30607f20fb7c3b4effacd84f871717930aeb8";
constexpr char EyeRegistrySha[]="294c67f1a9090d9e87e7d2044f5c0701ed9c46a7ad3f01997c6cf592eb63929e";
constexpr char AccessoryRegistrySha[]="eaf362f8c1991ca74db0daaa3f6315254085432e4f8a813b5760f1cfdd9975a7";
constexpr char BeardRegistrySha[]="b1d6e5e6fec2193e4ec08dff906a63338c31f172dc500558a2b421c7ee1d6734";
constexpr size_t MaximumBeardPayloadBytes=8303264;
constexpr uint32_t BeardVertices[]{0,3938,8469,8248,5072,6433,5025,3831,1874,7829,2080,7642};
constexpr uint32_t BeardMeshCounts[]{0,2,4,2,4,4,3,3,2,4,2,4};
void Require(bool condition){if(!condition)throw std::invalid_argument("Invalid original style runtime data");}
size_t Aligned(size_t value){Require(value<=std::numeric_limits<size_t>::max()-15);return (value+15)/16*16;}

void ValidateRegistry() {
    const bool beards=chr::facegen::style_registry::records.size()==34;
    const bool accessories=chr::facegen::style_registry::records.size()==23 || beards;
    const bool eyes=chr::facegen::style_registry::records.size()==20 || accessories;
    Require(std::strcmp(chr::facegen::style_registry::sourceRegistrySha256,beards?BeardRegistrySha:(accessories?AccessoryRegistrySha:(eyes?EyeRegistrySha:RegistrySha)))==0);
    Require(chr::facegen::style_registry::records.size()==19 || eyes);
    std::array<bool,34> seen{};
    for(const auto& record:chr::facegen::style_registry::records) {
        Require((record.family==3 && record.selector>=1 && record.selector<=16)
            ||(record.family==7 && record.selector>=1 && record.selector<=3)
            ||(eyes && record.family==2 && record.selector==0)
            ||(beards && record.family==4 && record.selector>=1 && record.selector<=11)
            ||(accessories && record.family==5 && (record.selector==1 || record.selector==2 || record.selector==10)));
        const size_t identity=record.family==4?23+record.selector-1:record.family==5?(record.selector==10?22:19+record.selector):
            (record.family==2?19:(record.family==3?record.selector-1:16+record.selector-1));
        Require(!seen[identity]);seen[identity]=true;
        const bool beard=record.family==4;
        Require(record.payloadBytes>0 && record.payloadBytes<=(beard?MaximumBeardPayloadBytes:MaximumPayloadBytes)
            && record.vertexCount>0 && record.vertexCount<=10000
            && record.meshCount==(beard?BeardMeshCounts[record.selector]:((record.family==7 || record.family==5)?1u:2u)));
        if(beard)Require(record.vertexCount==BeardVertices[record.selector] && record.positionBytes<=101696);
        size_t cursor=0;
        for(const auto& section:record.sections) {
            Require(section.scalarBytes==4 && section.count<=MaximumPayloadBytes/4
                && section.offset==Aligned(cursor) && section.offset<=record.payloadBytes);
            const size_t bytes=static_cast<size_t>(section.count)*4;
            Require(bytes<=record.payloadBytes-section.offset);
            cursor=section.offset+bytes;
        }
        Require(cursor==record.payloadBytes);
        const size_t components=static_cast<size_t>(record.vertexCount)*3;
        Require(record.sections[0].count==components && record.sections[1].count==80*components
            && record.sections[2].count%3==0 && record.sections[3].count%4==0
            && record.sections[2].count/3+record.sections[3].count/4<=2000000
            && record.sections[5].count==record.meshCount*5);
        size_t first=0,target=0;
        for(size_t mesh=0;mesh<record.meshCount;++mesh) {
            const auto& row=record.meshes[mesh];target=Aligned(target);
            Require(row.meshIndex==mesh && row.vertexCount>0 && row.vertexCount<=10000
                && row.gatherFirst==first && row.targetByteOffset==target && row.byteCount==row.vertexCount*12);
            first+=row.vertexCount;target+=row.byteCount;
        }
        Require(record.sections[4].count==first && record.positionBytes==Aligned(target));
        for(size_t mesh=record.meshCount;mesh<record.meshes.size();++mesh) {
            const auto& unused=record.meshes[mesh];
            Require(unused.meshIndex==0 && unused.vertexCount==0 && unused.gatherFirst==0
                && unused.targetByteOffset==0 && unused.byteCount==0);
        }
    }
    for(size_t i=0;i<(beards?34u:(accessories?23u:(eyes?20u:19u)));++i)Require(seen[i]);
}

const StyleRecordV1& FindRecord(uint32_t family,uint32_t selector) {
    ValidateRegistry();
    for(const auto& record:chr::facegen::style_registry::records)
        if(record.family==family && record.selector==selector)return record;
    throw std::invalid_argument("Unsupported or empty original style");
}
bool HasPinnedHash(const uint8_t* payload,const StyleRecordV1& record) {
    BCRYPT_ALG_HANDLE algorithm=nullptr;
    if(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)return false;
    std::array<uint8_t,32> digest{};
    const auto status=BCryptHash(algorithm,nullptr,0,const_cast<PUCHAR>(payload),record.payloadBytes,
        digest.data(),static_cast<ULONG>(digest.size()));
    BCryptCloseAlgorithmProvider(algorithm,0);
    return status>=0 && digest==record.payloadSha;
}
struct Dataset {
    StyleRecordV1 record;
    std::vector<float> base,modes;
    std::vector<uint32_t> triangles,quads,gather,layout;
};
template<class T>void Decode(const uint8_t* raw,const StyleRecordV1& record,size_t section,std::vector<T>& output) {
    const auto& spec=record.sections.at(section);Require(sizeof(T)==spec.scalarBytes);
    output.resize(spec.count);if(spec.count)std::memcpy(output.data(),raw+spec.offset,static_cast<size_t>(spec.count)*4);
}
template<class Values>void Finite(const Values& values){for(auto value:values)Require(std::isfinite(value));}
std::shared_ptr<const Dataset> Load(const uint8_t* raw,const StyleRecordV1& record) {
    size_t cursor=0;
    for(const auto& section:record.sections) {
        for(size_t index=cursor;index<section.offset;++index)Require(raw[index]==0);
        cursor=section.offset+static_cast<size_t>(section.count)*4;
    }
    auto data=std::make_shared<Dataset>();data->record=record;
    Decode(raw,record,0,data->base);Decode(raw,record,1,data->modes);Decode(raw,record,2,data->triangles);
    Decode(raw,record,3,data->quads);Decode(raw,record,4,data->gather);Decode(raw,record,5,data->layout);
    Finite(data->base);Finite(data->modes);
    for(const auto* indices:{&data->triangles,&data->quads,&data->gather})
        for(const auto index:*indices)Require(index<record.vertexCount);
    for(size_t mesh=0;mesh<record.meshCount;++mesh) {
        const auto& row=record.meshes[mesh];const size_t offset=mesh*5;
        Require(data->layout[offset]==row.meshIndex && data->layout[offset+1]==row.vertexCount
            && data->layout[offset+2]==row.gatherFirst && data->layout[offset+3]==row.targetByteOffset
            && data->layout[offset+4]==row.byteCount);
    }
    return data;
}
struct Range{uintptr_t begin,end;};
Range Buffer(const void* pointer,size_t bytes) {
    const auto begin=reinterpret_cast<uintptr_t>(pointer);
    Require(pointer && bytes>0 && begin<=std::numeric_limits<uintptr_t>::max()-bytes);
    return{begin,begin+bytes};
}
}

extern "C" int ChrFaceGenStyleCreateV1(uint32_t schemaVersion,uint32_t family,uint32_t selector,
    const uint8_t* payload,size_t payloadBytes,uint64_t* outHandle) noexcept {
    try {
        Require(schemaVersion==ChrFaceGenStyleSchemaV1 && payload && outHandle);
        const auto& record=FindRecord(family,selector);Require(payloadBytes==record.payloadBytes);
        Buffer(payload,payloadBytes);
        const std::vector<uint8_t> copy(payload,payload+payloadBytes);
        Require(HasPinnedHash(copy.data(),record));auto data=Load(copy.data(),record);
        auto& registry=chr::facegen::PersistentRegistry<Dataset>();std::lock_guard<std::mutex> lock(registry.mutex);
        constexpr auto capacity=chr::facegen::style_registry::records.size()==34?ChrFaceGenStyleBeardMaximumContextsV1:ChrFaceGenStyleMaximumContextsV1;
        Require(registry.contexts.size()<capacity && registry.nextHandle!=std::numeric_limits<uint64_t>::max());
        const uint64_t handle=registry.nextHandle++;registry.contexts.emplace(handle,std::move(data));*outHandle=handle;return 0;
    }catch(...){return 1;}
}

extern "C" int ChrFaceGenStyleEvaluateV1(uint64_t handle,const float* coefficients,size_t coefficientCount,
    uint32_t bodyType,uint8_t* positions,size_t positionBytes) noexcept {
    try {
        Require(coefficientCount==ChrFaceGenStyleCoefficientCountV1 && bodyType==ChrFaceGenStyleTypeAV1);
        std::shared_ptr<const Dataset> data;
        {auto& registry=chr::facegen::PersistentRegistry<Dataset>();std::lock_guard<std::mutex> lock(registry.mutex);
         const auto found=registry.contexts.find(handle);Require(found!=registry.contexts.end());data=found->second;}
        Require(positionBytes==data->record.positionBytes);
        const auto input=Buffer(coefficients,130*sizeof(float)),output=Buffer(positions,positionBytes);
        Require(input.end<=output.begin || output.end<=input.begin);
        std::array<float,130> supplied{};std::memcpy(supplied.data(),coefficients,sizeof(supplied));Finite(supplied);
        const size_t vertices=data->record.vertexCount,components=vertices*3;
        std::vector<float> pre(components),final(components);
        std::vector<uint8_t> normals(vertices*4),result(positionBytes,0);
        Require(ChrFaceGenEvaluateGeometryV1(data->base.data(),data->base.size(),data->modes.data(),data->modes.size(),
            supplied.data(),80,vertices,pre.data(),pre.size())==0);
        Require(ChrFaceGenBuildSurfaceV1(pre.data(),pre.size(),data->triangles.data(),data->triangles.size(),
            data->quads.data(),data->quads.size(),vertices,final.data(),final.size(),normals.data(),normals.size())==0);
        for(size_t mesh=0;mesh<data->record.meshCount;++mesh) {
            const auto& row=data->record.meshes[mesh];
            for(size_t vertex=0;vertex<row.vertexCount;++vertex)
                std::memcpy(result.data()+row.targetByteOffset+vertex*12,final.data()+data->gather[row.gatherFirst+vertex]*3,12);
        }
        std::memcpy(positions,result.data(),result.size());return 0;
    }catch(...){return 1;}
}

extern "C" int ChrFaceGenStyleDestroyV1(uint64_t handle) noexcept {
    try{auto& registry=chr::facegen::PersistentRegistry<Dataset>();std::lock_guard<std::mutex> lock(registry.mutex);
        return registry.contexts.erase(handle)==1?0:1;}catch(...){return 1;}
}
