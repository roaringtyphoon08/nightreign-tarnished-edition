#pragma once
// Original bounded scalar census. No game calls, writes, allocation or I/O.
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace chr::render {
struct EyeSubmissionOwner {
    std::uint32_t domain{},slot{}; // 1=current Cosmetics, 2=local WORLD; no thumbnails.
    std::uint64_t generation{},binding{};
    std::uintptr_t model{},resource{},sourceContext{};
    explicit operator bool() const noexcept {return (domain==1||domain==2)&&generation&&model&&resource;}
};
inline bool StampEyeOwner(EyeSubmissionOwner& out,EyeSubmissionOwner expected,
                         std::uintptr_t model,std::uintptr_t resource,std::uintptr_t context) noexcept {
    if(!expected||model!=expected.model||resource!=expected.resource||context!=expected.sourceContext)return false;
    out=expected;return true;
}
struct EyeSubmissionSample {
    EyeSubmissionOwner owner{};
    std::uint32_t pass{},flags{};
    std::uint8_t dispatch{},dispatchD{};
    std::uintptr_t flagsOverride{},table{},material{},nativeHelper{};
};
inline bool SameEyeSample(const EyeSubmissionSample& a,const EyeSubmissionSample& b) noexcept {
    return a.owner.domain==b.owner.domain&&a.owner.slot==b.owner.slot&&a.owner.generation==b.owner.generation&&
        a.owner.binding==b.owner.binding&&a.owner.model==b.owner.model&&a.owner.resource==b.owner.resource&&
        a.owner.sourceContext==b.owner.sourceContext&&a.pass==b.pass&&a.flags==b.flags&&a.dispatch==b.dispatch&&
        a.dispatchD==b.dispatchD&&a.flagsOverride==b.flagsOverride&&a.table==b.table&&a.material==b.material&&a.nativeHelper==b.nativeHelper;
}
struct EyeSubmissionRow {EyeSubmissionSample sample{};std::uint64_t calls{},injections{};};
struct EyeSubmissionReport {EyeSubmissionRow rows[64]{};std::size_t used{};std::uint64_t overflow{},busy{},faults{};};
class EyeSubmissionCensus final {
    std::atomic_flag lock_=ATOMIC_FLAG_INIT;
    EyeSubmissionReport data_{};
    std::atomic<std::uint64_t> busy_{0},faults_{0};
public:
    void Fault() noexcept {faults_.fetch_add(1,std::memory_order_relaxed);}
    void Record(const EyeSubmissionSample& sample,bool injected) noexcept {
        if(!sample.owner)return;
        if(lock_.test_and_set(std::memory_order_acquire)){busy_.fetch_add(1,std::memory_order_relaxed);return;}
        std::size_t i=0;for(;i<data_.used;++i)if(SameEyeSample(data_.rows[i].sample,sample))break;
        if(i==data_.used){if(i==64){++data_.overflow;lock_.clear(std::memory_order_release);return;}
            data_.rows[i].sample=sample;++data_.used;}
        ++data_.rows[i].calls;if(injected)++data_.rows[i].injections;
        lock_.clear(std::memory_order_release);
    }
    bool Copy(EyeSubmissionReport& out) noexcept {
        if(lock_.test_and_set(std::memory_order_acquire))return false;
        out=data_;lock_.clear(std::memory_order_release);
        out.busy=busy_.load(std::memory_order_relaxed);out.faults=faults_.load(std::memory_order_relaxed);return true;
    }
};
struct EyeBindingMetadata {EyeSubmissionOwner owner{};const void* meshes[2]{};
    // Optional WORLD eye transform input: process-retained model-space positions per mesh (float3), set before Enable.
    const float* source[2]{};std::uint32_t sourceVertices[2]{};};
struct EyeRasterSample {
    EyeSubmissionOwner owner{};
    std::uint32_t meshIndex{},flags{},mode{},selector{};
    std::uint16_t stateWord{};
};
inline bool SameEyeRaster(const EyeRasterSample& a,const EyeRasterSample& b) noexcept {
    return a.owner.domain==b.owner.domain&&a.owner.slot==b.owner.slot&&a.owner.generation==b.owner.generation&&
        a.owner.binding==b.owner.binding&&a.owner.model==b.owner.model&&a.owner.resource==b.owner.resource&&
        a.meshIndex==b.meshIndex&&a.flags==b.flags&&a.mode==b.mode&&a.selector==b.selector&&a.stateWord==b.stateWord;
}
struct EyeRasterRow {EyeRasterSample sample{};std::uint64_t binds{};};
struct EyeRasterReport {EyeRasterRow rows[64]{};std::size_t used{};std::uint64_t overflow{},busy{},faults{};};
class EyeRasterCensus final {
    std::atomic_flag lock_=ATOMIC_FLAG_INIT;
    EyeRasterReport data_{};
    std::atomic<std::uint64_t> busy_{0},faults_{0};
public:
    void Fault() noexcept {faults_.fetch_add(1,std::memory_order_relaxed);}
    void Record(const EyeRasterSample& sample) noexcept {
        if(!sample.owner||sample.meshIndex>1)return;
        if(lock_.test_and_set(std::memory_order_acquire)){busy_.fetch_add(1,std::memory_order_relaxed);return;}
        std::size_t i=0;for(;i<data_.used;++i)if(SameEyeRaster(data_.rows[i].sample,sample))break;
        if(i==data_.used){if(i==64){++data_.overflow;lock_.clear(std::memory_order_release);return;}
            data_.rows[i].sample=sample;++data_.used;}
        ++data_.rows[i].binds;lock_.clear(std::memory_order_release);
    }
    bool Copy(EyeRasterReport& out) noexcept {
        if(lock_.test_and_set(std::memory_order_acquire))return false;
        out=data_;lock_.clear(std::memory_order_release);
        out.busy=busy_.load(std::memory_order_relaxed);out.faults=faults_.load(std::memory_order_relaxed);return true;
    }
};
// Pure row-major 3x4 affine (row i = r_i0 r_i1 r_i2 t_i) applied to float3 positions: out = R*v + t.
inline void TransformPositions(const float* source,std::uint32_t count,const float (&affine)[12],float* destination) noexcept {
    for(std::uint32_t v=0;v<count;++v){const float x=source[3*v],y=source[3*v+1],z=source[3*v+2];
        destination[3*v]=affine[0]*x+affine[1]*y+affine[2]*z+affine[3];
        destination[3*v+1]=affine[4]*x+affine[5]*y+affine[6]*z+affine[7];
        destination[3*v+2]=affine[8]*x+affine[9]*y+affine[10]*z+affine[11];}
}
} // namespace chr::render
