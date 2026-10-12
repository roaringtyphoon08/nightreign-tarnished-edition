#include "face_work_queue.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <thread>

using namespace chr::render;
namespace {
unsigned checks=0;
void Check(bool ok) { ++checks; if(!ok) { std::fprintf(stderr,"FAIL check %u\n",checks); std::exit(1); } }
FaceOwnerKey Key(unsigned slot=0) { return {1,2,3+slot}; }
FaceDraft Draft(std::uint8_t value) { FaceDraft draft{}; for(std::size_t i=0;i<draft.size();++i) draft[i]=std::uint8_t(value+i); return draft; }
FaceOwnedResult Result(std::uint8_t value, std::size_t bytes=16) {
    return std::make_shared<const FaceResultBytes>(bytes,value);
}
void Basics() {
    FaceWorkQueue queue;
    FaceWorkTicket a{},b{},same{}; FaceWorkItem work{},next{};
    auto draft=Draft(1);
    Check(!queue.Enqueue(0,Key(),draft,a)); Check(!queue.Acquire(work));
    Check(!queue.Bind(4,Key())); Check(!queue.Bind(0,{}));
    Check(queue.Bind(0,Key())); Check(queue.Bind(0,Key()));
    Check(!queue.Bind(0,Key(1))); Check(!queue.Cancel(0,Key(1)));
    Check(queue.Enqueue(0,Key(),draft,a)); Check(a && !a.attemptSerial);
    Check(queue.Enqueue(0,Key(),draft,same)); Check(same.draftSerial==a.draftSerial);
    Check(queue.Acquire(work)); Check(work.ticket.draftSerial==a.draftSerial && work.ticket.attemptSerial);
    Check(work.draft==draft); draft.fill(255); Check(work.draft==Draft(1)); // No caller-memory alias.
    Check(!queue.Acquire(next));
    Check(queue.Publish(a,Result(1))==FacePublishResult::Stale); // Enqueue is not an acquired job.
    Check(queue.Publish(work.ticket,nullptr)==FacePublishResult::InvalidResult);
    Check(queue.Publish(work.ticket,Result(1,0))==FacePublishResult::InvalidResult);
    Check(queue.Publish(work.ticket,Result(1,MaxFaceResultBytes+1))==FacePublishResult::InvalidResult);
    Check(queue.Publish(work.ticket,Result(1,MaxFaceResultBytes))==FacePublishResult::Accepted);
    const auto completed=queue.ReadResult(0,Key());
    Check(completed && completed.bytes->size()==MaxFaceResultBytes && completed.ticket.attemptSerial==work.ticket.attemptSerial);
    Check(queue.Publish(work.ticket,Result(2))==FacePublishResult::Stale);
    Check(!queue.Abandon(work.ticket));
    Check(queue.Enqueue(0,Key(),Draft(1),same)); Check(same.draftSerial==a.draftSerial);
    Check(!queue.Acquire(next)); Check(bool(queue.ReadResult(0,Key())));
    Check(queue.Enqueue(0,Key(),Draft(2),b)); Check(b.draftSerial>a.draftSerial);
    Check(!queue.ReadResult(0,Key())); Check(completed.bytes->at(0)==1); // Borrowed old CPU bytes survive.
    Check(queue.Acquire(work));
    FaceWorkTicket latest{};
    for(unsigned i=3;i<=255;++i) Check(queue.Enqueue(0,Key(),Draft(std::uint8_t(i)),latest));
    Check(!queue.Acquire(next));
    Check(queue.Publish(work.ticket,Result(2))==FacePublishResult::Stale);
    Check(queue.Acquire(next)); Check(next.draft==Draft(255) && next.ticket.draftSerial==latest.draftSerial);
    Check(queue.Publish(work.ticket,Result(2))==FacePublishResult::Stale); // Must not release newer active job.
    Check(!queue.Acquire(work));
    Check(queue.Publish(next.ticket,Result(255))==FacePublishResult::Accepted);
    Check(queue.ReadResult(0,Key()).bytes->at(0)==255);
    Check(queue.Cancel(0,Key())); Check(!queue.ReadResult(0,Key()));
    Check(queue.Enqueue(0,Key(),Draft(255),latest));
    Check(queue.Acquire(work)); Check(work.ticket.draftSerial!=next.ticket.draftSerial);
    Check(queue.Abandon(work.ticket)); Check(!queue.Abandon(work.ticket));
    Check(queue.Acquire(next));
    Check(next.ticket.draftSerial==work.ticket.draftSerial && next.ticket.attemptSerial!=work.ticket.attemptSerial);
    Check(queue.Publish(work.ticket,Result(42))==FacePublishResult::Stale); // Prior attempt cannot win a retry.
    Check(queue.Publish(next.ticket,Result(255))==FacePublishResult::Accepted);
    Check(queue.Retire(0,Key())); Check(!queue.Retire(0,Key()));
    Check(queue.Bind(0,Key())); // Even erroneous repeated caller identity gets a distinct binding serial.
    Check(queue.Enqueue(0,Key(),Draft(255),latest)); Check(queue.Acquire(work));
    Check(work.ticket.bindingSerial!=next.ticket.bindingSerial);
    Check(queue.Publish(next.ticket,Result(11))==FacePublishResult::Stale);
    Check(queue.Publish(work.ticket,Result(255))==FacePublishResult::Accepted);
    queue.Disable(); Check(queue.Disabled());
    Check(!queue.Bind(0,Key())); Check(!queue.Enqueue(0,Key(),Draft(1),latest));
    Check(!queue.ReadResult(0,Key())); Check(!queue.Acquire(work));
}
void FairnessAndCancel() {
    FaceWorkQueue queue;
    FaceWorkTicket tickets[4]{}; FaceWorkItem jobs[4]{},none{};
    for(unsigned i=0;i<4;++i) { Check(queue.Bind(i,Key(i))); Check(queue.Enqueue(i,Key(i),Draft(std::uint8_t(i)),tickets[i])); }
    for(unsigned i=0;i<4;++i) { Check(queue.Acquire(jobs[i])); Check(jobs[i].ticket.slot==i); }
    Check(!queue.Acquire(none));
    Check(queue.Enqueue(0,Key(),Draft(99),tickets[0]));
    Check(queue.Publish(jobs[0].ticket,Result(0))==FacePublishResult::Stale);
    Check(queue.Acquire(none)); Check(none.ticket.slot==0 && none.draft==Draft(99));
    Check(queue.Cancel(1,Key(1)));
    Check(queue.Publish(jobs[1].ticket,Result(1))==FacePublishResult::Stale);
    Check(queue.Retire(2,Key(2)));
    Check(queue.Bind(2,{2,1,1}));
    Check(queue.Enqueue(2,{2,1,1},Draft(88),tickets[2]));
    FaceWorkItem newOwner{}; Check(queue.Acquire(newOwner)); Check(newOwner.ticket.slot==2);
    Check(queue.Publish(jobs[2].ticket,Result(2))==FacePublishResult::Stale);
    Check(queue.Publish(jobs[3].ticket,Result(3))==FacePublishResult::Accepted);
    Check(queue.ReadResult(3,Key(3)).bytes->at(0)==3);
    Check(queue.Publish(newOwner.ticket,Result(88))==FacePublishResult::Accepted);
    Check(queue.Publish(none.ticket,Result(99))==FacePublishResult::Accepted);
    queue.Disable();
}
void ReentrantDestruction() {
    FaceWorkQueue queue;
    unsigned deletes=0;
    auto owned=[&]() -> FaceOwnedResult {
        return FaceOwnedResult(new FaceResultBytes(16,42),[&](const FaceResultBytes* bytes) {
            // Deadlocks if result destruction occurs while queue lock is held.
            (void)queue.Disabled(); ++deletes; delete bytes;
        });
    };
    Check(queue.Bind(0,Key()));
    FaceWorkTicket ticket; FaceWorkItem work;
    Check(queue.Enqueue(0,Key(),Draft(1),ticket)); Check(queue.Acquire(work));
    Check(queue.Publish(work.ticket,owned())==FacePublishResult::Accepted);
    Check(queue.Enqueue(0,Key(),Draft(2),ticket)); Check(deletes==1);
    Check(queue.Acquire(work)); Check(queue.Publish(work.ticket,owned())==FacePublishResult::Accepted);
    Check(queue.Cancel(0,Key())); Check(deletes==2);
    Check(queue.Enqueue(0,Key(),Draft(3),ticket)); Check(queue.Acquire(work));
    Check(queue.Publish(work.ticket,owned())==FacePublishResult::Accepted);
    Check(queue.Retire(0,Key())); Check(deletes==3);
    Check(queue.Publish(work.ticket,owned())==FacePublishResult::Stale); Check(deletes==4);
    Check(queue.Bind(0,Key())); Check(queue.Enqueue(0,Key(),Draft(4),ticket)); Check(queue.Acquire(work));
    Check(queue.Publish(work.ticket,owned())==FacePublishResult::Accepted);
    queue.Disable(); Check(deletes==5);
}
void ConcurrentLatest() {
    FaceWorkQueue queue;
    Check(queue.Bind(0,Key()));
    std::atomic<bool> producerDone{false},stop{false},failed{false};
    std::atomic<unsigned> accepted{0};
    auto worker=[&] {
        while(!stop.load(std::memory_order_acquire)) {
            FaceWorkItem work;
            if(!queue.Acquire(work)) { std::this_thread::yield(); continue; }
            const auto marker=work.draft[0];
            if(work.draft!=Draft(marker)) failed.store(true);
            const auto result=queue.Publish(work.ticket,Result(marker));
            if(result==FacePublishResult::InvalidResult) failed.store(true);
            if(result==FacePublishResult::Accepted) accepted.fetch_add(1);
        }
    };
    std::thread first(worker),second(worker);
    FaceWorkTicket finalTicket;
    std::thread producer([&] {
        FaceWorkTicket ticket;
        for(unsigned i=0;i<10000;++i)
            if(!queue.Enqueue(0,Key(),Draft(std::uint8_t(i)),ticket)) failed.store(true);
        if(!queue.Enqueue(0,Key(),Draft(231),finalTicket)) failed.store(true);
        producerDone.store(true,std::memory_order_release);
    });
    producer.join(); Check(producerDone.load(std::memory_order_acquire));
    // Wall-clock bound avoids a silent hang if coalescing loses the last draft.
    const auto deadline=GetTickCount64()+5000;
    bool latest=false;
    while(GetTickCount64()<deadline) {
        const auto result=queue.ReadResult(0,Key());
        if(result && result.ticket.draftSerial==finalTicket.draftSerial) {
            latest=result.bytes->at(0)==231; break;
        }
        std::this_thread::yield();
    }
    stop.store(true,std::memory_order_release); first.join(); second.join();
    Check(latest); Check(!failed.load()); Check(accepted.load()>0);
    queue.Disable();
}
}
void CapacityReject() {
    FaceWorkQueue queue;Check(queue.Bind(0,Key()));FaceWorkTicket ticket{};FaceWorkItem work{};
    Check(queue.Enqueue(0,Key(),Draft(1),ticket));Check(queue.Acquire(work));
    Check(queue.Reject(work.ticket));Check(!queue.Acquire(work));Check(!queue.Disabled());
    Check(queue.Enqueue(0,Key(),Draft(2),ticket));Check(queue.Acquire(work));
    Check(queue.Enqueue(0,Key(),Draft(3),ticket));Check(queue.Reject(work.ticket));
    Check(queue.Acquire(work));Check(work.draft==Draft(3));
    Check(queue.Publish(work.ticket,Result(3))==FacePublishResult::Accepted);
    Check(!queue.Reject(work.ticket));
}
int main() {
    CapacityReject();
    Basics(); FairnessAndCancel(); ReentrantDestruction(); ConcurrentLatest();
    std::printf("PASS: %u face work queue checks; full drafts, latest-only coalescing, retry attempts, retirement, owned results, races; no engine calls\n",checks);
}
