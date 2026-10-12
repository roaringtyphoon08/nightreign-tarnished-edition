// Original typed adapter for the pinned private040b CPU dataset. No game calls.
#include "runtime_data.h"
#include "context_registry.h"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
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

extern "C" int ChrFaceGenCalculateV1(const float*,size_t,const uint16_t*,size_t,
    const uint8_t*,size_t,int,int,float*,size_t) noexcept;
extern "C" int ChrFaceGenEvaluateGeometryV1(const float*,size_t,const float*,size_t,
    const float*,size_t,size_t,float*,size_t) noexcept;
extern "C" int ChrFaceGenBuildSurfaceV1(const float*,size_t,const uint32_t*,size_t,
    const uint32_t*,size_t,size_t,float*,size_t,uint8_t*,size_t) noexcept;
extern "C" int ChrFaceGenEvaluateAttachmentsV1(const float*,size_t,const float*,size_t,
    const uint32_t*,size_t,const uint32_t*,size_t,const float*,size_t,const float*,size_t,
    uint32_t,float*,size_t) noexcept;

namespace {
constexpr size_t PayloadBytes = 1945936;
constexpr std::array<uint8_t,32> PayloadSha{
    0xff,0x20,0xb0,0x14,0xa2,0x29,0x5d,0xfa,0x5d,0xf5,0x62,0x0e,0xbe,0xa2,0xc4,0x27,
    0x29,0xec,0x7e,0x7f,0xfa,0xf4,0x54,0x18,0x7d,0x2a,0x54,0xa7,0xa7,0xc7,0xc6,0x0b};
constexpr std::array<uint32_t,17> MeshCounts{488,115,144,496,214,392,234,210,1894,601,466,324,1502,822,648,517,128};
struct Section { size_t offset, count, scalarBytes; };
constexpr std::array<Section,14> Sections{{
    {0,8649,4},{34608,77,2},{34768,5775,4},{57872,462000,4},
    {1905872,1026,4},{1909984,6440,4},{1935744,2115,4},{1944208,20,4},
    {1944288,85,4},{1944640,222,4},{1945536,74,4},{1945840,15,4},
    {1945904,4,4},{1945920,4,4}}};
static_assert(sizeof(ChrFaceGenRuntimeOutputV1) == 96, "Runtime data ABI requires x64");
void Require(bool value) { if (!value) throw std::invalid_argument("Invalid runtime face data"); }

bool HasPinnedHash(const uint8_t* payload) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0) < 0) return false;
    std::array<uint8_t,32> digest{};
    const auto status = BCryptHash(algorithm,nullptr,0,const_cast<PUCHAR>(payload),
        static_cast<ULONG>(PayloadBytes),digest.data(),static_cast<ULONG>(digest.size()));
    BCryptCloseAlgorithmProvider(algorithm,0);
    return status >= 0 && digest == PayloadSha;
}

struct Dataset {
    std::array<float,8649> coefficients;
    std::array<uint16_t,77> order;
    std::array<float,5775> base;
    std::vector<float> modes;
    std::array<uint32_t,1026> triangles;
    std::array<uint32_t,6440> quads;
    std::array<uint32_t,2115> gather;
    std::array<uint32_t,20> selected;
    std::array<uint32_t,85> source;
    std::array<float,222> baselines;
    std::array<uint32_t,74> indices;
    std::array<uint32_t,15> groups;
    std::array<float,4> sumSeed,scaleSeed;
};

template<typename Array> void Decode(const uint8_t* raw,size_t section,Array& destination) {
    const auto& s = Sections.at(section);
    Require(destination.size() == s.count && sizeof(typename Array::value_type) == s.scalarBytes);
    std::memcpy(destination.data(),raw+s.offset,s.count*s.scalarBytes);
}
template<typename Array> void Finite(const Array& values) {
    for (auto value : values) Require(std::isfinite(value));
}
template<typename Array> void Indices(const Array& values) {
    for (auto value : values) Require(value < 1925);
}

