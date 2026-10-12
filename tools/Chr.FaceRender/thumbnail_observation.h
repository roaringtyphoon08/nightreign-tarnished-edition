#pragma once
// Original bounded observation metadata. No engine methods, allocations, writes
// to engine memory, ownership admission or graphics submission occur here.
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace chr::render::thumbnail {
constexpr std::size_t Count=15,FaceBytes=288,SelectedMeshes=4;
using Face=std::array<std::uint8_t,FaceBytes>;
struct Stream {
    std::uintptr_t record{},wrapper{},gpu{};
    std::uint32_t index{},stride{},factor{},offset{},wrapperBytes{};
};
struct Mesh {
    std::uintptr_t address{},indices{};
    std::uint32_t index{},vertexCount{},streamCount{}; // vertexCount is source contract, not live measurement.
    Stream streams[2]{};
};
struct Model {
    std::uintptr_t part{},address{},resource{},context{},raw10{},raw660{},namePointer{},meshTable{},streamTable{};
    std::uint32_t category{},meshCount{};std::uint8_t flag6A2{},resourceFlag328{};
    wchar_t name[16]{};
};
struct LayoutMesh {
    std::uint32_t index{},vertexCount{},streamCount{},indices[2]{},strides[2]{},offsets[2]{},wrapperBytes{};
};
struct Layout {const wchar_t* name=nullptr;std::uint32_t meshCount{};LayoutMesh selected[SelectedMeshes]{};};
struct Reader {
    void* user=nullptr;
    bool (*read)(void*,std::uintptr_t,void*,std::size_t)=nullptr;
    bool (*layout)(void*,std::uint32_t,Layout&)=nullptr; // Immutable source registry only.
};
inline bool SameModel(const Model& a,const Model& b) noexcept {
    return a.part==b.part&&a.address==b.address&&a.resource==b.resource&&a.context==b.context&&a.raw10==b.raw10&&a.raw660==b.raw660&&
        a.namePointer==b.namePointer&&a.meshTable==b.meshTable&&a.streamTable==b.streamTable&&a.category==b.category&&a.meshCount==b.meshCount&&
        a.flag6A2==b.flag6A2&&a.resourceFlag328==b.resourceFlag328&&!std::memcmp(a.name,b.name,sizeof(a.name));
}
enum class Result : unsigned { Ignored,Retry,Captured,SourceMismatch,Refused };
struct Record {
    std::uintptr_t actor{},interfaceAddress{},assembly{},target{},faceGenWrapper{},drawA18{};
    std::uint32_t index{},state{},nextState{},resetCounter{},appearanceSelector{},attempt{};
    std::uint8_t nativeGender{},flags830To835[6]{};
    Face candidate{},current{},descriptor{};
    Model face{},body{};Mesh selected[SelectedMeshes]{};
    bool sourceLoadedMetadata=false,sourceMatches=false,stable=false;
    Result result=Result::Retry;
};
template<class T> bool Read(const Reader& r,std::uintptr_t at,T& value) noexcept {
    return at>=0x10000 && at<=UINTPTR_MAX-sizeof(T) && r.read(r.user,at,&value,sizeof(T));
}
inline bool Header(const Face& value) noexcept {
    std::uint32_t version=0,bytes=0;std::memcpy(&version,value.data()+4,4);std::memcpy(&bytes,value.data()+8,4);
    return !std::memcmp(value.data(),"FACE",4)&&version==4&&bytes==FaceBytes;
}
inline bool ReadModel(const Reader& r,std::uintptr_t base,std::uintptr_t part,Model& out) noexcept {
    out.part=part;if(!part)return false;
    std::uintptr_t vt=0;std::uint64_t length=0,capacity=0;
    if(!Read(r,part+0x148,out.category)||!Read(r,part+0x10,out.address)||!out.address||
        !Read(r,out.address,vt)||vt!=base+0x2c932b8||
        !Read(r,out.address+0x6c8,length)||length!=9||!Read(r,out.address+0x6d0,capacity)||capacity<9||capacity>1048576||
        !Read(r,out.address+0x6b8,out.namePointer)||!r.read(r.user,out.namePointer,out.name,10*sizeof(wchar_t))||
        !Read(r,out.address+0x10,out.raw10)||!Read(r,out.address+0x660,out.raw660)||!Read(r,out.address+0x6a2,out.flag6A2)||
        !Read(r,out.address+0x70,out.resource)||!out.resource||!Read(r,out.address+0x78,out.context)||
        !Read(r,out.resource+0xa8,out.meshCount)||!Read(r,out.resource+0xb0,out.meshTable)||
        !Read(r,out.resource+0x298,out.streamTable)||!Read(r,out.resource+0x328,out.resourceFlag328))return false;
    return out.name[9]==0;
}
inline Result Capture(const Reader& r,std::uintptr_t base,std::uintptr_t actor,std::uint32_t index,
    std::uintptr_t interfaceAddress,Record& out) noexcept {
    out.actor=actor;out.index=index;out.interfaceAddress=interfaceAddress;
    if(!Read(r,actor+0x40,out.state)||out.state!=5)return Result::Ignored;
    if(!Read(r,actor+0x44,out.nextState)||!Read(r,actor+0xa9c,out.resetCounter)||out.resetCounter||
        !Read(r,actor+0x37c,out.nativeGender)||out.nativeGender>1||!Read(r,actor+0x830,out.flags830To835)||
        !Read(r,actor+0x708,out.candidate)||!Read(r,actor+0x258,out.current)||!Read(r,actor+0x870,out.descriptor))return Result::Retry;
    if(!Header(out.candidate)||!Header(out.current)||!Header(out.descriptor))return Result::Refused;
    if(out.candidate!=out.current||out.current!=out.descriptor)return Result::Retry;
    std::memcpy(&out.appearanceSelector,out.current.data()+0xc,4);
    if(!Read(r,actor+0x858,out.assembly)||!out.assembly||!Read(r,actor+0xa8,out.target)||!out.target||
        !Read(r,actor+0x860,out.faceGenWrapper)||!Read(r,actor+0xa18,out.drawA18))return Result::Retry;
    std::uintptr_t part=0;
    if(!Read(r,out.assembly+0x28,part)||!ReadModel(r,base,part,out.face)||
        !Read(r,out.assembly+0x30,part)||!ReadModel(r,base,part,out.body))return Result::Retry;
    Layout layout{};if(!r.layout(r.user,out.appearanceSelector,layout)||!layout.name)return Result::SourceMismatch;
    bool matches=out.face.category==0&&out.body.category==1&&out.face.meshCount==layout.meshCount&&
        !std::memcmp(out.face.name,layout.name,10*sizeof(wchar_t))&&out.face.meshTable&&out.face.streamTable;
    for(std::size_t i=0;i<SelectedMeshes;i++){
        const auto& source=layout.selected[i];auto& mesh=out.selected[i];
        if(source.index>=out.face.meshCount||source.streamCount<1||source.streamCount>2)return Result::SourceMismatch;
        mesh.index=source.index;mesh.vertexCount=source.vertexCount;mesh.address=out.face.meshTable+source.index*0x60;
        std::uint16_t streams=0;
        if(!Read(r,mesh.address+0x1a,streams)||streams>2||!Read(r,mesh.address+0x28,mesh.indices)||!mesh.indices)return Result::Retry;
        mesh.streamCount=streams;matches=matches&&streams==source.streamCount;
        if(streams!=source.streamCount)return Result::SourceMismatch;
        for(std::size_t j=0;j<streams;j++){
            auto& s=mesh.streams[j];if(!Read(r,mesh.indices+j*4,s.index)||s.index>=64)return Result::Refused;
            s.record=out.face.streamTable+s.index*0x40;
            if(!Read(r,s.record+8,s.stride)||!Read(r,s.record+12,s.factor)||!Read(r,s.record+16,s.wrapper)||!s.wrapper||
                !Read(r,s.record+24,s.offset)||!Read(r,s.wrapper+0x20,s.gpu)||!s.gpu||!Read(r,s.wrapper+0x28,s.wrapperBytes))return Result::Retry;
            matches=matches&&s.index==source.indices[j]&&!s.factor&&s.stride==source.strides[j]&&s.offset==source.offsets[j]&&
                s.wrapperBytes==source.wrapperBytes&&std::uint64_t(s.offset)+std::uint64_t(s.stride)*source.vertexCount<=s.wrapperBytes;
        }
    }
    std::uintptr_t assemblyAgain=0,targetAgain=0,partAgain=0,vtAgain=0;std::uint32_t stateAgain=0,indexAgain=0,resetAgain=0;
    Face currentAgain{},descriptorAgain{};Model faceAgain{},bodyAgain{};
    if(!Read(r,actor+0x858,assemblyAgain)||assemblyAgain!=out.assembly||!Read(r,actor+0x40,stateAgain)||stateAgain!=5||
        !Read(r,actor+0x258,currentAgain)||currentAgain!=out.current||!Read(r,actor+0x870,descriptorAgain)||descriptorAgain!=out.descriptor||
        !Read(r,actor,vtAgain)||vtAgain!=base+0x2c97ee0||!Read(r,actor+0xaa0,indexAgain)||indexAgain!=index||
        !Read(r,actor+0xa9c,resetAgain)||resetAgain||!Read(r,actor+0xa8,targetAgain)||targetAgain!=out.target||
        !Read(r,out.assembly+0x28,partAgain)||!ReadModel(r,base,partAgain,faceAgain)||!SameModel(out.face,faceAgain)||
        !Read(r,out.assembly+0x30,partAgain)||!ReadModel(r,base,partAgain,bodyAgain)||!SameModel(out.body,bodyAgain))return Result::Retry;
    for(const auto& mesh:out.selected){
        std::uintptr_t indices=0;std::uint16_t count=0;
        if(!Read(r,mesh.address+0x28,indices)||indices!=mesh.indices||!Read(r,mesh.address+0x1a,count)||count!=mesh.streamCount)return Result::Retry;
        for(std::size_t j=0;j<count;j++){
            const auto& s=mesh.streams[j];Stream again{};
            if(!Read(r,mesh.indices+j*4,again.index)||again.index!=s.index||!Read(r,s.record+8,again.stride)||again.stride!=s.stride||
                !Read(r,s.record+12,again.factor)||again.factor!=s.factor||!Read(r,s.record+16,again.wrapper)||again.wrapper!=s.wrapper||
                !Read(r,s.record+24,again.offset)||again.offset!=s.offset||!Read(r,s.wrapper+0x20,again.gpu)||again.gpu!=s.gpu||
                !Read(r,s.wrapper+0x28,again.wrapperBytes)||again.wrapperBytes!=s.wrapperBytes)return Result::Retry;
        }
    }
    out.stable=true;out.sourceLoadedMetadata=true;out.sourceMatches=matches;
    return matches?Result::Captured:Result::SourceMismatch;
}
class Observer final {
public:
#ifdef CHR_THUMBNAIL_OBSERVATION_TEST
    void (*duringPin)(Observer*)=nullptr; // Deterministic concurrency-boundary injection; tests only.
    void (*duringRetire)(Observer*)=nullptr;
    void FinishPinForTest() noexcept {unsigned preparing=1;batch_.compare_exchange_strong(preparing,2);}
#endif
    Result Before(const Reader& r,std::uintptr_t base,std::uintptr_t interfaceAddress) noexcept {
        if(!r.read||!r.layout||!base)return Result::Ignored;
        std::uintptr_t vt=0,actor=0,callback=0;std::uint32_t index=0;
        if(!Read(r,interfaceAddress,vt)||vt!=base+0x2c97788||!Read(r,interfaceAddress+0x20,actor)||interfaceAddress!=actor+0xb0||
            !Read(r,interfaceAddress+0x28,callback)||callback!=base+0xcfbca0||!Read(r,actor,vt)||vt!=base+0x2c97ee0||
            !Read(r,actor+0xaa0,index)||index>=Count)return Result::Ignored;
        std::array<std::uintptr_t,Count> current{};
        if(!Read(r,base+0x3c160a0,current))return Result::Ignored;
        if(batch_.load(std::memory_order_acquire)==2 && current!=owners_){batch_.store(3,std::memory_order_release);return Result::Ignored;}
        if(current[index]!=actor)return Result::Ignored;
        std::uint32_t nativeState=0;
        if(!Read(r,actor+0x40,nativeState)||nativeState!=5)return Result::Ignored;
        for(std::size_t i=0;i<Count;i++){if(!current[i])return Result::Retry;for(std::size_t j=0;j<i;j++)if(current[i]==current[j])return Result::Refused;}
        unsigned ready=batch_.load(std::memory_order_acquire);
        if(!ready){
            for(std::size_t i=0;i<Count;i++){
                std::uintptr_t type=0;std::uint32_t nativeIndex=0;
                if(!Read(r,current[i],type)||type!=base+0x2c97ee0||!Read(r,current[i]+0xaa0,nativeIndex)||nativeIndex!=i)return Result::Refused;
            }
            unsigned zero=0;if(!batch_.compare_exchange_strong(zero,1))return Result::Retry;
            owners_=current;
#ifdef CHR_THUMBNAIL_OBSERVATION_TEST
            if(duringPin)duringPin(this);
#endif
            unsigned preparing=1;
            if(!batch_.compare_exchange_strong(preparing,2,std::memory_order_acq_rel))return Result::Ignored;
            ready=2;
        }
        if(ready!=2||current!=owners_||retired_[index].load(std::memory_order_acquire))return Result::Ignored;
        unsigned idle=0;if(!states_[index].compare_exchange_strong(idle,1,std::memory_order_acq_rel))return Result::Ignored;
        Record record{};record.attempt=++attempts_[index];
        auto result=Capture(r,base,actor,index,interfaceAddress,record);
        std::array<std::uintptr_t,Count> again{};
        if(!Read(r,base+0x3c160a0,again)||again!=owners_){batch_.store(3,std::memory_order_release);result=Result::Retry;}
        if(retired_[index].load(std::memory_order_acquire))result=Result::Retry;
        if(result==Result::Captured||result==Result::SourceMismatch||result==Result::Refused){
            record.result=result;records_[index]=record;states_[index].store(2,std::memory_order_release);
        }else if(attempts_[index]>=64){record.result=Result::Refused;records_[index]=record;states_[index].store(2,std::memory_order_release);}
        else states_[index].store(0,std::memory_order_release);
        return result;
    }
    bool Drain(std::size_t index,Record& output) noexcept {
        if(index>=Count)return false;unsigned ready=2;
        if(!states_[index].compare_exchange_strong(ready,3,std::memory_order_acq_rel))return false;
        output=records_[index];return true;
    }
    void Retire(std::uintptr_t actor) noexcept {
        unsigned phase=batch_.load(std::memory_order_acquire);
        if(phase==1){
#ifdef CHR_THUMBNAIL_OBSERVATION_TEST
            if(duringRetire)duringRetire(this);
#endif
            if(batch_.compare_exchange_strong(phase,3,std::memory_order_acq_rel))return;
            // CAS updates phase: initialization may have won1->2, in which case
            // this retirement must still reach its now-published owner slot.
        }
        if(phase!=2)return;
        for(std::size_t i=0;i<Count;i++)if(owners_[i]==actor){retired_[i].store(true,std::memory_order_release);return;}
    }
private:
    std::atomic<unsigned> batch_{0};std::array<std::uintptr_t,Count> owners_{};
    std::atomic<unsigned> states_[Count]{};std::atomic<bool> retired_[Count]{};
    std::uint32_t attempts_[Count]{};Record records_[Count]{};
};
} // namespace chr::render::thumbnail
