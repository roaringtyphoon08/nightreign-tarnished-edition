// Off-process contract harness. It never installs hooks or accesses a game process.
#include "legacy_armor.cpp"
#include <cstdio>
#include <stdexcept>
#include <array>
#include <string>

namespace chr::world::native {
namespace {
uint32_t checks{},beforeCalls{},afterCalls{},nativeCalls{},retireCalls{},openCalls{},closeCalls{},lastResult{},destroyCalls{},setterCalls{};
bool nestedDestroy{},throwNative{},applyRequested{},applyResult{};float receivedDelta{};
uint32_t poseCalls{},poseCallbacks{};int poseResult=1;
void Check(bool value);
int MockPose(void* self,void* output,uint32_t index){Check(self==reinterpret_cast<void*>(123));Check(output!=nullptr&&index<=100);++poseCalls;return poseResult;}
void AfterPose(void*,void*,uint32_t) noexcept {++poseCallbacks;}
uint8_t faceInput[288]{};char16_t nameInput[17]=u"Tarnished";uint32_t bodyInput{};
void Check(bool ok){++checks;if(!ok)throw std::runtime_error("check "+std::to_string(checks));}
template<class T>void Put(void* p,size_t offset,T value){std::memcpy(static_cast<uint8_t*>(p)+offset,&value,sizeof(value));}
void MockBody(uint8_t value){Check(value==bodyInput);++setterCalls;}
void MockFace(const uint8_t* value){Check(!std::memcmp(value,faceInput,288));++setterCalls;}
void MockName(const char16_t* value){Check(!std::memcmp(value,nameInput,20));++setterCalls;}
void Before(void* actor) noexcept {++beforeCalls;if(applyRequested)applyResult=ApplyAppearance(actor,bodyInput,faceInput,nameInput,9);}
void After(void*) noexcept {++afterCalls;}
void Retire(void*) noexcept {++retireCalls;}
void Open() noexcept {++openCalls;}
void Close(uint32_t result) noexcept {++closeCalls;lastResult=result;}
void NativeUpdate(void*,float delta){++nativeCalls;receivedDelta=delta;if(throwNative)throw std::runtime_error("native");}
void* NativeDestroy(void* owner,uint32_t flags){Check(flags==0x12345678);++destroyCalls;return owner;}
void NativeFinish(void* owner){if(nestedDestroy)Check(EditorDestroy(owner,0x12345678)==owner);if(throwNative)throw std::runtime_error("native");}
void NativeCancel(void* owner){NativeFinish(owner);}
void* NativeConstruct(void* owner,void* context,uintptr_t third,uint32_t fourth,uint32_t mode){Check(context==reinterpret_cast<void*>(0x1234));Check(third==0x5678);Check(fourth==0x90abcdef);Check(mode==2||mode==1);if(throwNative)throw std::runtime_error("native");return owner;}
void ResetEditor(){AcquireSRWLockExclusive(&editorLock);editorOwner=nullptr;editorState=EditorState::Idle;editing=false;editorConflict=false;ReleaseSRWLockExclusive(&editorLock);}
struct Fixture {
    std::array<uint8_t,0x7a0> actor{};std::array<uint8_t,0x800> data{};
    std::array<uint8_t,0x140> equip{};std::array<uint8_t,0x17500> manager{};std::array<uint8_t,0x20> source{};
    void Reset(){
        Put(reinterpret_cast<void*>(base),0x3c0f0a8,reinterpret_cast<uintptr_t>(manager.data()));Put(manager.data(),0x174e8,reinterpret_cast<uintptr_t>(actor.data()));
        Put(actor.data(),0,base+0x2c307f8);Put(actor.data(),0x5a0,reinterpret_cast<uintptr_t>(data.data()));Put(actor.data(),0x670,reinterpret_cast<uintptr_t>(equip.data()));
        Put(actor.data(),0x678,uintptr_t{0x1234});Put(actor.data(),0x680,uintptr_t{0x5678});Put(data.data(),0xc7,uint8_t{11});Put(data.data(),0xe8,int32_t{51000});
        Put(reinterpret_cast<void*>(base),0x3c078d0,reinterpret_cast<uintptr_t>(source.data()));Put(source.data(),8,reinterpret_cast<uintptr_t>(data.data()));
        for(uint32_t i=0;i<4;++i)Put(equip.data(),0xdc+i*4,int32_t{6000000+static_cast<int32_t>(i)*100});
        Put(equip.data(),0x11c,int32_t{-1});Put(equip.data(),0x120,int32_t{-1});
    }
};
uint32_t exchangeCount{},exchangeFail{},flushCount{},flushFail{};
void* Exchange(void* volatile* slot,void* after,void* before) noexcept {++exchangeCount;if(exchangeCount==exchangeFail)return reinterpret_cast<void*>(0xbad);return InterlockedCompareExchangePointer(slot,after,before);}
BOOL WINAPI Flush(HANDLE,LPCVOID,SIZE_T){++flushCount;return flushCount!=flushFail;}
void TestFrozen() {
    for(uint32_t pointerCount:{5u,6u})for(uint32_t failure=0;failure<=pointerCount*2+7;++failure) {
        Plan p{};p.pointerCount=pointerCount;p.guardCount=pointerCount+4;uint8_t guardBytes[10][16]{};uint8_t call[5]{1,2,3,4,5};void* slots[6]{};
        for(size_t i=0;i<p.guardCount;++i){p.guards[i].address=reinterpret_cast<uintptr_t>(guardBytes[i]);std::memset(p.guards[i].expected,static_cast<int>(i),16);std::memcpy(guardBytes[i],p.guards[i].expected,16);}
        p.call=call;std::memcpy(p.before,call,5);std::memset(p.after,9,5);
        for(size_t i=0;i<p.pointerCount;++i){slots[i]=reinterpret_cast<void*>(i+1);p.pointers[i]={&slots[i],slots[i],reinterpret_cast<void*>(i+100)};}
        p.exchange=Exchange;p.flush=Flush;exchangeCount=flushCount=0;exchangeFail=flushFail=0;
        const uint32_t guards=static_cast<uint32_t>(p.guardCount);
        if(failure>=1&&failure<=guards)guardBytes[failure-1][0]^=1;
        if(failure==guards+1)slots[2]=reinterpret_cast<void*>(999);
        if(failure==guards+2)call[1]^=1;
        if(failure>=guards+3&&failure<=guards+2+pointerCount)exchangeFail=failure-(guards+2);
        if(failure==guards+3+pointerCount)flushFail=1;
        const auto oldCall=std::array<uint8_t,5>{call[0],call[1],call[2],call[3],call[4]};void* oldSlots[6];std::memcpy(oldSlots,slots,sizeof(slots));
        Check(FrozenWrite(&p)==(failure==0));
        if(!failure){Check(!std::memcmp(call,p.after,5));for(size_t i=0;i<p.pointerCount;++i)Check(slots[i]==p.pointers[i].after);}
        else{Check(!std::memcmp(call,oldCall.data(),5));Check(!std::memcmp(slots,oldSlots,sizeof(slots)));if(failure<=guards+2)Check(exchangeCount==0);else Check(flushCount>=1);}
    }
}
void Run(){
    base=reinterpret_cast<uintptr_t>(VirtualAlloc(nullptr,0x4000000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));Check(base!=0);
    callbacks={Before,After,Open,Close,Retire};originalUpdate=NativeUpdate;originalDestroy=NativeDestroy;originalEditorDestroy=NativeDestroy;
    originalConstruct=NativeConstruct;originalFinish=NativeFinish;originalCancel=NativeCancel;setBody=MockBody;setFace=MockFace;setName=MockName;
    installed=true;Fixture f;f.Reset();Owner owner{};Check(Qualify(f.actor.data(),owner,true));
    auto baseline=f.equip;WorldUpdate(f.actor.data(),0.1234567f);Check(beforeCalls==1&&afterCalls==1&&nativeCalls==1&&receivedDelta==0.1234567f);
    for(size_t i=0;i<f.equip.size();++i)if(i<0xdc||i>=0xec)Check(f.equip[i]==baseline[i]);
    for(uint32_t i=0;i<4;++i){
#ifdef CHR_WORLD_TORSO_CARRIER
        const int32_t expected=i==1?CHR_WORLD_TORSO_CARRIER:-1;
#else
        const int32_t expected=-1;
#endif
        Check(Read<int32_t>(reinterpret_cast<uintptr_t>(f.equip.data()),0xdc+i*4)==expected);
    }
    Check(cleared==4);WorldUpdate(f.actor.data(),-0.25f);Check(cleared==4&&nativeCalls==2);
    // Mixed equipment is retained in-place, including another private ID in the wrong slot.
    f.Reset();Put(f.equip.data(),0xe0,int32_t{12345});Put(f.equip.data(),0xe4,int32_t{6000000});WorldUpdate(f.actor.data(),1);
    Check(Read<int32_t>(reinterpret_cast<uintptr_t>(f.equip.data()),0xe0)==12345);Check(Read<int32_t>(reinterpret_cast<uintptr_t>(f.equip.data()),0xe4)==6000000);Check(cleared==6);
#ifdef CHR_WORLD_TORSO_CARRIER
    for(const int32_t bare:{-1,10100}){f.Reset();Put(f.equip.data(),0xe0,bare);WorldUpdate(f.actor.data(),1);
        Check(Read<int32_t>(reinterpret_cast<uintptr_t>(f.equip.data()),0xe0)==CHR_WORLD_TORSO_CARRIER);
        const auto count=cleared.load();WorldUpdate(f.actor.data(),1);Check(cleared==count);}
#endif
    {   // Saved armor: chosen rows override the private defaults slot by slot; unchosen slots keep the default (carrier on body).
        static int32_t choice[4];choice[0]=6200000;choice[1]=-1;choice[2]=6200200;choice[3]=-1;
        armorProvider.store(+[](int32_t (&rows)[4]) noexcept{bool any=false;for(int i=0;i<4;++i){rows[i]=choice[i];any=any||rows[i]>=0;}return any;});
        f.Reset();WorldUpdate(f.actor.data(),1);
        auto slotValue=[&](int i){return Read<int32_t>(reinterpret_cast<uintptr_t>(f.equip.data()),0xdc+i*4);};
        Check(slotValue(0)==6200000&&slotValue(2)==6200200&&slotValue(3)==-1);
#ifdef CHR_WORLD_TORSO_CARRIER
        Check(slotValue(1)==CHR_WORLD_TORSO_CARRIER);
#else
        Check(slotValue(1)==-1);
#endif
        const auto stable=cleared.load();WorldUpdate(f.actor.data(),1);Check(cleared==stable);
        choice[0]=-1;choice[1]=6200100;WorldUpdate(f.actor.data(),1);Check(slotValue(0)==-1&&slotValue(1)==6200100);
        for(auto& value:choice)value=-1;f.Reset();WorldUpdate(f.actor.data(),1);Check(slotValue(0)==-1&&slotValue(2)==-1); // none chosen: private defaults resume
        armorProvider.store(nullptr);
    }
    {   // Opening the editor strips custom armor before the native constructor and holds the override off until it closes.
        static int32_t picked[4]{6200000,6200100,6200200,6200300};
        armorProvider.store(+[](int32_t (&rows)[4]) noexcept{for(int i=0;i<4;++i)rows[i]=picked[i];return true;});
        f.Reset();WorldUpdate(f.actor.data(),1);
        auto slotValue=[&](int i){return Read<int32_t>(reinterpret_cast<uintptr_t>(f.equip.data()),0xdc+i*4);};
        Check(slotValue(0)==6200000&&slotValue(1)==6200100&&slotValue(2)==6200200&&slotValue(3)==6200300);
        void* testEditor=reinterpret_cast<void*>(0x4242);
        EditorConstruct(testEditor,reinterpret_cast<void*>(0x1234),0x5678,0x90abcdef,2);
        Check(EditorActive());
        Check(slotValue(0)==-1&&slotValue(2)==-1&&slotValue(3)==-1);
#ifdef CHR_WORLD_TORSO_CARRIER
        Check(slotValue(1)==CHR_WORLD_TORSO_CARRIER);
#else
        Check(slotValue(1)==-1);
#endif
        WorldUpdate(f.actor.data(),1); // editing: the chosen armor is not forced back
        Check(slotValue(0)==-1&&slotValue(2)==-1&&slotValue(3)==-1);
        Cancel(testEditor);Check(!EditorActive());
        WorldUpdate(f.actor.data(),1); // closed: the chosen armor returns
        Check(slotValue(0)==6200000&&slotValue(1)==6200100&&slotValue(2)==6200200&&slotValue(3)==6200300);
        armorProvider.store(nullptr);
        openCalls=0;closeCalls=0;lastResult=0; // later editor checks count from zero
    }
    f.Reset();Put(f.data.data(),0xc7,uint8_t{1});baseline=f.equip;WorldUpdate(f.actor.data(),2);Check(f.equip==baseline);Check(!Qualify(f.actor.data(),owner,true));
    f.Reset();Put(f.data.data(),0xe8,int32_t{50000});baseline=f.equip;WorldUpdate(f.actor.data(),2);Check(f.equip==baseline);
    f.Reset();Put(f.manager.data(),0x174e8,uintptr_t{});auto before=beforeCalls;WorldUpdate(f.actor.data(),3);Check(beforeCalls==before&&f.equip==baseline);
    f.Reset();Put(f.actor.data(),0,uintptr_t{1});Check(!Qualify(f.actor.data(),owner,false));f.Reset();
    std::memcpy(faceInput,"FACE",4);Put(faceInput,4,uint32_t{4});Put(faceInput,8,uint32_t{288});faceInput[44]=77;
    Check(!ApplyAppearance(f.actor.data(),0,faceInput,nameInput,9));applyRequested=true;WorldUpdate(f.actor.data(),4);Check(applyResult&&setterCalls==3);
    Put(f.source.data(),8,uintptr_t{1});WorldUpdate(f.actor.data(),4);Check(!applyResult&&setterCalls==3);f.Reset();
    editing=true;WorldUpdate(f.actor.data(),4);Check(!applyResult);editing=false;
    uint8_t copied[288]{};char16_t copiedName[17]{};
    Check(CopyInput(1,faceInput,u"abcdefghijklmnop",16,copied,copiedName));Check(!CopyInput(2,faceInput,nameInput,9,copied,copiedName));
    Check(!CopyInput(0,faceInput,u"abcdefghijklmnopq",17,copied,copiedName));Check(!CopyInput(0,faceInput,u"a",0,copied,copiedName));
    const char16_t pair[]{0xd83d,0xde00,0};Check(CopyInput(0,faceInput,pair,2,copied,copiedName));Check(!CopyInput(0,faceInput,pair,1,copied,copiedName));
    const char16_t low[]{0xde00,0};Check(!CopyInput(0,faceInput,low,1,copied,copiedName));
    faceInput[4]=3;Check(!CopyInput(0,faceInput,nameInput,9,copied,copiedName));faceInput[4]=4;
    auto* editor=reinterpret_cast<void*>(0x314159);applyRequested=false;
    Check(EditorConstruct(editor,reinterpret_cast<void*>(0x1234),0x5678,0x90abcdef,1)==editor);Check(!EditorActive()&&openCalls==0);
    Check(EditorConstruct(editor,reinterpret_cast<void*>(0x1234),0x5678,0x90abcdef,2)==editor);Check(EditorActive()&&openCalls==1);
    nestedDestroy=true;Finish(editor);Check(!EditorActive()&&lastResult==2&&closeCalls==1);EditorDestroy(editor,0x12345678);Check(closeCalls==1);nestedDestroy=false;
    EditorConstruct(editor,reinterpret_cast<void*>(0x1234),0x5678,0x90abcdef,2);Cancel(editor);Check(!EditorActive()&&lastResult==3&&closeCalls==2);
    EditorConstruct(editor,reinterpret_cast<void*>(0x1234),0x5678,0x90abcdef,2);EditorDestroy(editor,0x12345678);Check(!EditorActive()&&lastResult==3&&closeCalls==3);
    EditorConstruct(editor,reinterpret_cast<void*>(0x1234),0x5678,0x90abcdef,2);throwNative=true;bool thrown=false;try{Finish(editor);}catch(const std::runtime_error&){thrown=true;}Check(thrown&&EditorActive()&&closeCalls==3);throwNative=false;ResetEditor();
    Check(WorldDestroy(f.actor.data(),0x12345678)==f.actor.data());Check(retireCalls==1);
    installed=false;before=beforeCalls;WorldUpdate(f.actor.data(),5);Check(beforeCalls==before);installed=true;
    EditorConstruct(editor,reinterpret_cast<void*>(0x1234),0x5678,0x90abcdef,2);EditorConstruct(reinterpret_cast<void*>(0x56789),reinterpret_cast<void*>(0x1234),0x5678,0x90abcdef,2);Cancel(editor);Check(EditorActive()&&refusal==8);ResetEditor();
    TestFrozen();originalPoseGet=MockPose;callbacks.AfterFacialGet=AfterPose;installed=true;editing=false;
    uint8_t pose[48]{};auto* source=reinterpret_cast<void*>(123);
    Check(FacialGetWithCaller(source,pose,84,base+0xc85d80)==1&&poseCallbacks==1);
    Check(FacialGetWithCaller(source,pose,84,base+0xc85d81)==1&&poseCallbacks==1);
    Check(FacialGetWithCaller(source,pose,79,base+0xc85d80)==1&&poseCallbacks==1);
    Check(FacialGetWithCaller(source,pose,86,base+0xc85d80)==1&&poseCallbacks==1);
    editing=true;Check(FacialGetWithCaller(source,pose,84,base+0xc85d80)==1&&poseCallbacks==1);editing=false;
    installed=false;Check(FacialGetWithCaller(source,pose,84,base+0xc85d80)==1&&poseCallbacks==1);installed=true;
    poseResult=0;Check(FacialGetWithCaller(source,pose,84,base+0xc85d80)==0&&poseCallbacks==1);Check(poseCalls==7);
    callbacks.AfterFacialGet=nullptr;VirtualFree(reinterpret_cast<void*>(base),0,MEM_RELEASE);base=0;
    std::printf("PASS %u native world hook contract checks\n",checks);
}
}
}
int main(){try{chr::world::native::Run();return 0;}catch(const std::exception& e){std::fprintf(stderr,"FAIL %s\n",e.what());return 1;}}
