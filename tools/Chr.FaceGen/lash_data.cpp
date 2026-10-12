// Original immutable CPU eyelash adapter. Private geometry data stays local.
#include "lash_data.h"
#include "context_registry.h"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <unordered_map>
#include <vector>
#pragma comment(lib, "bcrypt.lib")

extern "C" int ChrFaceGenEvaluateGeometryV1(const float*,size_t,const float*,size_t,
    const float*,size_t,size_t,float*,size_t) noexcept;
extern "C" int ChrFaceGenBuildSurfaceV1(const float*,size_t,const uint32_t*,size_t,
    const uint32_t*,size_t,size_t,float*,size_t,uint8_t*,size_t) noexcept;

namespace {
constexpr size_t PayloadBytes = 2880612;
constexpr std::array<uint8_t,32> PayloadSha{
    0x0f,0xc9,0xf0,0x28,0x7a,0xe7,0x0a,0x73,0x61,0x83,0xb4,0xe7,0x76,0x38,0x73,0x2c,
    0xa9,0x45,0xd7,0x44,0xf4,0xe7,0x10,0xb7,0xf3,0x9c,0xdd,0x51,0x1e,0x18,0x6d,0xf4};
constexpr size_t Vertices = 2934, Components = Vertices*3;
struct Section { size_t offset,count,scalarBytes; };
constexpr std::array<Section,6> Sections{{
    {0,8802,4},{35216,704160,4},{2851856,0,4},
    {2851856,4240,4},{2868816,2944,4},{2880592,5,4}}};
constexpr std::array<uint32_t,5> Layout{0,2944,0,0,35328};
void Require(bool value) { if (!value) throw std::invalid_argument("Invalid eyelash runtime data"); }

bool HasPinnedHash(const uint8_t* payload) {
    BCRYPT_ALG_HANDLE algorithm=nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0) return false;
    std::array<uint8_t,32> digest{};
    const auto status=BCryptHash(algorithm,nullptr,0,const_cast<PUCHAR>(payload),
        static_cast<ULONG>(PayloadBytes),digest.data(),static_cast<ULONG>(digest.size()));
    BCryptCloseAlgorithmProvider(algorithm,0);
    return status>=0 && digest==PayloadSha;
}
struct Dataset {
    std::array<float,Components> base;
    std::vector<float> modes;
    std::array<uint32_t,0> triangles;
    std::array<uint32_t,4240> quads;
    std::array<uint32_t,2944> gather;
    std::array<uint32_t,5> layout;
};
template<typename Array> void Decode(const uint8_t* raw,size_t section,Array& destination) {
    const auto& spec=Sections.at(section);
    Require(destination.size()==spec.count && sizeof(typename Array::value_type)==spec.scalarBytes);
    if(spec.count) std::memcpy(destination.data(),raw+spec.offset,spec.count*spec.scalarBytes);
}
template<typename Array> void Finite(const Array& values) {
    for (const auto value:values) Require(std::isfinite(value));
}
template<typename Array> void Indices(const Array& values) {
    for (const auto value:values) Require(value<Vertices);
}
std::shared_ptr<const Dataset> Load(const uint8_t* raw) {
    size_t cursor=0;
    for(const auto& section:Sections) {
        Require(section.offset==((cursor+15)/16)*16 && section.count<=PayloadBytes/section.scalarBytes
            && section.offset<=PayloadBytes-section.count*section.scalarBytes);
        for(size_t index=cursor;index<section.offset;++index) Require(raw[index]==0);
        cursor=section.offset+section.count*section.scalarBytes;
    }
    Require(cursor==PayloadBytes);
    auto data=std::make_shared<Dataset>(); data->modes.resize(80*Components);
    Decode(raw,0,data->base);Decode(raw,1,data->modes);Decode(raw,2,data->triangles);
    Decode(raw,3,data->quads);Decode(raw,4,data->gather);Decode(raw,5,data->layout);
    Finite(data->base);Finite(data->modes);
    Indices(data->triangles);Indices(data->quads);Indices(data->gather);
    Require(data->layout==Layout);
    return data;
}