std::shared_ptr<const Dataset> Load(const uint8_t* raw) {
    // Every fixed section is canonical and bounded; all alignment padding is0.
    size_t cursor = 0;
    for (const auto& s : Sections) {
        Require(s.offset == ((cursor+15)/16)*16 && s.count <= PayloadBytes/s.scalarBytes);
        Require(s.offset <= PayloadBytes-s.count*s.scalarBytes);
        for (size_t i=cursor;i<s.offset;++i) Require(raw[i] == 0);
        cursor=s.offset+s.count*s.scalarBytes;
    }
    Require(cursor == PayloadBytes);
    auto data=std::make_shared<Dataset>(); data->modes.resize(462000);
    Decode(raw,0,data->coefficients); Decode(raw,1,data->order); Decode(raw,2,data->base); Decode(raw,3,data->modes);
    Decode(raw,4,data->triangles); Decode(raw,5,data->quads); Decode(raw,6,data->gather); Decode(raw,7,data->selected);
    Decode(raw,8,data->source); Decode(raw,9,data->baselines); Decode(raw,10,data->indices); Decode(raw,11,data->groups);
    Decode(raw,12,data->sumSeed); Decode(raw,13,data->scaleSeed);
    Finite(data->coefficients); Finite(data->base); Finite(data->modes); Finite(data->baselines);
    Finite(data->sumSeed); Finite(data->scaleSeed);
    Indices(data->triangles); Indices(data->quads); Indices(data->gather); Indices(data->indices);
    for (uint16_t word : data->order) {
        const unsigned index=word&255u,group=word&0xff00u;
        Require(index==255 || (group==0x300 && index<61) || (group==0x400 && index<26) || (group==0x500 && index<36));
    }
    size_t target=0,first=0;
    for (size_t m=0;m<17;++m) {
        target=(target+15)/16*16; const size_t row=m*5;
        Require(data->source[row]==m && data->source[row+1]==MeshCounts[m]);
        Require(data->source[row+2]<=8*1024*1024 && data->source[row+3]==target && data->source[row+4]==MeshCounts[m]*12);
        target+=MeshCounts[m]*12;
    }
    target=0;
    for (size_t r=0;r<4;++r) {
        const size_t row=r*5,m=r+13; target=(target+15)/16*16;
        Require(data->selected[row]==m && data->selected[row+1]==MeshCounts[m] && data->selected[row+2]==first
            && data->selected[row+3]==target && data->selected[row+4]==MeshCounts[m]*12);
        first+=MeshCounts[m];target+=MeshCounts[m]*12;
    }
    Require(first==2115 && (target+15)/16*16==25392);
    std::array<bool,5> seen{};
    for (size_t row=0;row<15;row+=3) {
        const uint32_t id=data->groups[row],begin=data->groups[row+1],count=data->groups[row+2];
        Require(id<5 && !seen[id] && begin<=74 && count>0 && count<=74-begin); seen[id]=true;
    }
    return data;
}


struct Range { uintptr_t begin,end; };
Range Buffer(const void* pointer,size_t bytes) {
    const auto address=reinterpret_cast<uintptr_t>(pointer);
    Require(pointer && bytes>0 && address<=std::numeric_limits<uintptr_t>::max()-bytes);
    return {address,address+bytes};
}
void ValidateOutputs(const ChrFaceGenRuntimeOutputV1& out) {
    Require(out.coefficientCount==130 && out.prePositionCount==5775 && out.finalPositionCount==5775
        && out.packedNormalBytes==7700 && out.attachmentCount==40 && out.selectedPositionBytes==25392);
    std::array<Range,6> ranges{Buffer(out.coefficients,520),Buffer(out.prePositions,23100),Buffer(out.finalPositions,23100),
        Buffer(out.packedNormals,7700),Buffer(out.attachments,160),Buffer(out.selectedPositions,25392)};
    for (size_t a=0;a<ranges.size();++a) for(size_t b=a+1;b<ranges.size();++b)
        Require(ranges[a].end<=ranges[b].begin || ranges[b].end<=ranges[a].begin);
}
struct Result {
    std::array<float,130> coefficients{};
    std::array<float,5775> pre{},final{};
    std::array<uint8_t,7700> normals{};
    std::array<float,40> attachments{};
    std::array<uint8_t,25392> selected{};
};
}

