#define CHR_THUMBNAIL_OBSERVATION_TEST
#include "thumbnail_observation.h"
#include <map>
#include <vector>
#include <cstdio>
#include <cstring>
using namespace chr::render::thumbnail;
namespace {
unsigned checks=0,failures=0;
void Check(bool v){++checks;if(!v){++failures;std::printf("FAIL %u\n",checks);}}
struct Memory {
    std::map<std::uintptr_t,std::vector<unsigned char>> bytes;
    std::uintptr_t base=0x140000000ull,actors[Count]{};
    unsigned reads=0;bool unstable=false;
    Observer* retireObserver=nullptr;std::uintptr_t retireAt=0,retireActor=0,mutateAt=0;unsigned mutateReads=0;
    Layout expected{};
    void allocate(std::uintptr_t at,std::size_t n){bytes.emplace(at,std::vector<unsigned char>(n));}
    template<class T>void put(std::uintptr_t at,const T& value){
        auto i=bytes.upper_bound(at);--i;std::memcpy(i->second.data()+at-i->first,&value,sizeof(T));
    }
    static bool Read(void* ptr,std::uintptr_t at,void* out,std::size_t n){
        auto& m=*static_cast<Memory*>(ptr);++m.reads;
        auto i=m.bytes.upper_bound(at);if(i==m.bytes.begin())return false;--i;
        if(at-i->first>i->second.size()||n>i->second.size()-(at-i->first))return false;
        std::memcpy(out,i->second.data()+at-i->first,n);
        if(m.retireObserver && at==m.retireAt)m.retireObserver->Retire(m.retireActor);
        if(m.mutateAt && at==m.mutateAt && ++m.mutateReads>=2)std::memset(out,0,n);
        if(m.unstable && at==m.base+0x3c160a0){auto* a=static_cast<std::uintptr_t*>(out);a[0]++;}
        return true;
    }
    static bool LayoutFor(void* ptr,std::uint32_t selector,Layout& result){
        if(selector!=0)return false;result=static_cast<Memory*>(ptr)->expected;return true;
    }
    Reader reader(){return {this,Read,LayoutFor};}
    Memory(){
        allocate(base+0x3c160a0,Count*8);
        expected.name=L"FG_A_0100";expected.meshCount=17;
        for(unsigned i=0;i<4;i++)expected.selected[i]={13+i,30u+i,2,{(13+i)*2,(13+i)*2+1},{12,40},{1000u+i*1000,1500u+i*1000},801312};
        for(unsigned index=0;index<Count;index++){
            const auto actor=std::uintptr_t(0x200000000ull+index*0x100000);actors[index]=actor;
            allocate(actor,0xb20);put(actor,base+0x2c97ee0);put(actor+0xaa0,index);put(actor+0x40,5u);put(actor+0x44,5u);
            put(actor+0xb0,base+0x2c97788);put(actor+0xd0,actor);put(actor+0xd8,base+0xcfbca0);
            Face f{};std::memcpy(f.data(),"FACE",4);std::uint32_t version=4,size=288;
            std::memcpy(f.data()+4,&version,4);std::memcpy(f.data()+8,&size,4);f[0x30]=static_cast<unsigned char>(index);
            put(actor+0x708,f);put(actor+0x258,f);put(actor+0x870,f);
            const auto assembly=actor+0x2000;allocate(assembly,0x400);put(actor+0x858,assembly);put(actor+0xa8,actor+0x9000);
            put(actor+0xa18,actor+0xa000);
            for(unsigned role=0;role<2;role++){
                const auto part=actor+0x3000+role*0x1000,model=part+0x200,resource=part+0x10000,name=part+0xb00;
                allocate(part,0x200);allocate(model,0x800);allocate(name,32);allocate(resource,0x400);
                put(assembly+0x28+role*8,part);put(part+0x10,model);put(part+0x148,role);put(model,base+0x2c932b8);
                put(model+0x6c8,std::uint64_t(9));put(model+0x6d0,std::uint64_t(9));put(model+0x6b8,name);
                wchar_t text[10]{};std::memcpy(text,role?L"fc_m_0000":L"FG_A_0100",sizeof(text));put(name,text);
                put(model+0x70,resource);put(model+0x78,actor+0x70000+role*0x1000);put(resource+0xa8,role?42u:17u);
                if(role)continue;
                const auto meshes=actor+0x20000,streams=actor+0x30000,wrapper=actor+0x40000;
                allocate(meshes,17*0x60);allocate(streams,34*0x40);allocate(wrapper,0x100);
                put(resource+0xb0,meshes);put(resource+0x298,streams);put(wrapper+0x20,actor+0x80000);put(wrapper+0x28,801312u);
                for(unsigned i=0;i<4;i++){
                    const auto& spec=expected.selected[i];const auto mesh=meshes+spec.index*0x60,indices=actor+0x50000+i*0x100;
                    allocate(indices,8);put(mesh+0x1a,std::uint16_t(2));put(mesh+0x28,indices);
                    for(unsigned j=0;j<2;j++){
                        put(indices+j*4,spec.indices[j]);const auto s=streams+spec.indices[j]*0x40;
                        put(s+8,spec.strides[j]);put(s+16,wrapper);put(s+24,spec.offsets[j]);
                    }
                }
            }
            put(base+0x3c160a0+index*8,actor);
        }
    }
};
void Tests(){
    Memory m;Observer observer;
    const auto before=m.bytes;
    for(unsigned i=0;i<Count;i++){
        Check(observer.Before(m.reader(),m.base,m.actors[i]+0xb0)==Result::Captured);
        Record r{};Check(observer.Drain(i,r));Check(r.actor==m.actors[i]&&r.index==i&&r.state==5);
        Check(r.candidate==r.current&&r.current==r.descriptor&&r.current[0x30]==i);
        Check(r.stable&&r.sourceLoadedMetadata&&r.sourceMatches);Check(r.face.raw10==0&&r.face.raw660==0);
        for(const auto& mesh:r.selected){Check(mesh.streamCount==2);Check(mesh.streams[0].gpu&&mesh.streams[0].wrapperBytes==801312);}
        Check(!observer.Drain(i,r));Check(observer.Before(m.reader(),m.base,m.actors[i]+0xb0)==Result::Ignored);
    }
    Check(m.bytes==before); // All simulated engine memory remained byte exact.
    {Observer o;Memory x;x.put(x.actors[0],x.base+0x2c98210);const auto count=x.reads;
        Check(o.Before(x.reader(),x.base,x.actors[0]+0xb0)==Result::Ignored);Check(x.reads-count<8);}
    {Observer o;Memory x;for(unsigned i=0;i<100;i++){x.put(x.actors[0]+0x40,4u);Check(o.Before(x.reader(),x.base,x.actors[0]+0xb0)==Result::Ignored);}
        x.put(x.actors[0]+0x40,5u);Check(o.Before(x.reader(),x.base,x.actors[0]+0xb0)==Result::Captured);}
    {Observer o;Memory x;x.put(x.actors[0]+0xaa0,15u);Check(o.Before(x.reader(),x.base,x.actors[0]+0xb0)==Result::Ignored);}
    {Observer o;Memory x;x.put(x.actors[0]+0xd8,x.base+1);Check(o.Before(x.reader(),x.base,x.actors[0]+0xb0)==Result::Ignored);}
    {Observer o;Memory x;x.put(x.base+0x3c160a0,std::uintptr_t(0));Check(o.Before(x.reader(),x.base,x.actors[1]+0xb0)==Result::Retry);}
    {Observer o;Memory x;x.put(x.base+0x3c160a0+8,x.actors[0]);Check(o.Before(x.reader(),x.base,x.actors[0]+0xb0)==Result::Refused);}
    {Observer o;Memory x;const auto a=x.actors[0];x.put(a+0xa9c,1u);Check(o.Before(x.reader(),x.base,a+0xb0)==Result::Retry);
        x.put(a+0xa9c,0u);Check(o.Before(x.reader(),x.base,a+0xb0)==Result::Captured);}
    {Observer o;Memory x;const auto a=x.actors[0];x.put(a+0x258+0x30,std::uint8_t(99));Check(o.Before(x.reader(),x.base,a+0xb0)==Result::Retry);
        x.put(a+0x258+0x30,std::uint8_t(0));Check(o.Before(x.reader(),x.base,a+0xb0)==Result::Captured);}
    {Observer o;Memory x;const auto a=x.actors[0];x.put(a+0x258,std::uint32_t(0));Check(o.Before(x.reader(),x.base,a+0xb0)==Result::Refused);Record r{};Check(o.Drain(0,r)&&r.result==Result::Refused);}
    {Observer o;Memory x;const auto a=x.actors[0];x.put(a+0x30000+26*0x40+8,24u);Check(o.Before(x.reader(),x.base,a+0xb0)==Result::SourceMismatch);
        Record r{};Check(o.Drain(0,r)&&r.sourceLoadedMetadata&&!r.sourceMatches);}
    {Observer o;Memory x;const auto a=x.actors[0];x.put(a+0x40000+0x20,std::uintptr_t(0));Check(o.Before(x.reader(),x.base,a+0xb0)==Result::Retry);
        x.put(a+0x40000+0x20,a+0x80000);Check(o.Before(x.reader(),x.base,a+0xb0)==Result::Captured);}
    {Observer o;Memory x;const auto a=x.actors[0];x.unstable=true;Check(o.Before(x.reader(),x.base,a+0xb0)==Result::Ignored);}
    {Observer o;Memory x;const auto a=x.actors[0];x.put(a+0x858,std::uintptr_t(0));
        for(unsigned i=0;i<64;i++)Check(o.Before(x.reader(),x.base,a+0xb0)==Result::Retry);
        Record r{};Check(o.Drain(0,r)&&r.result==Result::Refused&&r.attempt==64);}
    {Observer o;Memory x;Check(o.Before(x.reader(),x.base,x.actors[0]+0xb0)==Result::Captured);
        o.Retire(x.actors[1]);Check(o.Before(x.reader(),x.base,x.actors[1]+0xb0)==Result::Ignored);
        Check(o.Before(x.reader(),x.base,x.actors[2]+0xb0)==Result::Captured); // Remaining batch unaffected.
        Record r{};Check(!o.Drain(1,r));}
    {Observer o;Memory x;const auto a=x.actors[0];x.retireObserver=&o;x.retireActor=a;x.retireAt=a+0x870;
        Check(o.Before(x.reader(),x.base,a+0xb0)==Result::Retry);Record r{};Check(!o.Drain(0,r));
        x.retireObserver=nullptr;Check(o.Before(x.reader(),x.base,a+0xb0)==Result::Ignored);}
    {Observer o;Memory x;const auto a=x.actors[0];x.mutateAt=a+0x3200+0x70;
        Check(o.Before(x.reader(),x.base,a+0xb0)==Result::Retry);Record r{};Check(!o.Drain(0,r));}
    {Observer o;Memory x;const auto a=x.actors[0];Check(o.Before(x.reader(),x.base,a+0xb0)==Result::Captured);
        const auto original=x.actors[1];x.put(x.base+0x3c160a0+8,x.actors[2]);
        Check(o.Before(x.reader(),x.base,x.actors[1]+0xb0)==Result::Ignored);
        x.put(x.base+0x3c160a0+8,original);Check(o.Before(x.reader(),x.base,x.actors[1]+0xb0)==Result::Ignored);}
    {Observer o;Memory x;x.put(x.actors[14],x.base+0x2c98210);Check(o.Before(x.reader(),x.base,x.actors[0]+0xb0)==Result::Refused);}
    {Observer o;Memory x;o.duringPin=[](Observer* value){value->Retire(0x200000000ull);};
        Check(o.Before(x.reader(),x.base,x.actors[0]+0xb0)==Result::Ignored);
        o.duringPin=nullptr;Check(o.Before(x.reader(),x.base,x.actors[1]+0xb0)==Result::Ignored);
        Record r{};Check(!o.Drain(0,r));}
    {Observer o;Memory x;o.duringPin=[](Observer* value){value->Retire(0x200000000ull);};
        o.duringRetire=[](Observer* value){value->FinishPinForTest();};
        Check(o.Before(x.reader(),x.base,x.actors[0]+0xb0)==Result::Ignored);
        o.duringPin=nullptr;o.duringRetire=nullptr;
        Check(o.Before(x.reader(),x.base,x.actors[0]+0xb0)==Result::Ignored);
        Check(o.Before(x.reader(),x.base,x.actors[1]+0xb0)==Result::Captured);}
}
}
int main(){Tests();std::printf("Thumbnail observation: %u checks, %u failures\n",checks,failures);return failures?1:0;}
