// Original portable WORLD lifecycle tests; no game process or native calls.
#include "world_lifecycle.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <future>
#include <thread>
#include <vector>

namespace w=chr::render::world;
namespace {
std::size_t checks=0;
int failures=0;
void Check(bool passed,int line,const char* expression){++checks;if(!passed){++failures;std::fprintf(stderr,"line %d: %s\n",line,expression);}}
#define CHECK(x) Check(bool(x),__LINE__,#x)
void Put(w::Draft& face,std::size_t at,std::uint32_t value){for(std::size_t i=0;i<4;++i)face[at+i]=std::uint8_t(value>>(8*i));}
w::Snapshot Source() {
    w::Snapshot s{};
    s.localActor=s.actor=0x1000;s.currentData=s.data=0x2000;
    s.assembly=0x3000;s.equipment=0x4000;s.loader=0x5000;s.parentModel=0x6000;
    s.heroId=11;s.presetId=51000;s.nativeGender=1;s.bodyType=0;s.appearanceSelector=0;
    s.exactPlayerIns=s.stable=s.sourcesQualified=s.streamsQualified=s.committedSource=true;
    s.face[0]='F';s.face[1]='A';s.face[2]='C';s.face[3]='E';Put(s.face,4,4);Put(s.face,8,288);Put(s.face,12,0);
    for(std::size_t i=0;i<w::BindingCount;++i)s.bindings[i]={0x10000+0x100*i,0x20000+0x100*i,0x30000,0x40000};
    return s;
}
const void* Select(w::Lifecycle& life,w::WorkTicket ticket,const w::Snapshot& s,w::Role role=w::Role::Face){
    const auto& b=s.bindings[std::size_t(role)];return life.Select(ticket,s,role,b.model,b.resource,b.context);
}
bool Equal(w::Snapshot a,w::Snapshot b){
    return w::SameOwner(a,b)&&a.face==b.face&&a.exactPlayerIns==b.exactPlayerIns&&a.stable==b.stable&&
        a.sourcesQualified==b.sourcesQualified&&a.streamsQualified==b.streamsQualified&&
        a.editorActive==b.editorActive&&a.committedSource==b.committedSource;
}
void Qualification() {
    const auto base=Source();CHECK(w::Qualified(base));CHECK(!w::Qualified({}));
    for(std::size_t offset=0;offset<16;++offset){auto s=base;s.face[offset]^=0x80;CHECK(!w::Qualified(s));}
    for(unsigned gender=0;gender<2;++gender){auto s=base;s.nativeGender=gender;s.bodyType=gender?0u:1u;CHECK(w::Qualified(s));s.bodyType^=1;CHECK(!w::Qualified(s));}
    for(unsigned selector=0;selector<220;++selector){
        auto s=base;s.appearanceSelector=selector;Put(s.face,12,selector);
        const bool expected=selector<200&&(selector%10)<=2&&((selector%100)/10)<=5;
        CHECK(w::Qualified(s)==expected);
    }
    for(unsigned i=0;i<7;++i){auto s=base;
        switch(i){case 0:s.exactPlayerIns=false;break;case 1:s.stable=false;break;case 2:s.sourcesQualified=false;break;
        case 3:s.streamsQualified=false;break;case 4:s.editorActive=true;break;case 5:s.committedSource=false;break;default:s.nativeGender=2;}
        CHECK(!w::Qualified(s));
    }
    for(unsigned i=0;i<10;++i){auto s=base;
        switch(i){case 0:s.localActor=0;break;case 1:s.actor=0;break;case 2:s.currentData=0;break;case 3:s.data=0;break;
        case 4:s.assembly=0;break;case 5:s.equipment=0;break;case 6:s.loader=0;break;case 7:s.parentModel=0;break;
        case 8:s.localActor++;break;default:s.currentData++;}
        CHECK(!w::Qualified(s));
    }
    for(unsigned hero=0;hero<24;++hero){auto s=base;s.heroId=hero;CHECK(w::Qualified(s)==(hero==11));}
    for(unsigned preset: {0u,10000u,50000u,51001u,0xffffffffu}){auto s=base;s.presetId=preset;CHECK(!w::Qualified(s));}
    for(std::size_t i=0;i<w::BindingCount;++i){
        auto s=base;s.bindings[i]={};CHECK(w::Qualified(s)==(i>1));
        s=base;s.bindings[i].model=0;CHECK(!w::Qualified(s));
        s=base;s.bindings[i].part=0;CHECK(!w::Qualified(s));
        s=base;s.bindings[i].resource=0;CHECK(!w::Qualified(s));
        s=base;s.bindings[i].context=0;CHECK(w::Qualified(s));
        for(std::size_t j=0;j<i;++j){
            s=base;s.bindings[i].model=s.bindings[j].model;CHECK(!w::Qualified(s));
            s=base;s.bindings[i].part=s.bindings[j].part;CHECK(!w::Qualified(s));
        }
    }
}
void Basic() {
    w::Lifecycle life;const auto s=Source();w::OwnerTicket owner{99,99};
    w::Work out{{{88,88},88,88},s};const auto original=out;
    CHECK(!life.Acquire(out));CHECK(w::SameTicket(out.ticket,original.ticket));CHECK(Equal(out.snapshot,original.snapshot));
    CHECK(!life.Observe({},owner));CHECK(owner.epoch==99&&owner.bindingSerial==99);
    CHECK(life.Observe(s,owner));CHECK(owner.epoch==1&&owner.bindingSerial==1);CHECK(life.Inspect().pending);
    w::OwnerTicket repeated{};CHECK(life.Observe(s,repeated));CHECK(w::SameTicket(owner,repeated));CHECK(life.Inspect().draftsIssued==1);
    CHECK(life.Acquire(out));CHECK(Equal(out.snapshot,s));CHECK(out.ticket.draftSerial==1&&out.ticket.attemptSerial==1);
    auto unchanged=out;CHECK(!life.Acquire(out));CHECK(w::SameTicket(out.ticket,unchanged.ticket));CHECK(Equal(out.snapshot,unchanged.snapshot));
    const int payload=1729;const auto ticket=out.ticket;
    CHECK(life.Publish(ticket,nullptr)==w::PublishResult::InvalidPayload);CHECK(w::SameTicket(life.Inspect().active,ticket));
    CHECK(life.Publish(ticket,&payload)==w::PublishResult::Accepted);CHECK(!life.Inspect().active);CHECK(!life.Inspect().pending);
    for(auto role:{w::Role::Face,w::Role::Brow,w::Role::Lash,w::Role::Eye,w::Role::Accessory}){
        CHECK(Select(life,ticket,s,role)==&payload);const auto& b=s.bindings[std::size_t(role)];
        CHECK(!life.Select(ticket,s,role,b.model+1,b.resource,b.context));
        CHECK(!life.Select(ticket,s,role,b.model,b.resource+1,b.context));
        CHECK(!life.Select(ticket,s,role,b.model,b.resource,b.context+1));
    }
    for(auto role:{w::Role::Body,w::Role::Hair,w::Role::Beard})CHECK(!Select(life,ticket,s,role));
    CHECK(!life.Select(ticket,s,w::Role(99),1,1,1));
    auto wrong=ticket;wrong.owner.epoch++;CHECK(!Select(life,wrong,s));wrong=ticket;wrong.owner.bindingSerial++;CHECK(!Select(life,wrong,s));
    wrong=ticket;wrong.draftSerial++;CHECK(!Select(life,wrong,s));wrong=ticket;wrong.attemptSerial++;CHECK(!Select(life,wrong,s));
    auto changed=s;changed.face[50]++;CHECK(!Select(life,ticket,changed));
    changed=s;changed.stable=false;CHECK(!Select(life,ticket,changed));
    CHECK(life.Observe(s,repeated));CHECK(!life.Inspect().pending);CHECK(life.Inspect().draftsIssued==1);
    CHECK(life.Publish(ticket,&payload)==w::PublishResult::Stale);CHECK(!life.Abandon(ticket));
    CHECK(Select(life,ticket,s)==&payload);CHECK(payload==1729);
    // Every unqualified/native-draft observation leaves the previously
    // published committed bundle intact and never changes the output ticket.
    for(unsigned i=0;i<6;++i){auto invalid=s;switch(i){case 0:invalid.exactPlayerIns=false;break;case 1:invalid.stable=false;break;
        case 2:invalid.sourcesQualified=false;break;case 3:invalid.streamsQualified=false;break;
        case 4:invalid.editorActive=true;break;default:invalid.committedSource=false;}
        auto sentinel=w::OwnerTicket{700,800};CHECK(!life.Observe(invalid,sentinel));CHECK(sentinel.epoch==700&&sentinel.bindingSerial==800);
        CHECK(!Select(life,ticket,invalid));CHECK(Select(life,ticket,s)==&payload);CHECK(!life.Inspect().pending);
    }
}
void DraftsAndRetries() {
    w::Lifecycle life;auto s=Source();w::OwnerTicket owner{};w::Work a{},b{};const int payload=23;
    CHECK(life.Observe(s,owner));CHECK(life.Acquire(a));
    s.face[40]=10;CHECK(life.Observe(s,owner));s.face[40]=20;CHECK(life.Observe(s,owner));
    CHECK(life.Inspect().pending);CHECK(!life.Acquire(b));CHECK(life.Publish(a.ticket,&payload)==w::PublishResult::Stale);
    CHECK(life.Inspect().pending);CHECK(!life.Inspect().active);CHECK(life.Acquire(b));CHECK(b.snapshot.face[40]==20);
    CHECK(b.ticket.draftSerial==3&&b.ticket.attemptSerial==2);CHECK(!life.Abandon(a.ticket));
    CHECK(life.Abandon(b.ticket));CHECK(life.Acquire(a));CHECK(a.ticket.draftSerial==b.ticket.draftSerial);
    CHECK(a.ticket.attemptSerial>b.ticket.attemptSerial);CHECK(life.Publish(b.ticket,&payload)==w::PublishResult::Stale);
    CHECK(life.Publish(a.ticket,&payload)==w::PublishResult::Accepted);CHECK(Select(life,a.ticket,s)==&payload);
    const auto published=a.ticket;s.face[40]=21;CHECK(life.Observe(s,owner));
    CHECK(w::SameTicket(life.Inspect().published,published));CHECK(!Select(life,published,s));
    CHECK(life.Acquire(b));CHECK(life.Publish(b.ticket,&payload)==w::PublishResult::Accepted);CHECK(Select(life,b.ticket,s)==&payload);
}
void RetirementAndReuse() {
    w::Lifecycle life;const auto s=Source();w::OwnerTicket first{},second{};w::Work old{},fresh{};int oldPayload=71,newPayload=72;
    CHECK(life.Observe(s,first));CHECK(life.Acquire(old));CHECK(life.Publish(old.ticket,&oldPayload)==w::PublishResult::Accepted);
    CHECK(life.Retire(first));CHECK(!Select(life,old.ticket,s));CHECK(!life.Retire(first));
    CHECK(life.Observe(s,second));CHECK(second.epoch>first.epoch);CHECK(second.bindingSerial>first.bindingSerial);
    CHECK(!life.Cancel(first));CHECK(!life.Retire(first));CHECK(life.Acquire(fresh));
    CHECK(life.Publish(old.ticket,&oldPayload)==w::PublishResult::Stale);CHECK(!life.Abandon(old.ticket));
    CHECK(life.Publish(fresh.ticket,&newPayload)==w::PublishResult::Accepted);CHECK(Select(life,fresh.ticket,s)==&newPayload);
    CHECK(!Select(life,old.ticket,s));CHECK(oldPayload==71&&newPayload==72);
    CHECK(life.Cancel(second));CHECK(!Select(life,fresh.ticket,s));CHECK(life.Inspect().bound);CHECK(!life.Inspect().pending);
    CHECK(life.Observe(s,second));CHECK(life.Acquire(old));CHECK(old.ticket.draftSerial>fresh.ticket.draftSerial);
    CHECK(life.Retire(second));CHECK(life.Publish(old.ticket,&oldPayload)==w::PublishResult::Stale);CHECK(!life.Inspect().bound);
}
void IdentityChanges() {
    // Each native scope replacement invalidates old worker/draw tickets even if
    // all other addresses (including local PlayerIns) are reused.
    for(unsigned field=0;field<12+4*w::BindingCount;++field){
        auto s=Source();w::Lifecycle life;w::OwnerTicket oldOwner{},owner{};w::Work old{},fresh{};int payload=3;
        CHECK(life.Observe(s,oldOwner));CHECK(life.Acquire(old));const auto previous=s;
        switch(field){case 0:s.localActor=s.actor+=16;break;case 1:s.currentData=s.data+=16;break;
        case 2:s.assembly+=16;break;case 3:s.equipment+=16;break;case 4:s.loader+=16;break;case 5:s.parentModel+=16;break;
        case 6:s.nativeGender=0;s.bodyType=1;break;case 7:s.appearanceSelector=100;Put(s.face,12,100);break;
        case 8:s.bindings[2]={};break;case 9:s.bindings[3]={};break;case 10:s.bindings[4]={};break;case 11:s.bindings[5]={};break;
        default:{auto& b=s.bindings[(field-12)/4];switch((field-12)%4){case 0:b.part+=1;break;case 1:b.model+=1;break;case 2:b.resource+=1;break;default:b.context+=1;}}
        }
        CHECK(w::Qualified(s));CHECK(!w::SameOwner(previous,s));CHECK(life.Observe(s,owner));CHECK(!w::SameTicket(owner,oldOwner));
        CHECK(life.Publish(old.ticket,&payload)==w::PublishResult::Stale);CHECK(!life.Retire(oldOwner));CHECK(life.Acquire(fresh));
        CHECK(life.Publish(fresh.ticket,&payload)==w::PublishResult::Accepted);CHECK(Select(life,fresh.ticket,s)==&payload);
        CHECK(!Select(life,fresh.ticket,previous));
    }
}
void EditorBarrier() {
    auto committed=Source();w::Lifecycle life;w::OwnerTicket owner{};w::Work saved{},working{};const int oldPayload=4,newPayload=5;
    CHECK(life.Observe(committed,owner));CHECK(life.Acquire(saved));CHECK(life.Publish(saved.ticket,&oldPayload)==w::PublishResult::Accepted);
    life.SetEditorActive(true);CHECK(life.Inspect().editorActive&&life.Inspect().awaitingCommittedSource);
    // Previous immutable payload is retained and selectable only against an
    // explicit committed copy. Native editor draft data cannot select/publish.
    CHECK(Select(life,saved.ticket,committed)==&oldPayload);CHECK(!life.Acquire(working));
    auto drafted=committed;drafted.face[70]++;drafted.editorActive=true;drafted.committedSource=false;
    const auto sentinel=owner;CHECK(!life.Observe(drafted,owner));CHECK(w::SameTicket(owner,sentinel));CHECK(!Select(life,saved.ticket,drafted));
    drafted.editorActive=false;drafted.committedSource=true;CHECK(!life.Observe(drafted,owner));
    CHECK(life.Publish(saved.ticket,&newPayload)==w::PublishResult::Stale);CHECK(Select(life,saved.ticket,committed)==&oldPayload);
    life.SetEditorActive(false);CHECK(!life.Inspect().editorActive&&life.Inspect().awaitingCommittedSource);CHECK(!life.Acquire(working));
    CHECK(life.Observe(committed,owner));CHECK(!life.Inspect().awaitingCommittedSource);CHECK(!life.Inspect().pending);
    CHECK(Select(life,saved.ticket,committed)==&oldPayload);
    // Confirm queues only the explicitly committed full FACE, not a prior
    // mutable native draft, and entering editor invalidates active completion.
    CHECK(life.Observe(drafted,owner));CHECK(life.Acquire(working));life.SetEditorActive(true);
    CHECK(life.Publish(working.ticket,&newPayload)==w::PublishResult::Stale);CHECK(!life.Abandon(working.ticket));
    CHECK(w::SameTicket(life.Inspect().published,saved.ticket));
    life.SetEditorActive(false);CHECK(!life.Acquire(saved));CHECK(life.Observe(drafted,owner));CHECK(life.Acquire(saved));
    CHECK(saved.ticket.attemptSerial>working.ticket.attemptSerial);CHECK(saved.snapshot.face==drafted.face);
    CHECK(life.Publish(saved.ticket,&newPayload)==w::PublishResult::Accepted);CHECK(Select(life,saved.ticket,drafted)==&newPayload);
    CHECK(oldPayload==4&&newPayload==5);
    // Cancel with the native-restored committed FACE returns to that geometry.
    life.SetEditorActive(true);life.SetEditorActive(false);CHECK(life.Observe(committed,owner));CHECK(life.Acquire(saved));
    CHECK(saved.snapshot.face==committed.face);CHECK(life.Publish(saved.ticket,&oldPayload)==w::PublishResult::Accepted);
    CHECK(Select(life,saved.ticket,committed)==&oldPayload);
}
void Bounds() {
    const auto s=Source();const int payload=9;
    for(unsigned limit=0;limit<12;++limit){
        w::Lifecycle owners({limit,100,100});w::OwnerTicket ticket{},sentinel{500,500};w::Work work{};
        for(unsigned i=0;i<limit;++i){CHECK(owners.Observe(s,ticket));CHECK(ticket.epoch==i+1);CHECK(owners.Retire(ticket));}
        CHECK(!owners.Observe(s,sentinel));CHECK(sentinel.epoch==500&&sentinel.bindingSerial==500);CHECK(owners.Inspect().disabled);
        CHECK(!owners.Acquire(work));CHECK(owners.Inspect().ownersIssued==limit);
        w::Lifecycle drafts({100,limit,100});auto changing=s;
        for(unsigned i=0;i<limit;++i){changing.face[60]=std::uint8_t(i);CHECK(drafts.Observe(changing,ticket));CHECK(drafts.Acquire(work));CHECK(drafts.Publish(work.ticket,&payload)==w::PublishResult::Accepted);}
        changing.face[60]=std::uint8_t(limit);CHECK(!drafts.Observe(changing,sentinel));CHECK(drafts.Inspect().disabled);CHECK(drafts.Inspect().draftsIssued==limit);
        w::Lifecycle attempts({100,100,limit});CHECK(attempts.Observe(s,ticket));
        for(unsigned i=0;i<limit;++i){CHECK(attempts.Acquire(work));CHECK(work.ticket.attemptSerial==i+1);CHECK(attempts.Abandon(work.ticket));}
        work.ticket={{900,900},900,900};CHECK(!attempts.Acquire(work));CHECK(work.ticket.attemptSerial==900);CHECK(attempts.Inspect().disabled);CHECK(attempts.Inspect().attemptsIssued==limit);
    }
    w::Lifecycle disabled;w::OwnerTicket owner{};w::Work work{};CHECK(disabled.Observe(s,owner));CHECK(disabled.Acquire(work));
    disabled.Disable();CHECK(disabled.Inspect().disabled);CHECK(disabled.Publish(work.ticket,&payload)==w::PublishResult::Stale);
    CHECK(!disabled.Observe(s,owner));CHECK(!disabled.Retire(owner));CHECK(!disabled.Cancel(owner));
}
void Concurrent() {
    // Deterministic worker completion after native retirement, followed by exact
    // address reuse. Only opaque owned data crosses threads.
    for(unsigned iteration=0;iteration<128;++iteration){
        w::Lifecycle life;const auto s=Source();w::OwnerTicket old{},fresh{};w::Work work{};const int payload=11;
        CHECK(life.Observe(s,old));CHECK(life.Acquire(work));std::promise<void> release;auto gate=release.get_future();
        w::PublishResult result=w::PublishResult::Accepted;
        std::thread worker([&]{gate.wait();result=life.Publish(work.ticket,&payload);});
        CHECK(life.Retire(old));CHECK(life.Observe(s,fresh));release.set_value();worker.join();
        CHECK(result==w::PublishResult::Stale);CHECK(life.Inspect().pending);CHECK(life.Acquire(work));
        CHECK(life.Publish(work.ticket,&payload)==w::PublishResult::Accepted);CHECK(Select(life,work.ticket,s)==&payload);
    }
    // Competing workers cannot both claim the same job; failed Acquire does not
    // overwrite an existing output. Ticket-qualified late retire is harmless.
    w::Lifecycle life;const auto s=Source();w::OwnerTicket owner{};CHECK(life.Observe(s,owner));
    std::atomic<unsigned> acquired{0};std::vector<std::thread> threads;
    for(unsigned i=0;i<16;++i)threads.emplace_back([&]{w::Work work{};if(life.Acquire(work))++acquired;});
    for(auto& thread:threads)thread.join();CHECK(acquired==1);CHECK(bool(life.Inspect().active));CHECK(life.Retire(owner));
}
}
int main(){Qualification();Basic();DraftsAndRetries();RetirementAndReuse();IdentityChanges();EditorBarrier();Bounds();Concurrent();
    std::printf("%zu WORLD lifecycle checks, %d failures\n",checks,failures);return failures?1:0;
}
