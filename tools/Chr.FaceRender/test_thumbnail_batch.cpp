#include "thumbnail_batch.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <limits>
#include <thread>
#include <vector>
using namespace chr::render::thumbnail;
namespace {
std::atomic<unsigned> checks{0};
void Check(bool condition,const char* message){checks.fetch_add(1);if(!condition){std::fprintf(stderr,"FAIL: %s\n",message);std::abort();}}
bool Same(Ticket a,Ticket b){return a.epoch==b.epoch&&a.bindingSerial==b.bindingSerial&&a.index==b.index;}
void Put(std::array<std::uint8_t,DraftBytes>& d,std::size_t off,std::uint32_t value){for(unsigned j=0;j<4;j++)d[off+j]=static_cast<std::uint8_t>(value>>(8*j));}
std::array<OwnerDraft,SlotCount> Owners(){
    std::array<OwnerDraft,SlotCount> a{};
    for(std::size_t i=0;i<SlotCount;i++){
        auto& o=a[i];o.actor=0x10000+i*0x100;o.model=0x20000+i*0x100;o.resource=0x30000;o.context=0x40000;
        o.draft[0]='F';o.draft[1]='A';o.draft[2]='C';o.draft[3]='E';Put(o.draft,4,4);Put(o.draft,8,288);
        o.draft[0x30]=static_cast<std::uint8_t>(i+100);o.nativeBodyType=static_cast<std::uint32_t>(i%2);
    }return a;
}
using Patches=std::array<std::uint64_t,SlotCount>;
void NoSelections(Batch& batch,const std::array<OwnerDraft,SlotCount>& owners){for(const auto& o:owners)Check(!batch.Select(o.model,o.resource,o.context),"native fallback");}
void Complete(Batch& batch,const std::array<OwnerDraft,SlotCount>& owners,Patches& patches){
    for(std::size_t i=0;i<SlotCount;i++){
        Work w{};Check(batch.Acquire(w),"acquire all15");Check(w.ticket.index==i,"ordered acquisition");
        patches[i]=1000+i;Check(w.owner.draft==owners[i].draft,"copied exact draft");
        Check(batch.Publish(w.ticket,&patches[i])==(i+1==SlotCount?PublishResult::BatchReady:PublishResult::Accepted),"publish barrier");
        if(i+1<SlotCount){Check(!batch.AllReady(),"not partially ready");NoSelections(batch,owners);}
    }
    Check(batch.AllReady(),"wholebatch ready");Work sentinel{{99,88,7},{}};Work unchanged=sentinel;
    Check(!batch.Acquire(sentinel)&&Same(sentinel.ticket,unchanged.ticket),"no duplicate work");
}
void BarrierAndRetirement(){
    Batch b;auto owners=Owners();Patches patches{};std::uint64_t epoch=99;
    Check(b.Closed()&&!b.Active()&&!b.AllReady(),"initial closed");Check(b.Begin(owners,epoch)&&epoch==1,"first epoch");
    Complete(b,owners,patches);
    for(std::size_t i=0;i<SlotCount;i++){
        const auto& o=owners[i];Ticket t{};Check(b.FindOwner(o.actor,t)&&t.index==i&&t.epoch==epoch,"find unique owner");
        const auto* borrowed=static_cast<const std::uint64_t*>(b.Select(o.model,o.resource,o.context));Check(borrowed==&patches[i],"shared resource distinct model");
        Check(b.Select(t,o.model,o.resource,o.context)==borrowed,"ticket qualified selection");
        auto wrong=t;++wrong.bindingSerial;Check(!b.Select(wrong,o.model,o.resource,o.context),"wrong serial selection refused");
        wrong=t;++wrong.epoch;Check(!b.Select(wrong,o.model,o.resource,o.context),"wrong epoch selection refused");
        Check(!b.Select(t,owners[(i+1)%SlotCount].model,o.resource,o.context),"ticket cannot select another model");
        Check(!b.Select(t,o.model,o.resource+1,o.context)&&!b.Select(t,o.model,o.resource,o.context+1),"ticket requires exact resource/context");
        Check(!b.Select(o.model,o.resource+1,o.context)&&!b.Select(o.model,o.resource,o.context+1),"exact identity");
        Check(b.Publish(t,&patches[(i+1)%SlotCount])==PublishResult::NotAcquired,"duplicate publish rejected");
        Check(!b.Cancel(t),"late completed timeout ignored");
        Check(b.RetireOwner(o.actor,t),"retire specific ready owner");Check(!b.Select(o.model,o.resource,o.context),"retired fallback");
        Check(!b.Select(t,o.model,o.resource,o.context),"retired ticket cannot select");
        Check(*borrowed==1000+i,"borrowed patch retained by caller");Check(!b.RetireOwner(o.actor,t),"no double retire");
        for(std::size_t j=i+1;j<SlotCount;j++)Check(b.Select(owners[j].model,owners[j].resource,owners[j].context)==&patches[j],"later candidates retained");
        Check(b.AllReady()==(i+1<SlotCount),"barrier survives partial retirement");
    }
    Check(b.Closed()&&b.Inspect().retired==15,"last retirement closes");
}
void SelectionAddressReuse(){
    Batch b;auto owners=Owners();Patches oldPatches{},newPatches{};std::uint64_t epoch{};
    Check(b.Begin(owners,epoch),"selection original begin");Complete(b,owners,oldPatches);
    std::array<Ticket,SlotCount> oldTickets{};std::array<const void*,SlotCount> borrows{};
    for(std::size_t i=0;i<SlotCount;i++){
        const auto& o=owners[i];Check(b.FindOwner(o.actor,oldTickets[i]),"save original ticket");
        borrows[i]=b.Select(oldTickets[i],o.model,o.resource,o.context);Check(borrows[i]==&oldPatches[i],"save immutable borrow");
    }
    // A new generation intentionally reuses ALL opaque native identities.
    Check(b.Begin(owners,epoch)&&epoch==2,"begin with exact address reuse");
    for(std::size_t i=0;i<SlotCount;i++){const auto& o=owners[i];Check(!b.Select(oldTickets[i],o.model,o.resource,o.context),"old ticket hidden while building");}
    Complete(b,owners,newPatches);
    for(std::size_t i=0;i<SlotCount;i++){
        const auto& o=owners[i];Ticket current{};Check(b.FindOwner(o.actor,current),"new reused owner ticket");
        Check(!b.Select(oldTickets[i],o.model,o.resource,o.context),"old epoch cannot select reused model");
        auto mixed=current;mixed.bindingSerial=oldTickets[i].bindingSerial;
        Check(!b.Select(mixed,o.model,o.resource,o.context),"new epoch plus old serial cannot select");
        Check(b.Select(current,o.model,o.resource,o.context)==&newPatches[i],"new ticket selects current patch");
        Check(borrows[i]==&oldPatches[i]&&*static_cast<const std::uint64_t*>(borrows[i])==1000+i,"old borrowed patch remains externally retained");
    }
    b.Close();for(std::size_t i=0;i<SlotCount;i++)Check(*static_cast<const std::uint64_t*>(borrows[i])==1000+i,"Close never frees borrowed patches");
}
void RefusalsAndStale(){
    auto owners=Owners();Batch b;std::uint64_t epoch=0;Check(b.Begin(owners,epoch),"begin valid");Work old;Check(b.Acquire(old),"old work");
    auto bad=owners;bad[1].model=bad[0].model;std::uint64_t unchanged=123;
    Check(!b.Begin(bad,unchanged)&&unchanged==123&&b.CurrentEpoch()==epoch,"invalid begin preserves batch/output");
    for(unsigned kind=0;kind<8;kind++){
        bad=owners;switch(kind){case 0:bad[0].actor=0;break;case 1:bad[1].actor=bad[0].actor;break;case 2:bad[0].resource=0;break;case 3:bad[0].context=0;break;case 4:bad[0].nativeBodyType=2;break;case 5:bad[0].draft[4]=5;break;case 6:bad[0].draft[8]=0;break;case 7:bad[0].appearanceSelector=10;break;}
        Check(!b.Begin(bad,unchanged)&&unchanged==123,"invalid inputs refused");
    }
    Patches patches{};Check(b.Publish(old.ticket,nullptr)==PublishResult::InvalidPatch,"null patch refused");
    Ticket pending;Check(b.FindOwner(owners[1].actor,pending),"pending owner ticket");Check(b.Publish(pending,&patches[1])==PublishResult::NotAcquired,"must acquire first");
    Ticket altered=old.ticket;++altered.bindingSerial;Check(b.Publish(altered,&patches[0])==PublishResult::Stale,"binding serial guard");
    altered=old.ticket;altered.index=15;Check(b.Publish(altered,&patches[0])==PublishResult::Stale,"index guard");
    Check(b.RetireOwner(owners[7].actor),"pending retirement closes batch");Check(b.Closed(),"partial batch cancelled");
    Check(b.Publish(old.ticket,&patches[0])==PublishResult::Stale,"old completion refused");NoSelections(b,owners);
    Check(b.Begin(owners,epoch)&&epoch==2,"new epoch same addresses");Check(!b.Cancel(old.ticket),"stale cancel cannot close new");
    Check(!b.RetireOwner(owners[0].actor,old.ticket),"stale retire cannot close address reuse");Check(b.Active(),"new active after stale calls");
    Work next;Check(b.Acquire(next),"new work");Check(next.ticket.bindingSerial>old.ticket.bindingSerial,"serial never reused");
    Check(b.Publish(old.ticket,&patches[0])==PublishResult::Stale,"ABA no resurrection");
    Check(b.Cancel(next.ticket)&&b.Closed(),"current timeout closes complete fallback");
    Check(!b.Cancel(next.ticket),"cancel idempotent");b.Close();Check(b.Begin(owners,epoch)&&epoch==3,"close never resets epoch");
    // Input copies survive caller edits. Acquire must not read the owner's source.
    auto original=owners[0].draft;owners[0].draft[0x30]^=0xff;Check(b.Acquire(next)&&next.owner.draft==original,"draft owned by coordinator");
}
void Bounds(){
    const auto max=std::numeric_limits<std::uint64_t>::max();
    Check(!CanAdvance(max,1,max)&&!CanAdvance(max-14,15,max)&&CanAdvance(max-15,15,max),"checked counter no-wrap");
    Check(!CanAdvance(3,1,2),"counter beyond limit refused");auto owners=Owners();std::uint64_t e=0;
    Batch limited({2,30});Check(limited.Begin(owners,e)&&e==1,"bounded epoch1");Work old;Check(limited.Acquire(old),"bound work");
    Check(limited.Begin(owners,e)&&e==2,"bounded epoch2");Check(!limited.Begin(owners,e)&&e==2,"bounded exhaustion");
    Check(limited.Inspect().phase==Phase::Exhausted&&limited.Closed(),"exhausted closes");limited.Close();Check(!limited.Begin(owners,e),"cannot reset exhaustion");
    Check(limited.Publish(old.ticket,&e)==PublishResult::Stale,"exhaustion stale completion");
    Batch bindings({99,29});Check(bindings.Begin(owners,e)&&!bindings.Begin(owners,e),"binding limit independently enforced");
    Batch zero({0,0});e=999;Check(!zero.Begin(owners,e)&&e==999,"zero bounds fail unchanged");
    Batch production;Patches patches{};std::uint64_t priorSerial=0;
    for(std::uint64_t visit=1;visit<=512;visit++){
        Check(production.Begin(owners,e)&&e==visit,"production visit bound");
        for(std::size_t i=0;i<SlotCount;i++){Work w;Check(production.Acquire(w)&&w.ticket.bindingSerial==++priorSerial,"production no ordinal reuse");Check(production.Publish(w.ticket,&patches[i])==(i==14?PublishResult::BatchReady:PublishResult::Accepted),"production publish");}
        production.Close();
    }
    Check(!production.Begin(owners,e)&&e==512&&priorSerial==7680,"exact default exhaustion");
}
void Concurrent(){
    auto owners=Owners();Batch b;std::uint64_t e{};Check(b.Begin(owners,e),"concurrent begin");Patches patches{};
    std::array<std::atomic<unsigned>,SlotCount> claimed{};std::atomic<unsigned> ready{0};std::vector<std::thread> threads;
    for(unsigned worker=0;worker<20;worker++)threads.emplace_back([&]{Work w;if(b.Acquire(w)){claimed[w.ticket.index].fetch_add(1);auto result=b.Publish(w.ticket,&patches[w.ticket.index]);Check(result==PublishResult::Accepted||result==PublishResult::BatchReady,"concurrent publication");if(result==PublishResult::BatchReady)ready.fetch_add(1);}});
    for(auto& t:threads)t.join();for(const auto& n:claimed)Check(n==1,"one job per immutable candidate");Check(ready==1&&b.AllReady(),"exactly one barrier publisher");
    // Worker holds only its value copy while another thread cancels/replaces.
    b.Close();Check(b.Begin(owners,e),"replace for controlled race");std::promise<void> acquired,release;auto releaseFuture=release.get_future();std::atomic<PublishResult> late{PublishResult::Accepted};
    std::thread work([&]{Work w;Check(b.Acquire(w),"race worker acquired");acquired.set_value();releaseFuture.wait();late=b.Publish(w.ticket,&patches[0]);});
    acquired.get_future().wait();Check(b.RetireOwner(owners[0].actor),"retire while CPU outside guard");Check(b.Begin(owners,e),"new begin while old worker retained");release.set_value();work.join();
    Check(late==PublishResult::Stale&&b.Active()&&!b.AllReady(),"old worker cannot publish into new batch");
    // Reentrant-style sequence is safe because no callback runs under the guard.
    Work w;Check(b.Acquire(w),"reentrant-style acquire");b.Close();std::uint64_t next{};Check(b.Begin(owners,next),"replacement from external work");Check(b.Publish(w.ticket,&patches[0])==PublishResult::Stale,"external close+begin safely refused");
}
}
int main(){BarrierAndRetirement();SelectionAddressReuse();RefusalsAndStale();Bounds();Concurrent();std::printf("Thumbnail batch: %u checks passed\n",checks.load());return 0;}