struct Range { uintptr_t begin,end; };
Range Buffer(const void* pointer,size_t bytes) {
    const auto address=reinterpret_cast<uintptr_t>(pointer);
    Require(pointer && bytes>0 && address<=std::numeric_limits<uintptr_t>::max()-bytes);
    return {address,address+bytes};
}
}

extern "C" int ChrFaceGenLashCreateV1(uint32_t schemaVersion,const uint8_t* payload,
    size_t payloadBytes,uint64_t* outHandle) noexcept {
    try {
        Require(schemaVersion==ChrFaceGenLashSchemaV1 && payload && payloadBytes==PayloadBytes && outHandle);
        const std::vector<uint8_t> copy(payload,payload+payloadBytes);
        Require(HasPinnedHash(copy.data()));
        auto data=Load(copy.data());
        auto& registry=chr::facegen::PersistentRegistry<Dataset>();
        std::lock_guard<std::mutex> lock(registry.mutex);
        Require(registry.contexts.size()<4 && registry.nextHandle!=std::numeric_limits<uint64_t>::max());
        const uint64_t handle=registry.nextHandle++;
        registry.contexts.emplace(handle,std::move(data));*outHandle=handle;return 0;
    }catch(...){return 1;}
}

extern "C" int ChrFaceGenLashEvaluateV1(uint64_t handle,const float* coefficients,size_t coefficientCount,
    uint32_t bodyType,uint8_t* positions,size_t positionBytes) noexcept {
    try {
        Require(coefficientCount==ChrFaceGenLashCoefficientCountV1 && bodyType==ChrFaceGenLashTypeA
            && positionBytes==ChrFaceGenLashPositionBytesV1);
        const auto input=Buffer(coefficients,130*sizeof(float)),output=Buffer(positions,positionBytes);
        Require(input.end<=output.begin || output.end<=input.begin);
        std::array<float,130> supplied{};std::memcpy(supplied.data(),coefficients,sizeof(supplied));Finite(supplied);
        std::shared_ptr<const Dataset> data;
        { auto& registry=chr::facegen::PersistentRegistry<Dataset>();
          std::lock_guard<std::mutex> lock(registry.mutex);const auto entry=registry.contexts.find(handle);
          Require(entry!=registry.contexts.end());data=entry->second; }
        std::array<float,Components> pre{},final{};
        std::array<uint8_t,Vertices*4> normals{};
        std::array<uint8_t,ChrFaceGenLashPositionBytesV1> result{};
        Require(ChrFaceGenEvaluateGeometryV1(data->base.data(),data->base.size(),data->modes.data(),data->modes.size(),
            supplied.data(),80,Vertices,pre.data(),pre.size())==0);
        Require(ChrFaceGenBuildSurfaceV1(pre.data(),pre.size(),data->triangles.data(),data->triangles.size(),
            data->quads.data(),data->quads.size(),Vertices,final.data(),final.size(),normals.data(),normals.size())==0);
        for(size_t mesh=0;mesh<1;++mesh) {
            const size_t row=mesh*5,count=data->layout[row+1],first=data->layout[row+2],offset=data->layout[row+3];
            for(size_t vertex=0;vertex<count;++vertex)
                std::memcpy(result.data()+offset+vertex*12,final.data()+data->gather[first+vertex]*3,12);
        }
        std::memcpy(positions,result.data(),result.size());return 0;
    }catch(...){return 1;}
}

extern "C" int ChrFaceGenLashDestroyV1(uint64_t handle) noexcept {
    try{auto& registry=chr::facegen::PersistentRegistry<Dataset>();
        std::lock_guard<std::mutex> lock(registry.mutex);return registry.contexts.erase(handle)==1?0:1;}catch(...){return 1;}
}
