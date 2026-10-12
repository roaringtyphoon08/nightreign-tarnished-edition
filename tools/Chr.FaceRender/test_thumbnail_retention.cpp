// Original delayed-draw test. No game process or engine owner is accessed.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <cstring>
#include "position_patch.h"
#include "submission_scope.h"
#include "thumbnail_batch.h"

using namespace chr::render;
namespace {
unsigned checks=0,nativeCalls=0,binds=0;
Patch* borrowed=nullptr;
void* lastBuffer=nullptr;
void Check(bool ok){++checks;if(!ok){std::printf("FAIL %u\n",checks);ExitProcess(1);}}
void* Ptr(std::uintptr_t v){return reinterpret_cast<void*>(v);}
struct alignas(8) NativeDescriptor{unsigned char prefix[0x30]{};Patch* helper=nullptr;};
void BindMock(void*,std::uint32_t slot,std::uint32_t count,void* const* buffers,
    const std::uint32_t* strides,const std::uint32_t* offsets){
    Check(slot==0&&count==1&&*strides==12&&*offsets==0);lastBuffer=*buffers;++binds;
}
void Fill(Patch& patch,void* buffer){
    patch.bind=BindMock;patch.count=1;
    patch.bindings[0]={Ptr(0x101),Ptr(0x202),0,0,buffer,120,0,10};
    Check(Enable(patch));
}
void __fastcall Native(void*,void*,void*,std::uintptr_t,void* descriptor,
    std::uintptr_t,std::uintptr_t,std::uintptr_t,std::uintptr_t,std::uintptr_t,float){
    ++nativeCalls;borrowed=static_cast<NativeDescriptor*>(descriptor)->helper;
}
std::array<thumbnail::OwnerDraft,thumbnail::SlotCount> Owners(){
    std::array<thumbnail::OwnerDraft,thumbnail::SlotCount> owners{};
    for(std::size_t i=0;i<owners.size();++i){
        auto& o=owners[i];o.actor=0x1000+i;o.model=0x2000+i;o.resource=0x3000;o.context=0x4000;
        std::memcpy(o.draft.data(),"FACE",4);
        const std::uint32_t version=4,size=thumbnail::DraftBytes;
        std::memcpy(o.draft.data()+4,&version,4);std::memcpy(o.draft.data()+8,&size,4);
    }
    return owners;
}
thumbnail::Ticket Prepare(thumbnail::Batch& batch,
    const std::array<thumbnail::OwnerDraft,thumbnail::SlotCount>& owners,Patch& patch){
    std::uint64_t epoch=0;Check(batch.Begin(owners,epoch));thumbnail::Ticket first{};
    for(std::size_t i=0;i<owners.size();++i){
        thumbnail::Work work{};Check(batch.Acquire(work));if(!i)first=work.ticket;
        const auto result=batch.Publish(work.ticket,&patch);
        Check(result==(i+1==owners.size()?thumbnail::PublishResult::BatchReady:thumbnail::PublishResult::Accepted));
    }
    return first;
}
}
int main(){
    Patch first(PatchRetention::ProcessRetainedThumbnail),second(PatchRetention::ProcessRetainedThumbnail);
    Fill(first,Ptr(0x999));Fill(second,Ptr(0xaaa));
    thumbnail::Batch batch;const auto owners=Owners();const auto oldTicket=Prepare(batch,owners,first);
    const auto& owner=owners[0];
    Check(batch.Select(oldTicket,owner.model,owner.resource,owner.context)==&first);
    NativeDescriptor native{};Submission args{};args.descriptor=&native;
    Check(SubmitScoped(Native,args,&first,true));
    Check(nativeCalls==1&&borrowed==&first&&native.helper==nullptr);
    Check(batch.RetireOwner(owner.actor,oldTicket));
    Check(batch.Select(oldTicket,owner.model,owner.resource,owner.context)==nullptr);
    Check(borrowed->vtable->destroy(borrowed,1)==&first);
    void* cache=Ptr(0xfeed);struct Context{void* unused;void** indirect;} context{nullptr,&cache};
    Descriptor stream{0,0,0,0,Ptr(0x202),Ptr(0x101),nullptr};
    Check(borrowed->vtable->position(borrowed,&context,&stream)&&binds==1&&lastBuffer==Ptr(0x999));
    // Reopen with every native address reused. Old tickets cannot acquire the
    // new helper, while the old queued pointer still binds its original slice.
    batch.Close();const auto newTicket=Prepare(batch,owners,second);
    Check(batch.Select(oldTicket,owner.model,owner.resource,owner.context)==nullptr);
    Check(!batch.RetireOwner(owner.actor,oldTicket));
    Check(batch.Select(newTicket,owner.model,owner.resource,owner.context)==&second);
    Check(borrowed->vtable->position(borrowed,&context,&stream)&&binds==2&&lastBuffer==Ptr(0x999));
    Check(SubmitScoped(Native,args,&second,true));Check(borrowed==&second&&nativeCalls==2);
    Check(borrowed->vtable->position(borrowed,&context,&stream)&&binds==3&&lastBuffer==Ptr(0xaaa));
    batch.Close();Check(borrowed->vtable->destroy(borrowed,~0u)==&second);
    Check(borrowed->vtable->position(borrowed,&context,&stream)&&binds==4&&lastBuffer==Ptr(0xaaa));
    std::printf("PASS %u thumbnail retained-submission checks\n",checks);return 0;
}