extern "C" int ChrFaceGenRuntimeCreateV1(uint32_t schemaVersion,const uint8_t* payload,
    size_t payloadBytes,uint64_t* outHandle) noexcept {
    try {
        Require(schemaVersion==ChrFaceGenRuntimeSchemaV1 && payload && payloadBytes==PayloadBytes && outHandle);
        // Caller must not modify payload during this synchronous copy. Validate
        // the private copy to prevent later caller changes affecting ownership.
        const std::vector<uint8_t> copy(payload,payload+payloadBytes);
        Require(HasPinnedHash(copy.data()));
        auto data=Load(copy.data());
        auto& registry=chr::facegen::PersistentRegistry<Dataset>();
        std::lock_guard<std::mutex> lock(registry.mutex);
        Require(registry.contexts.size()<4 && registry.nextHandle!=std::numeric_limits<uint64_t>::max());
        const uint64_t handle=registry.nextHandle++;
        registry.contexts.emplace(handle,std::move(data));
        *outHandle=handle; return 0;
    } catch (...) { return 1; }
}

extern "C" int ChrFaceGenRuntimeEvaluateV1(uint64_t handle,const uint8_t* face,size_t faceBytes,
    uint32_t bodyType,const ChrFaceGenRuntimeOutputV1* output,size_t outputStructBytes) noexcept {
    try {
        Require(face && faceBytes==288 && bodyType==ChrFaceGenRuntimeTypeA && output && outputStructBytes==sizeof(*output));
        const auto out=*output; ValidateOutputs(out);
        std::array<uint8_t,288> draft{}; std::memcpy(draft.data(),face,faceBytes);
        uint32_t version,size;std::memcpy(&version,draft.data()+4,4);std::memcpy(&size,draft.data()+8,4);
        Require(std::memcmp(draft.data(),"FACE",4)==0 && version==4 && size==288);
        std::shared_ptr<const Dataset> data;
        { auto& registry=chr::facegen::PersistentRegistry<Dataset>();
          std::lock_guard<std::mutex> lock(registry.mutex); auto entry=registry.contexts.find(handle);
          Require(entry!=registry.contexts.end());data=entry->second; }
        const auto& d=*data; auto result=std::make_unique<Result>(); auto& r=*result;
        Require(ChrFaceGenCalculateV1(d.coefficients.data(),d.coefficients.size(),d.order.data(),d.order.size(),
            draft.data(),draft.size(),0,255,r.coefficients.data(),r.coefficients.size())==0);
        Require(ChrFaceGenEvaluateGeometryV1(d.base.data(),d.base.size(),d.modes.data(),d.modes.size(),
            r.coefficients.data(),80,1925,r.pre.data(),r.pre.size())==0);
        Require(ChrFaceGenBuildSurfaceV1(r.pre.data(),r.pre.size(),d.triangles.data(),d.triangles.size(),d.quads.data(),d.quads.size(),
            1925,r.final.data(),r.final.size(),r.normals.data(),r.normals.size())==0);
        Require(ChrFaceGenEvaluateAttachmentsV1(r.pre.data(),r.pre.size(),d.baselines.data(),d.baselines.size(),d.indices.data(),d.indices.size(),
            d.groups.data(),d.groups.size(),d.sumSeed.data(),d.sumSeed.size(),d.scaleSeed.data(),d.scaleSeed.size(),0,r.attachments.data(),r.attachments.size())==0);
        for(size_t row=0;row<20;row+=5) {
            const size_t count=d.selected[row+1],first=d.selected[row+2],offset=d.selected[row+3];
            for(size_t v=0;v<count;++v) {
                const size_t index=d.gather[first+v];
                std::memcpy(r.selected.data()+offset+v*12,r.final.data()+index*3,12);
            }
        }
        std::memcpy(out.coefficients,r.coefficients.data(),520);std::memcpy(out.prePositions,r.pre.data(),23100);
        std::memcpy(out.finalPositions,r.final.data(),23100);std::memcpy(out.packedNormals,r.normals.data(),7700);
        std::memcpy(out.attachments,r.attachments.data(),160);std::memcpy(out.selectedPositions,r.selected.data(),25392);
        return 0;
    } catch (...) { return 1; }
}

extern "C" int ChrFaceGenRuntimeDestroyV1(uint64_t handle) noexcept {
    try { auto& registry=chr::facegen::PersistentRegistry<Dataset>();
        std::lock_guard<std::mutex> lock(registry.mutex);return registry.contexts.erase(handle)==1 ? 0 : 1; }
    catch (...) { return 1; }
}
