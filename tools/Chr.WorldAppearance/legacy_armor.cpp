#include "legacy_armor.h"
#include <cstdio>
#include <thread>
#include "hero_identity.h"
#include "slot_identity.h"
#ifdef CHR_WORLD_HERO_STATS
#include "hero_stats.h"
#endif
#ifdef CHR_WORLD_STARTER_WEAPONS
#include "starter_weapons.h"
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include <atomic>
#include <cstring>
#include <climits>
#include <intrin.h>
#ifdef CHR_WORLD_ARMOR_MENU
#include "armor_menu_table.h"
#endif

namespace chr::world::native {
namespace {
using UpdateFn=void(*)(void*,float);
using DestroyFn=void*(*)(void*,uint32_t);
using ConstructFn=void*(*)(void*,void*,uintptr_t,uint32_t,uint32_t);
using ResultFn=void(*)(void*);
uintptr_t base{};Callbacks callbacks{};
UpdateFn originalUpdate{};DestroyFn originalDestroy{},originalEditorDestroy{};
ConstructFn originalConstruct{};ResultFn originalFinish{},originalCancel{};
using PoseGetFn=int(*)(void*,void*,uint32_t);
PoseGetFn originalPoseGet{};
void(*setBody)(uint8_t){};void(*setFace)(const uint8_t*){};void(*setName)(const char16_t*){};
std::atomic<bool> installed{},attempted{},editing{},editorConflict{};
std::atomic<uint32_t> stripped{};
std::atomic<uint32_t> refusal{},editors{},cleared{};
std::atomic<uint64_t> updates{},applications{};
thread_local void* applyingActor{};
SRWLOCK editorLock=SRWLOCK_INIT;
enum class EditorState {Idle,Constructing,Open,Completing,Destroying};
EditorState editorState{};void* editorOwner{};
template<class T>T Read(uintptr_t p,size_t offset=0) noexcept{return *reinterpret_cast<volatile const T*>(p+offset);}
struct Owner {uintptr_t actor{},data{},equipment{},loader{},assembly{};uint8_t hero{};int32_t preset{};};
// SEH covers bounded eligibility reads only; never a native engine invocation.
bool Qualify(void* actor,Owner& output,bool custom) noexcept {
    if(!actor||!base)return false;
    __try {
        const auto p=reinterpret_cast<uintptr_t>(actor),manager=Read<uintptr_t>(base,0x3c0f0a8);
        if(!manager||Read<uintptr_t>(manager,0x174e8)!=p||Read<uintptr_t>(p)!=base+0x2c307f8)return false;
        Owner o{};o.actor=p;o.data=Read<uintptr_t>(p,0x5a0);o.equipment=Read<uintptr_t>(p,0x670);
        o.loader=Read<uintptr_t>(p,0x678);o.assembly=Read<uintptr_t>(p,0x680);
        if(!o.data||!o.equipment||!o.loader||!o.assembly)return false;
        o.hero=Read<uint8_t>(o.data,0xc7);o.preset=Read<int32_t>(o.data,0xe8);
        if(custom&&!chr::world::hero::IsCustom(o.hero,o.preset))return false;
        if(Read<uintptr_t>(p,0x5a0)!=o.data||Read<uintptr_t>(p,0x670)!=o.equipment||Read<uintptr_t>(manager,0x174e8)!=p)return false;
        output=o;return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
// Engine hero id: while the custom Tarnished is updating in the world, its player data (data+0xC7) holds hero::kEngine instead of its own id, so
// Nightreign's hero-specific native code (and the animation script's env(371)) treat it as that hero. A watchdog puts the Tarnished's own id
// back whenever the player has not updated for a moment (menus, loading, leaving the world) so the id is never left changed for long.
constexpr bool kEngageEngineHero=true;
std::atomic<uintptr_t> engagedData{0};
std::atomic<uint64_t> engagedTick{0};
std::atomic<bool> engageWatchdogStarted{false};
std::atomic<uint32_t> engagedWrites{0},restoredWrites{0};
void WriteEngineHero(uintptr_t data) noexcept {
    __try {
        auto* byte=reinterpret_cast<volatile uint8_t*>(data+chr::world::hero::kDataOffset);
        // The preset (51000) already identified the Tarnished, so any other value here (for example one left over from an earlier session or
        // configuration) is set to the configured engine hero id.
        if(*byte!=chr::world::hero::Engine()){*byte=chr::world::hero::Engine();engagedWrites.fetch_add(1,std::memory_order_relaxed);}
        engagedData.store(data);engagedTick.store(GetTickCount64());
    }__except(EXCEPTION_EXECUTE_HANDLER){}
}
// Departing from the hub: the expedition character is built after the hub actor is gone, and the engine attaches each hero's cosmetic parts (the
// Wylder claw mechanism, ...) from the hero id at that moment. So once the hub actor has disappeared (loading) the chosen hero's id is written;
// the departure itself (which picks the character from the hero id) has already happened with 11. Leaving the field puts 11 back the same way.
std::atomic<bool> departing{false};
std::atomic<uint32_t> departWrites{0};
// Returns 0 when unreadable, 1 when the actor still owns the data, 2 when the actor is gone.
int ActorState(uintptr_t data) noexcept {
    __try {
        const auto manager=Read<uintptr_t>(base,0x3c0f0a8);
        const auto actor=manager?Read<uintptr_t>(manager,0x174e8):0;
        return actor&&Read<uintptr_t>(actor,0x5a0)==data?1:2;
    }__except(EXCEPTION_EXECUTE_HANDLER){return 0;}
}
bool WriteHeroByte(uintptr_t data,uint8_t want) noexcept {
    __try {
        if(Read<int32_t>(data,0xe8)!=chr::world::hero::kPreset)return false;
        auto* byte=reinterpret_cast<volatile uint8_t*>(data+chr::world::hero::kDataOffset);
        const uint8_t now=*byte;
        if(now<1||now>11)return false;
        if(now!=want){*byte=want;return true;}
    }__except(EXCEPTION_EXECUTE_HANDLER){}
    return false;
}
void RestoreEngineHero() noexcept {
    const auto data=engagedData.load();
    if(!data||GetTickCount64()-engagedTick.load()<=1500)return;
    const int state=ActorState(data);
    if(state==2&&(departing.load()||chr::world::hero::InHub())) {
        // Loading out of the hub: prepare the field character.
        departing.store(true);
        chr::world::hero::SetInHub(false);
        if(WriteHeroByte(data,chr::world::hero::Engine()))departWrites.fetch_add(1,std::memory_order_relaxed);
#ifdef CHR_WORLD_STARTER_WEAPONS
        chr::world::starter::SetEngaged(true);
#endif
        return;
    }
    if(WriteHeroByte(data,chr::world::hero::kCustom))restoredWrites.fetch_add(1,std::memory_order_relaxed);
    engagedData.store(0);
#ifdef CHR_WORLD_STARTER_WEAPONS
    chr::world::starter::SetEngaged(false);
#endif
}
// Updates the hub state from the actor's map id. A map id that is not set yet (-1, the first moments after a load) keeps the previous state;
// unreadable counts as hub, which keeps the Tarnished's own id.
void UpdateHubState(uintptr_t actor) noexcept {
    uint32_t map=0;
    __try {map=Read<uint32_t>(actor,chr::world::hero::kActorMapOffset);}
    __except(EXCEPTION_EXECUTE_HANDLER){chr::world::hero::SetInHub(true);return;}
    if(map!=0xFFFFFFFFu)chr::world::hero::SetInHub(map==chr::world::hero::kHubMap);
}
void EngageEngineHero(uintptr_t data) noexcept {
    departing.store(false);
    if constexpr(kEngageEngineHero) {
        WriteEngineHero(data);
        if(!engageWatchdogStarted.exchange(true))std::thread([]{for(;;){Sleep(250);RestoreEngineHero();}}).detach();
    }
}
#ifdef CHR_WORLD_ARMOR_MENU
// Marker flag (flag base + 61): set while the local hero is the custom Tarnished, cleared for every other hero, so the Roundtable
// script can skip the native garb shop (which crashes for the Tarnished, who has no native garbs). The engine's own flag reader
// (0x60ce40) locates the bit; this reproduces its lookup to get the byte address and flips that one bit.
void SyncCustomMarker(bool custom) noexcept {
    if(!base)return;
    __try {
        static constexpr uint8_t prologue[12]{0x44,0x8b,0x41,0x1c,0x44,0x8b,0xda,0x33,0xd2,0x41,0x8b,0xc3};
        if(std::memcmp(reinterpret_cast<const void*>(base+0x60ce40),prologue,sizeof prologue))return;
        const auto manager=Read<uintptr_t>(base,0x3c115a8);if(!manager)return;
        const uint32_t flag=kArmorMenuFlagBase+61,divisor=Read<uint32_t>(manager,0x1c);if(!divisor)return;
        const uint32_t block=flag/divisor,remainder=flag-block*divisor;
        const auto header=Read<uintptr_t>(manager,0x38);if(!header)return;
        auto node=Read<uintptr_t>(header,8);auto best=header;
        for(int guard=0;guard<256&&node&&!Read<uint8_t>(node,0x19);++guard){
            if(Read<uint32_t>(node,0x20)>=block){best=node;node=Read<uintptr_t>(node);}else node=Read<uintptr_t>(node,0x10);
        }
        if(best==header||Read<uint8_t>(best,0x19)||block<Read<uint32_t>(best,0x20))return;
        uintptr_t data=0;const auto kind=Read<uint32_t>(best,0x28);
        if(kind==1)data=static_cast<uintptr_t>(Read<uint32_t>(best,0x30))*Read<uint32_t>(manager,0x20)+Read<uintptr_t>(manager,0x28);
        else if(kind==2)data=Read<uintptr_t>(best,0x30);
        if(!data)return;
        auto* byte=reinterpret_cast<volatile char*>(data+(remainder>>3));const char mask=static_cast<char>(1u<<(7-(remainder&7)));
        const bool set=(*byte&mask)!=0;
        if(custom&&!set)_InterlockedOr8(byte,mask);else if(!custom&&set)_InterlockedAnd8(byte,static_cast<char>(~mask));
    }__except(EXCEPTION_EXECUTE_HANDLER){}
}
#endif
#ifdef CHR_WORLD_ARMOR_MENU
// The Roundtable "Tarnished armor" talk menu records its choices as event flags (flag base + slot * 16; flag 0 marks a slot as chosen through the
// menu and flags 1..10 hold the piece index). The engine's own bit reader is called with its flag manager singleton; the prologue is
// verified first so a different executable simply disables the menu.
// ok=false when the reader cannot be verified; suppressed reports the "remove armor for the garb screens" flag (base + 62).
bool ReadMenuFlags(int32_t(&rows)[4],bool& touched,bool& suppressed) noexcept {
    touched=suppressed=false;
    if(!base)return false;
    __try {
        static constexpr uint8_t prologue[12]{0x44,0x8b,0x41,0x1c,0x44,0x8b,0xda,0x33,0xd2,0x41,0x8b,0xc3};
        const auto reader=base+0x60ce40;
        if(std::memcmp(reinterpret_cast<const void*>(reader),prologue,sizeof prologue))return false;
        const auto manager=Read<uintptr_t>(base,0x3c115a8);if(!manager)return false;
        const auto flag=reinterpret_cast<unsigned(*)(uintptr_t,uint32_t)>(reader);
        suppressed=flag(manager,kArmorMenuFlagBase+62)!=0;
        for(uint32_t slot=0;slot<4;++slot){
            const uint32_t first=kArmorMenuFlagBase+slot*16;
            if(!flag(manager,first))continue;
            touched=true;rows[slot]=-1;
            // The chosen piece is stored as its 1-based index in ten flag bits (0 = none).
            uint32_t value=0;
            for(uint32_t bit=0;bit<10;++bit)if(flag(manager,first+1+bit))value|=1u<<bit;
            if(value>=1&&value<=static_cast<uint32_t>(kArmorMenuCount[slot]))rows[slot]=kArmorMenuRows[slot][value-1];
        }
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
#endif
// Private invisible "carrier" rows keep each slot's baseline hero effects (fall immunity, hero flag, 8x rune gain, ult charge) while
// no custom piece is chosen for the slot; -1 where a slot has no carrier.
constexpr LONG CarrierRow(uint32_t slot) noexcept {
#ifdef CHR_WORLD_TORSO_CARRIER
    if(slot==1)return CHR_WORLD_TORSO_CARRIER;
#endif
#ifdef CHR_WORLD_ARMS_CARRIER
#ifdef CHR_WORLD_STARTER_WEAPONS
    if(slot==2)return chr::world::starter::ArmsCarrierRow();
#else
    if(slot==2)return CHR_WORLD_ARMS_CARRIER;
#endif
#endif
#ifdef CHR_WORLD_LEGS_CARRIER
    if(slot==3)return CHR_WORLD_LEGS_CARRIER;
#endif
    (void)slot;return -1;
}
std::atomic<ArmorProvider> armorProvider{nullptr};
// Per-slot record of the chosen-armor rewrites (Roundtable flicker investigation): how often each slot had to be put back and which value
// the game had written there instead.
std::atomic<uint32_t> slotRewrites[4]{};std::atomic<int32_t> slotPrior[4]{},slotWanted[4]{};
// The player data keeps the master copy of the equipment (data +0x270, the same layout as the equipment block; armor ids at +0xdc..+0xe8 of
// it). Every frame the player update (0x675e77, 0x3820f0) copies it over the equipment block (PlayerIns +0x670), so writing only the
// equipment block made the game and the runtime swap head and body every frame (build 169: 7778 rewrites each, game values 10000 / 6100100)
// and the character was rebuilt constantly - the shadow flicker at the Roundtable fires. The chosen rows are written to both copies; the
// game's own master values are kept per player data so the editor strip can put them back.
constexpr size_t kMasterArmor=0x270+0xdc;
std::atomic<uintptr_t> masterData{0};LONG masterOriginal[4]{-1,-1,-1,-1};std::atomic<uint32_t> masterWrites{0};
void WriteMasterArmor(uintptr_t data,const LONG (&wanted)[4]) noexcept {
    if(masterData.load()!=data){
        for(uint32_t i=0;i<4;++i)masterOriginal[i]=Read<LONG>(data,kMasterArmor+i*4);
        masterData.store(data);
    }
    for(uint32_t i=0;i<4;++i){
        auto* slot=reinterpret_cast<volatile LONG*>(data+kMasterArmor+i*4);
        const LONG prior=InterlockedCompareExchange(slot,0,0);
        if(prior!=wanted[i]&&InterlockedCompareExchange(slot,wanted[i],prior)==prior)masterWrites.fetch_add(1,std::memory_order_relaxed);
    }
}
uint32_t ClearPrivateArmor(const Owner& o) noexcept {
    if(!chr::world::hero::IsCustom(o.hero,o.preset))return 0;
    __try {
        if(Read<uintptr_t>(o.actor,0x670)!=o.equipment||Read<uintptr_t>(o.actor,0x5a0)!=o.data)return 0;
        uint32_t n=0;
#ifdef CHR_WORLD_ARMOR_TEST_HEAD
        // Diagnostic only: force the custom hero's four equipment slots to fixed armor rows to test the equip path.
        {const LONG wanted[4]{CHR_WORLD_ARMOR_TEST_HEAD,CHR_WORLD_ARMOR_TEST_BODY,CHR_WORLD_ARMOR_TEST_ARMS,CHR_WORLD_ARMOR_TEST_LEGS};
         for(uint32_t i=0;i<4;++i){auto* slot=reinterpret_cast<volatile LONG*>(o.equipment+0xdc+i*4);
             const LONG prior=InterlockedCompareExchange(slot,0,0);
             if(prior!=wanted[i]&&InterlockedCompareExchange(slot,wanted[i],prior)==prior)++n;}
         return n;}
#else
        {   // Saved armor for the custom hero overrides the private defaults slot by slot.
            int32_t chosen[4]{-1,-1,-1,-1};const auto provider=armorProvider.load(std::memory_order_acquire);
            if(provider&&!editing.load(std::memory_order_acquire)&&provider(chosen)){
                LONG rows[4];
                for(uint32_t i=0;i<4;++i)rows[i]=chosen[i]>=0?static_cast<LONG>(chosen[i]):CarrierRow(i);
                WriteMasterArmor(o.data,rows);
                for(uint32_t i=0;i<4;++i){
                    auto* slot=reinterpret_cast<volatile LONG*>(o.equipment+0xdc+i*4);
                    const LONG wanted=rows[i];
                    const LONG prior=InterlockedCompareExchange(slot,0,0);
                    if(prior!=wanted&&InterlockedCompareExchange(slot,wanted,prior)==prior){
                        ++n;slotRewrites[i].fetch_add(1,std::memory_order_relaxed);
                        slotPrior[i].store(prior,std::memory_order_relaxed);slotWanted[i].store(wanted,std::memory_order_relaxed);
                    }
                }
                return n;
            }
        }
        for(uint32_t i=0;i<4;++i) {
            // Compare/exchange leaves already-replaced or subsequently-selected armor alone.
            auto* slot=reinterpret_cast<volatile LONG*>(o.equipment+0xdc+i*4);
            const LONG expected=6000000+static_cast<LONG>(i)*100;
#ifdef CHR_WORLD_TORSO_CARRIER
            static_assert(CHR_WORLD_TORSO_CARRIER==6100100,"Only the verified private carrier is admitted");
            if(i==1){const LONG prior=InterlockedCompareExchange(slot,0,0);
                if(prior==-1||prior==10100||prior==expected)
                    if(InterlockedCompareExchange(slot,CHR_WORLD_TORSO_CARRIER,prior)==prior)++n;
                continue;}
#endif
            // The private arms/legs rows carry the baseline hero effects; swap them for the (effect-only) carriers when present.
            if(InterlockedCompareExchange(slot,CarrierRow(i),expected)==expected)++n;
        }
        return n;
#endif
    }__except(EXCEPTION_EXECUTE_HANDLER){return 0;}
}
void WorldUpdate(void* actor,float delta) {
    Owner before{};const bool observed=installed.load(std::memory_order_acquire)&&Qualify(actor,before,false);
    if(observed&&chr::world::hero::IsCustom(before.hero,before.preset)){
        UpdateHubState(before.actor);
        EngageEngineHero(before.data);
        // The loaded save slot's id (per-slot files, build 189); twice a second is plenty.
        static unsigned slotTicks=0;if(slotTicks++%30==0)chr::world::slot::Observe(base);
    }
#ifdef CHR_WORLD_ARMOR_MENU
    if(observed)SyncCustomMarker(chr::world::hero::IsCustom(before.hero,before.preset));
#endif
#ifdef CHR_WORLD_HERO_STATS
    if(observed&&chr::world::hero::IsCustom(before.hero,before.preset))chr::world::stats::Tick(base,before.data);
#endif
#ifdef CHR_WORLD_STARTER_WEAPONS
    if(observed){chr::world::starter::SetTarnishedActive(chr::world::hero::IsCustom(before.hero,before.preset));chr::world::starter::EnsureOfflineModes(base);}
    if(observed&&chr::world::hero::IsCustom(before.hero,before.preset)){chr::world::starter::Tick(base);chr::world::starter::SyncHelperItems(before.equipment,before.data);chr::world::starter::RefreshSkillGauge(before.actor);chr::world::starter::ObserveRelics(before.actor,before.equipment);}
#endif
    if(observed) {
        cleared.fetch_add(ClearPrivateArmor(before),std::memory_order_relaxed);
        const auto outer=applyingActor;applyingActor=actor;
        if(callbacks.BeforeUpdate)callbacks.BeforeUpdate(actor);
        applyingActor=outer;
    }
    originalUpdate(actor,delta);
    Owner after{};
    if(observed&&Qualify(actor,after,false)) {
        updates.fetch_add(1,std::memory_order_relaxed);
        if(callbacks.AfterUpdate)callbacks.AfterUpdate(actor);
    }
}
void* WorldDestroy(void* actor,uint32_t flags) {
    // A previously qualified owner may already have left the local-player slot.
    // Retirement is a numeric identity notification; the consumer must not read it.
    if(installed.load(std::memory_order_acquire)&&callbacks.Retire)callbacks.Retire(actor);
    return originalDestroy(actor,flags);
}
// Opening the native editor builds preview models while the local hero wears custom armor; with several pieces equipped the
// garb screen then used a freed preview object and crashed. Return the equipment to the private defaults (no armor, body =
// torso carrier) right before the native constructor runs; the per-frame override stays off until the editor closes.
void StripArmorForEditor() noexcept {
    __try {
        const auto manager=Read<uintptr_t>(base,0x3c0f0a8);if(!manager)return;
        const auto actor=Read<uintptr_t>(manager,0x174e8);Owner o{};
        if(!actor||!Qualify(reinterpret_cast<void*>(actor),o,true))return;
        for(uint32_t i=0;i<4;++i){
            auto* slot=reinterpret_cast<volatile LONG*>(o.equipment+0xdc+i*4);
            InterlockedExchange(slot,CarrierRow(i));
        }
        // The master copy goes back to the game's own values too, or the next player update copies the chosen pieces straight back.
        if(masterData.load()==o.data)
            for(uint32_t i=0;i<4;++i)InterlockedExchange(reinterpret_cast<volatile LONG*>(o.data+kMasterArmor+i*4),masterOriginal[i]);
        stripped.fetch_add(1,std::memory_order_relaxed);
    }__except(EXCEPTION_EXECUTE_HANDLER){}
}
bool BeginEditor(void* owner,uint32_t mode) noexcept {
    if(!installed.load(std::memory_order_acquire)||mode!=2||!owner)return false;
    AcquireSRWLockExclusive(&editorLock);
    const bool take=editorState==EditorState::Idle;
    if(take){editorOwner=owner;editorState=EditorState::Constructing;editing.store(true,std::memory_order_release);editors.fetch_add(1,std::memory_order_relaxed);}
    else {editorConflict.store(true,std::memory_order_release);refusal.store(8,std::memory_order_relaxed);}
    ReleaseSRWLockExclusive(&editorLock);
    if(take)StripArmorForEditor();
    if(take&&callbacks.EditorOpen)callbacks.EditorOpen();return take;
}
void CompleteEditor(void* owner,uint32_t result) noexcept {
    AcquireSRWLockExclusive(&editorLock);
    const bool take=editorOwner==owner&&editorState!=EditorState::Idle;
    if(take){editorOwner=nullptr;editorState=EditorState::Idle;editing.store(editorConflict.load(std::memory_order_acquire),std::memory_order_release);}
    ReleaseSRWLockExclusive(&editorLock);
    if(take&&callbacks.EditorClose)callbacks.EditorClose(result);
#ifdef CHR_WORLD_HERO_STATS
    if(take)chr::world::stats::RequestRescan();
#endif
#ifdef CHR_WORLD_STARTER_WEAPONS
    if(take)chr::world::starter::RequestRescan();
#endif
}
void* EditorConstruct(void* owner,void* context,uintptr_t third,uint32_t fourth,uint32_t mode) {
    const bool tracked=BeginEditor(owner,mode);
    auto* result=originalConstruct(owner,context,third,fourth,mode);
    if(tracked) {
        if(!result)CompleteEditor(owner,3);
        else {AcquireSRWLockExclusive(&editorLock);if(editorOwner==owner&&editorState==EditorState::Constructing)editorState=EditorState::Open;ReleaseSRWLockExclusive(&editorLock);}
    }
    return result;
}
bool BeginResult(void* owner) noexcept {
    AcquireSRWLockExclusive(&editorLock);
    const bool take=editorOwner==owner&&editorState==EditorState::Open;
    if(take)editorState=EditorState::Completing;
    ReleaseSRWLockExclusive(&editorLock);return take;
}
void Finish(void* owner){const bool take=BeginResult(owner);originalFinish(owner);if(take)CompleteEditor(owner,2);}
void Cancel(void* owner){const bool take=BeginResult(owner);originalCancel(owner);if(take)CompleteEditor(owner,3);}
void* EditorDestroy(void* owner,uint32_t flags) {
    AcquireSRWLockExclusive(&editorLock);
    const bool take=editorOwner==owner&&(editorState==EditorState::Open||editorState==EditorState::Constructing);
    if(take)editorState=EditorState::Destroying;
    ReleaseSRWLockExclusive(&editorLock);
    auto* result=originalEditorDestroy(owner,flags);
    if(take)CompleteEditor(owner,3);return result;
}
struct Guard {uintptr_t address{};uint8_t expected[16]{};};
struct Pointer {void* volatile* address{};void* before{};void* after{};bool changed{};};
int FacialGetWithCaller(void* provider,void* output,uint32_t index,uintptr_t caller) {
    const int result=originalPoseGet(provider,output,index);
    if(result==1&&caller==base+0xc85d80&&installed.load(std::memory_order_acquire)&&!editing.load(std::memory_order_acquire)
        &&index>=80&&index<=85&&callbacks.AfterFacialGet)callbacks.AfterFacialGet(provider,output,index);
    return result;
}
int FacialGet(void* provider,void* output,uint32_t index) {
    return FacialGetWithCaller(provider,output,index,reinterpret_cast<uintptr_t>(_ReturnAddress()));
}
struct Plan {Guard guards[10]{};size_t guardCount=9;uint8_t* call{};uint8_t before[5]{},after[5]{};Pointer pointers[6]{};size_t pointerCount=5;
    BOOL(WINAPI* flush)(HANDLE,LPCVOID,SIZE_T)=FlushInstructionCache;
    void*(*exchange)(void* volatile*,void*,void*) noexcept=[](void* volatile* p,void* after,void* before) noexcept{return InterlockedCompareExchangePointer(p,after,before);};};
bool GuardsMatch(const Plan& p) noexcept {
    __try {
        for(size_t i=0;i<p.guardCount;++i){const auto& g=p.guards[i];if(std::memcmp(reinterpret_cast<void*>(g.address),g.expected,16))return false;}
        if(std::memcmp(p.call,p.before,5))return false;
        for(size_t i=0;i<p.pointerCount;++i){const auto& v=p.pointers[i];if(*v.address!=v.before)return false;}
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
[[noreturn]]void Fatal() noexcept {TerminateProcess(GetCurrentProcess(),0xC0000409);__fastfail(7);}
bool FrozenWrite(void* opaque) noexcept {
    auto& p=*static_cast<Plan*>(opaque);if(!GuardsMatch(p))return false;
    bool ok=true;
    for(size_t i=0;i<p.pointerCount;++i){auto& v=p.pointers[i];if(p.exchange(v.address,v.after,v.before)!=v.before){ok=false;break;}v.changed=true;}
    if(ok){std::memcpy(p.call,p.after,5);ok=p.flush(GetCurrentProcess(),p.call,5)!=FALSE;}
    if(!ok) {
        bool rollback=true;std::memcpy(p.call,p.before,5);
        for(size_t i=0;i<p.pointerCount;++i){auto& v=p.pointers[i];if(v.changed){if(p.exchange(v.address,v.before,v.after)!=v.after)rollback=false;v.changed=false;}}
        if(!p.flush(GetCurrentProcess(),p.call,5)||!rollback)Fatal();
    }
    return ok;
}
bool Relative(uintptr_t from,uintptr_t to,int32_t& value) noexcept {
    const auto d=static_cast<int64_t>(to)-static_cast<int64_t>(from);if(d<INT32_MIN||d>INT32_MAX)return false;value=static_cast<int32_t>(d);return true;
}
void* Relay(uintptr_t call,void* target) noexcept {
    SYSTEM_INFO info{};GetSystemInfo(&info);const auto step=static_cast<uintptr_t>(info.dwAllocationGranularity);
    if(!step)return nullptr;const auto aligned=call-call%step;
    for(uintptr_t delta=step;delta<0x7fff0000;delta+=step)for(uint32_t direction=0;direction<2;++direction) {
        if(direction&&aligned<delta)continue;const auto candidate=direction?aligned-delta:aligned+delta;int32_t displacement;
        if(!Relative(call+5,candidate,displacement))continue;
        auto* memory=static_cast<uint8_t*>(VirtualAlloc(reinterpret_cast<void*>(candidate),16,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
        if(!memory)continue;
        const uint8_t jump[6]{0xff,0x25,0,0,0,0};std::memcpy(memory,jump,6);std::memcpy(memory+6,&target,8);
        DWORD old{};if(!VirtualProtect(memory,16,PAGE_EXECUTE_READ,&old)||!FlushInstructionCache(GetCurrentProcess(),memory,14))return nullptr;
        return memory; // Pinned for process lifetime, even when later installation refuses.
    }
    return nullptr;
}
bool SupportedExecutable(uintptr_t image) noexcept {
    if(image!=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)))return false;
    wchar_t path[32768]{};const DWORD n=GetModuleFileNameW(nullptr,path,32768);if(!n||n>=32768)return false;
    const HANDLE file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE)return false;
    BCRYPT_ALG_HANDLE algorithm=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;
    bool ok=BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0;
    if(ok)ok=BCryptCreateHash(algorithm,&hash,nullptr,0,nullptr,0,0)>=0;
    uint8_t bytes[65536]{};DWORD count=0;
    while(ok){if(!ReadFile(file,bytes,sizeof(bytes),&count,nullptr)){ok=false;break;}if(!count)break;ok=BCryptHashData(hash,bytes,count,0)>=0;}
    uint8_t digest[32]{};if(ok)ok=BCryptFinishHash(hash,digest,32,0)>=0;
    if(hash)BCryptDestroyHash(hash);if(algorithm)BCryptCloseAlgorithmProvider(algorithm,0);CloseHandle(file);
    constexpr uint8_t expected[]{0x95,0x45,0xe8,0x73,0x29,0x19,0xbb,0x6a,0x63,0x90,0x4c,0xb7,0x32,0x23,0x64,0x1b,0x3c,0x4f,0x9a,0x67,0x86,0x9b,0xe5,0x72,0x26,0x12,0xac,0xca,0x41,0x3e,0x8b,0x3a};
    return ok&&!std::memcmp(digest,expected,32);
}
bool CopyInput(uint32_t body,const uint8_t* face,const char16_t* name,uint32_t units,uint8_t(&copy)[288],char16_t(&text)[17]) noexcept {
    if(body>1||!face||!name||units>16)return false;
    __try {
        std::memcpy(copy,face,288);
        if(std::memcmp(copy,"FACE",4)||*reinterpret_cast<uint32_t*>(copy+4)!=4||*reinterpret_cast<uint32_t*>(copy+8)!=288)return false;
        for(uint32_t i=0;i<units;++i){text[i]=name[i];if(!text[i])return false;
            if(text[i]>=0xd800&&text[i]<=0xdbff){if(i+1>=units)return false;++i;text[i]=name[i];if(text[i]<0xdc00||text[i]>0xdfff)return false;}
            else if(text[i]>=0xdc00&&text[i]<=0xdfff)return false;}
        if(name[units])return false;text[units]=0;return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
}
bool Ready() noexcept{return installed.load(std::memory_order_acquire);}
bool EditorActive() noexcept{return editing.load(std::memory_order_acquire);}
void SetArmorProvider(ArmorProvider provider) noexcept{armorProvider.store(provider,std::memory_order_release);}
bool MenuArmor(int32_t(&rows)[4]) noexcept{
#ifdef CHR_WORLD_ARMOR_MENU
    bool touched,suppressed;
    // Readable flags are the answer, chosen or not: untouched slots stay -1 (none).
    return installed.load(std::memory_order_acquire)&&ReadMenuFlags(rows,touched,suppressed)&&!suppressed;
#else
    (void)rows;return false;
#endif
}
bool MenuArmorSuppressed() noexcept{
#ifdef CHR_WORLD_ARMOR_MENU
    int32_t rows[4]{-1,-1,-1,-1};bool touched,suppressed;
    return installed.load(std::memory_order_acquire)&&ReadMenuFlags(rows,touched,suppressed)&&suppressed;
#else
    return false;
#endif
}
void DescribeEngineHero(char* buffer,size_t size) noexcept {
    uint32_t now=0xffffffffu;
    __try {const auto data=engagedData.load();if(data)now=Read<uint8_t>(data,chr::world::hero::kDataOffset);}__except(EXCEPTION_EXECUTE_HANDLER){}
    std::snprintf(buffer,size,"EngineHero engage=%d target=%d writes=%u restores=%u departs=%u hub=%d current=%d",kEngageEngineHero?1:0,static_cast<int>(chr::world::hero::Engine()),engagedWrites.load(),restoredWrites.load(),departWrites.load(),chr::world::hero::InHub()?1:0,static_cast<int>(now));
}
void DescribeArmorSlots(char* buffer,size_t size) noexcept {
    std::snprintf(buffer,size,"ArmorSlots masterWrites=%u masterOriginal=%d,%d,%d,%d rewrites=%u,%u,%u,%u gameValue=%d,%d,%d,%d wanted=%d,%d,%d,%d",
        masterWrites.load(),static_cast<int>(masterOriginal[0]),static_cast<int>(masterOriginal[1]),static_cast<int>(masterOriginal[2]),static_cast<int>(masterOriginal[3]),
        slotRewrites[0].load(),slotRewrites[1].load(),slotRewrites[2].load(),slotRewrites[3].load(),
        slotPrior[0].load(),slotPrior[1].load(),slotPrior[2].load(),slotPrior[3].load(),
        slotWanted[0].load(),slotWanted[1].load(),slotWanted[2].load(),slotWanted[3].load());
}
Status ReadStatus() noexcept{return{Ready()?1u:0u,refusal.load(),editors.load(),cleared.load(),updates.load(),applications.load()};}
bool ApplyAppearance(void* actor,uint32_t body,const uint8_t* face,const char16_t* name,uint32_t units) {
    if(!Ready()||EditorActive()||applyingActor!=actor)return false;
    Owner owner{};if(!Qualify(actor,owner,true))return false;
    uint8_t copy[288]{};char16_t text[17]{};if(!CopyInput(body,face,name,units,copy,text))return false;
    __try {const auto manager=Read<uintptr_t>(base,0x3c078d0);if(!manager||Read<uintptr_t>(manager,8)!=owner.data)return false;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    // Exact code guards were checked before publication and inside frozen install.
    // Native calls deliberately stay outside any SEH handler or metadata lock.
    setBody(static_cast<uint8_t>(body));setFace(copy);setName(text);
    applications.fetch_add(1,std::memory_order_relaxed);return true;
}
bool Install(uintptr_t image,Callbacks cb,FrozenInstaller installer) noexcept {
    bool expected=false;if(!attempted.compare_exchange_strong(expected,true))return false;
    refusal.store(1);if(!installer||!SupportedExecutable(image))return false;
    base=image;callbacks=cb;Plan p{};
    // These are comparison bytes only. The sole code mutation replaces one whole CALL.
    constexpr uintptr_t rvas[]{0x670c40,0x667610,0x96cef0,0x96db20,0x96dae0,0x96d920,0x7ed570,0x7ed400,0x7ed6a0};
    constexpr uint8_t guards[9][16]={
        {0x40,0x57,0x48,0x83,0xec,0x50,0x48,0x83,0xb9,0x78,0x06,0,0,0,0x48,0x8b},
        {0x48,0x89,0x5c,0x24,0x08,0x57,0x48,0x83,0xec,0x20,0x8b,0xda,0x48,0x8b,0xf9,0xe8},
        {0x40,0x55,0x53,0x56,0x57,0x41,0x54,0x41,0x56,0x41,0x57,0x48,0x8d,0xac,0x24,0xa0},
        {0x40,0x53,0x48,0x83,0xec,0x20,0x48,0x8b,0xd9,0x48,0x81,0xc1,0x98,0x78,0,0},
        {0x40,0x53,0x48,0x83,0xec,0x20,0x48,0x8b,0xd9,0x48,0x81,0xc1,0x98,0x78,0,0},
        {0x48,0x89,0x5c,0x24,0x10,0x48,0x89,0x4c,0x24,0x08,0x55,0x56,0x57,0x48,0x83,0xec},
        {0x40,0x53,0x48,0x83,0xec,0x20,0x48,0x83,0x3d,0x5a,0x74,0x42,0x03,0,0x0f,0xb6},
        {0x48,0x81,0xec,0x58,0x01,0,0,0x48,0x8b,0x05,0x5a,0x8b,0x2f,0x03,0x48,0x33},
        {0x40,0x53,0x48,0x83,0xec,0x20,0x48,0x83,0x3d,0x2a,0x73,0x42,0x03,0,0x48,0x8b}};
    for(size_t i=0;i<9;++i){p.guards[i].address=base+rvas[i];std::memcpy(p.guards[i].expected,guards[i],16);}
    p.call=reinterpret_cast<uint8_t*>(base+0x84a6e0);const uint8_t call[]{0xe8,0x0b,0x28,0x12,0};std::memcpy(p.before,call,5);
    p.pointers[0]={reinterpret_cast<void* volatile*>(base+0x2c307f8+0x530),reinterpret_cast<void*>(base+0x670c40),reinterpret_cast<void*>(&WorldUpdate)};
    p.pointers[1]={reinterpret_cast<void* volatile*>(base+0x2c307f8+8),reinterpret_cast<void*>(base+0x667610),reinterpret_cast<void*>(&WorldDestroy)};
    p.pointers[2]={reinterpret_cast<void* volatile*>(base+0x2c539d8+0x98),reinterpret_cast<void*>(base+0x96db20),reinterpret_cast<void*>(&Finish)};
    p.pointers[3]={reinterpret_cast<void* volatile*>(base+0x2c539d8+0xa0),reinterpret_cast<void*>(base+0x96dae0),reinterpret_cast<void*>(&Cancel)};
    p.pointers[4]={reinterpret_cast<void* volatile*>(base+0x2c539d8+8),reinterpret_cast<void*>(base+0x96d920),reinterpret_cast<void*>(&EditorDestroy)};
    if(cb.AfterFacialGet){
        const uint8_t getter[16]{0x48,0x8b,0x41,0x68,0x48,0x85,0xc0,0x74,0x40,0x4c,0x8b,0x89,0x80,0,0,0};
        p.guards[9].address=base+0xc83940;std::memcpy(p.guards[9].expected,getter,16);p.guardCount=10;
        p.pointers[5]={reinterpret_cast<void* volatile*>(base+0x2c8fd50),reinterpret_cast<void*>(base+0xc83940),reinterpret_cast<void*>(&FacialGet)};
        p.pointerCount=6;originalPoseGet=reinterpret_cast<PoseGetFn>(p.pointers[5].before);
    }
    refusal.store(2);if(!GuardsMatch(p))return false;
    originalUpdate=reinterpret_cast<UpdateFn>(p.pointers[0].before);originalDestroy=reinterpret_cast<DestroyFn>(p.pointers[1].before);
    originalFinish=reinterpret_cast<ResultFn>(p.pointers[2].before);originalCancel=reinterpret_cast<ResultFn>(p.pointers[3].before);
    originalEditorDestroy=reinterpret_cast<DestroyFn>(p.pointers[4].before);originalConstruct=reinterpret_cast<ConstructFn>(base+0x96cef0);
    setBody=reinterpret_cast<void(*)(uint8_t)>(base+0x7ed570);setFace=reinterpret_cast<void(*)(const uint8_t*)>(base+0x7ed400);setName=reinterpret_cast<void(*)(const char16_t*)>(base+0x7ed6a0);
    HMODULE module=nullptr;refusal.store(3);
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,reinterpret_cast<LPCWSTR>(&Install),&module))return false;
    auto* relay=Relay(reinterpret_cast<uintptr_t>(p.call),reinterpret_cast<void*>(&EditorConstruct));int32_t offset{};
    refusal.store(4);if(!relay||!Relative(reinterpret_cast<uintptr_t>(p.call)+5,reinterpret_cast<uintptr_t>(relay),offset))return false;
    p.after[0]=0xe8;std::memcpy(p.after+1,&offset,4);
    struct Page{uintptr_t address{};DWORD old{};bool changed{};};Page pages[7]{};size_t count=0;
    SYSTEM_INFO info{};GetSystemInfo(&info);if(!info.dwPageSize)return false;
    auto add=[&](uintptr_t address,size_t size){const auto page=address-address%info.dwPageSize;if(size>info.dwPageSize||address-page>info.dwPageSize-size)return false;
        for(size_t i=0;i<count;++i)if(pages[i].address==page)return true;if(count==7)return false;pages[count++].address=page;return true;};
    bool ok=add(reinterpret_cast<uintptr_t>(p.call),5);for(size_t i=0;i<p.pointerCount;++i)ok=add(reinterpret_cast<uintptr_t>(p.pointers[i].address),8)&&ok;
    refusal.store(5);
    if(ok)for(size_t i=0;i<count;++i){auto& v=pages[i];if(!VirtualProtect(reinterpret_cast<void*>(v.address),info.dwPageSize,PAGE_EXECUTE_READWRITE,&v.old)){ok=false;break;}v.changed=true;}
    refusal.store(6);const bool patched=ok&&installer(&p,&FrozenWrite,reinterpret_cast<uintptr_t>(p.call),5);
    bool restored=true;for(size_t i=0;i<count;++i)if(pages[i].changed){DWORD unused{};if(!VirtualProtect(reinterpret_cast<void*>(pages[i].address),info.dwPageSize,pages[i].old,&unused))restored=false;}
    if(!restored){refusal.store(7);return false;}if(!patched)return false;
    installed.store(true,std::memory_order_release);refusal.store(0);return true;
}
}
