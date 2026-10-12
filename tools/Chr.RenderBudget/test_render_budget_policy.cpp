#include "budget_policy.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>
using namespace chr::render_budget;
namespace {
unsigned checks=0;
void Check(bool value,const char* label){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",label);std::exit(1);}}
struct alignas(16) Config {std::array<unsigned char,ConfigSize> bytes{};unsigned char alignmentTail[8]{};};
void Budget(Config& c,std::uint32_t value){for(unsigned i=0;i<4;i++)c.bytes[BudgetOffset+i]=static_cast<unsigned char>(value>>(8*i));}
void Word(Config& c,std::size_t offset,std::uint64_t value){for(unsigned i=0;i<8;i++)c.bytes[offset+i]=static_cast<unsigned char>(value>>(8*i));}
Config Input(std::uint32_t budget){Config c;for(std::size_t i=0;i<ConfigSize;i++)c.bytes[i]=static_cast<unsigned char>((i*37+19)%251);Budget(c,budget);return c;}
void Copies(){
    for(auto budget:{0u,192u}){
        auto source=Input(budget);Config output;output.bytes.fill(0xCC);
        // Opaque borrowed pointer words are preserved without dereference/free.
        Word(source,0x178,0x7FF312345670ULL);Word(source,0x213,0x7FF498765432ULL);
        const auto before=source.bytes;
        Check(PrepareConfig(source.bytes.data(),ConfigSize,output.bytes.data(),ConfigSize)==CopyStatus::Ready,"accepted baseline/default");
        Check(source.bytes==before,"source untouched");Check(IsExactBudgetCopy(source.bytes.data(),output.bytes.data()),"only budget differs");
        for(std::size_t i=0;i<ConfigSize;i++)Check((i>=BudgetOffset&&i<BudgetOffset+4)||source.bytes[i]==output.bytes[i],"all opaque bytes retained");
    }
    auto source=Input(192);Config output;output.bytes.fill(0xA5);const auto before=output.bytes;
    auto Refuse=[&](CopyStatus expected,const void* s,std::size_t n,void* d,std::size_t size){Check(PrepareConfig(s,n,d,size)==expected,"expected refusal");Check(output.bytes==before,"refused output untouched");};
    Refuse(CopyStatus::Null,nullptr,ConfigSize,output.bytes.data(),ConfigSize);
    Refuse(CopyStatus::Null,source.bytes.data(),ConfigSize,nullptr,ConfigSize);
    Refuse(CopyStatus::Short,source.bytes.data(),ConfigSize-1,output.bytes.data(),ConfigSize);
    Refuse(CopyStatus::Short,source.bytes.data(),ConfigSize,output.bytes.data(),ConfigSize-1);
    Refuse(CopyStatus::Misaligned,source.bytes.data(),ConfigSize,output.bytes.data()+1,ConfigSize);
    for(auto budget:{1u,191u,193u,512u,0xFFFFFFFFu}){Budget(source,budget);Refuse(CopyStatus::UnsupportedBudget,source.bytes.data(),ConfigSize,output.bytes.data(),ConfigSize);}
    Budget(source,192);
    const auto maximum=std::numeric_limits<std::uintptr_t>::max();
    Refuse(CopyStatus::AddressOverflow,reinterpret_cast<const void*>(maximum-3),ConfigSize,output.bytes.data(),ConfigSize);
    Refuse(CopyStatus::AddressOverflow,source.bytes.data(),ConfigSize,reinterpret_cast<void*>(maximum-15),ConfigSize);
    auto saved=source.bytes;
    Check(PrepareConfig(source.bytes.data(),ConfigSize,source.bytes.data(),ConfigSize)==CopyStatus::Overlap,"same address refused");Check(saved==source.bytes,"self overlap untouched");
    alignas(16) std::array<unsigned char,ConfigSize*2> overlap{};std::memcpy(overlap.data(),source.bytes.data(),ConfigSize);auto old=overlap;
    Check(PrepareConfig(overlap.data(),ConfigSize,overlap.data()+16,ConfigSize)==CopyStatus::Overlap,"forward overlap");Check(overlap==old,"overlap no writes");
    Check(PrepareConfig(overlap.data()+16,ConfigSize,overlap.data(),ConfigSize)==CopyStatus::Overlap,"reverse overlap");
    for(auto offset:{std::size_t(0),std::size_t(3),ConfigSize-8}){
        source=Input(192);Word(source,offset,reinterpret_cast<std::uintptr_t>(source.bytes.data())+ConfigSize-1);
        Refuse(CopyStatus::InteriorReference,source.bytes.data(),ConfigSize,output.bytes.data(),ConfigSize);
    }
    std::uintptr_t end=123;Check(!SpanEnd(0,16,end)&&end==123,"null span refuses unchanged");Check(!SpanEnd(maximum-7,8,end),"checked span wrap");
}
void Dispatches(){
    auto source=Input(192);Config output;OneShotPolicy p;int calls=0;
    auto first=p.Dispatch(source.bytes.data(),ConfigSize,output.bytes.data(),ConfigSize,[&](const void* selected){
        ++calls;Check(selected==output.bytes.data(),"first uses retained copy");Check(p.State()==Phase::Forwarding,"forwarding phase");
        return p.Dispatch(source.bytes.data(),ConfigSize,output.bytes.data(),ConfigSize,[&](const void* nested){++calls;Check(nested==source.bytes.data(),"nested original");return 17;});
    });
    Check(first==17&&calls==2&&p.State()==Phase::Complete,"reentrant exactly once each");const auto preserved=output.bytes;
    p.Dispatch(source.bytes.data(),ConfigSize,output.bytes.data(),ConfigSize,[&](const void* duplicate){++calls;Check(duplicate==source.bytes.data(),"duplicate original");});
    Check(calls==3&&output.bytes==preserved,"duplicate leaves retained copy");
    OneShotPolicy refusal;Budget(source,512);refusal.Dispatch(source.bytes.data(),ConfigSize,output.bytes.data(),ConfigSize,[&](const void* s){++calls;Check(s==source.bytes.data(),"refusal fallback");});
    Budget(source,192);refusal.Dispatch(source.bytes.data(),ConfigSize,output.bytes.data(),ConfigSize,[&](const void* s){++calls;Check(s==source.bytes.data(),"refusal consumes one shot");});
    Check(calls==5&&refusal.LastCopyStatus()==CopyStatus::UnsupportedBudget,"no refusal retry");
    OneShotPolicy throws;
    try {throws.Dispatch(source.bytes.data(),ConfigSize,output.bytes.data(),ConfigSize,[](const void*)->int{throw 19;});Check(false,"exception propagated");}catch(int value){Check(value==19&&throws.State()==Phase::Complete,"exception preserves terminal state");}
    OneShotPolicy concurrent;std::atomic<unsigned> total{0},copies{0};std::vector<std::thread> threads;
    for(unsigned i=0;i<16;i++)threads.emplace_back([&]{concurrent.Dispatch(source.bytes.data(),ConfigSize,output.bytes.data(),ConfigSize,[&](const void* s)noexcept{total.fetch_add(1);if(s==output.bytes.data())copies.fetch_add(1);});});
    for(auto& t:threads)t.join();Check(total==16&&copies==1&&concurrent.State()==Phase::Complete,"concurrent one copy/all forwarded");
}
void Queues(){
    std::array<QueueSnapshot,4> good{};
    for(std::size_t i=0;i<good.size();i++)good[i]={0x10000+i*0x100,0x100000+i*0x10000,0x100000+i*0x10000,
        0x102000+i*0x10000,0x108000+i*0x10000,0,512,true,true,true,8192,8192};
    Check(ValidateQueues(good.data(),4)==QueueStatus::Ready,"fresh four queues");
    for(auto count:{0u,1u,192u,511u,512u})for(auto used:{0u,1u,512u}){
        auto q=good;for(auto& x:q){x.count=count;x.usedEnd=x.begin+used*16;}
        Check(ValidateQueues(q.data(),4)==QueueStatus::Ready,"independent native used-end/count");
    }
    Check(ValidateQueues(nullptr,4)==QueueStatus::Null,"null queues");Check(ValidateQueues(good.data(),3)==QueueStatus::Null,"missing queue");
    auto Reject=[&](auto edit,QueueStatus expected){for(std::size_t i=0;i<4;i++){auto q=good;edit(q[i]);Check(ValidateQueues(q.data(),4)==expected,"queue refusal in every slot");}};
    Reject([](auto& q){q.identity=0;},QueueStatus::Null);
    Reject([](auto& q){q.staging=0;},QueueStatus::Null);
    Reject([](auto& q){q.begin=0;},QueueStatus::Null);
    Reject([](auto& q){q.headerReadable=false;},QueueStatus::Unreadable);
    Reject([](auto& q){q.vectorReadable=false;},QueueStatus::Unreadable);
    Reject([](auto& q){q.stagingReadable=false;},QueueStatus::Unreadable);
    Reject([](auto& q){q.vectorReadableBytes=8191;},QueueStatus::Unreadable);
    Reject([](auto& q){q.stagingReadableBytes=8191;},QueueStatus::Unreadable);
    Reject([](auto& q){q.capacity=192;},QueueStatus::Capacity);
    Reject([](auto& q){q.count=513;},QueueStatus::Count);
    Reject([](auto& q){q.count=0xFFFFFFFF;},QueueStatus::Count);
    Reject([](auto& q){q.reservedEnd-=16;},QueueStatus::VectorExtent);
    Reject([](auto& q){q.reservedEnd+=16;},QueueStatus::VectorExtent);
    Reject([](auto& q){q.usedEnd=q.begin-16;},QueueStatus::UsedExtent);
    Reject([](auto& q){q.usedEnd=q.reservedEnd+16;},QueueStatus::UsedExtent);
    Reject([](auto& q){q.usedEnd=q.begin+1;},QueueStatus::UsedExtent);
    Reject([](auto& q){q.staging=std::numeric_limits<std::uintptr_t>::max()-8191;},QueueStatus::AddressOverflow);
    Reject([](auto& q){q.begin=std::numeric_limits<std::uintptr_t>::max()-8191;},QueueStatus::AddressOverflow);
    Reject([](auto& q){q.staging=q.begin+16;},QueueStatus::Alias);
    auto q=good;q[3].identity=q[0].identity;Check(ValidateQueues(q.data(),4)==QueueStatus::Alias,"duplicate queue object");
    q=good;q[3].staging=q[0].staging;Check(ValidateQueues(q.data(),4)==QueueStatus::Alias,"shared staging");
    q=good;q[3].staging=q[0].begin-16;Check(ValidateQueues(q.data(),4)==QueueStatus::Alias,"cross queue partial overlap");
}
}
int main(){Copies();Dispatches();Queues();std::printf("Render budget policy: %u checks passed\n",checks);return 0;}
