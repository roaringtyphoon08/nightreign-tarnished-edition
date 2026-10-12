#include "starter_weapons.h"
#ifdef CHR_WORLD_STARTER_WEAPONS
#include <atomic>
#include <cstdio>
#include <cstring>
#include <thread>
#include <mutex>
#include <initializer_list>
#include "hero_identity.h"
#include "event_flags.h"
#include "starter_weapons_data.h"
#include "param_scan.h"

namespace chr::world::starter {
namespace {
// Flag layout from kLoadoutFlagBase: slot s (0 mainhand, 1 offhand, 2 Dormant Power) at +256 + s*16: +0 chosen, +1..+10 index (1-based; 0 = none).
constexpr uint32_t kFirst=kLoadoutFlagBase+256;
constexpr int kMaxTargets=16;
struct Target {uintptr_t address;};
Target targets[kMaxTargets],carrierTargets[kMaxTargets],ownHeroTargets[kMaxTargets],armsTargets[kMaxTargets],scriptTargets[kMaxTargets],allHeroTargets[10][kMaxTargets];
std::atomic<int> targetCount{0},carrierCount{0},ownHeroCount{0},armsCount{0},scriptCount{0},scanState{0},allHeroCount[10];
// The heroes whose character skill and ultimate the Tarnished carries (1 Wylder .. 10 Undertaker), chosen at the Roundtable (menu slots 3 and 4);
// 0 = none (build 187: a "None" entry, and never chosen means none instead of the regulation's Guardian skill / Raider ultimate).
constexpr int kDefaultSkillHero=0,kDefaultUltimateHero=0;
std::atomic<int> skillHero{kDefaultSkillHero},ultimateHero{kDefaultUltimateHero},scriptHero{11};
// The hero whose passive the Tarnished carries (menu slot 5); 0 = none (also when never chosen).
std::atomic<int> passiveChoice{0};
int PassiveHero() noexcept { const int p=passiveChoice.load();return p>=1&&p<=10?p:0; }
bool IsHero(int h) noexcept { return h>=1&&h<=10; }
// Texts the runtime shows for "None" (added to menu_dlc01 / CL_MenuText by msg-set, build 188).
constexpr int32_t kNoneTitleText=900000120,kNoneSkillText=900000121,kNoneUltimateText=900000122,kNonePassiveText=900000123;
int32_t WantedSpawnEffect() noexcept;
// HeroParam offsets of the passive's texts and icon (CL_MenuText 415010+, 416000+, icon 41850+, 416100+, 415000+), copied into the
// Tarnished's own row from the chosen passive hero's row so the HUD names the right passive.
constexpr int kPassiveTextOffsets[5]={124,128,132,148,156};// The animation script's patched constants (private ids 3710/3711, then base/skill/ult hero), as the script VM holds them in memory: 16-byte values,
// a float at +0 and the number tag 3 at +8. Only the skill and ultimate floats (entries 3 and 4) are rewritten.
constexpr uint8_t kScriptHead[32]={0x00,0xe0,0x67,0x45,0,0,0,0,3,0,0,0,0,0,0,0, 0x00,0xf0,0x67,0x45,0,0,0,0,3,0,0,0,0,0,0,0};
// (the two entries in front of the head are the number 371 and the Tarnished hero id the wrapper replaces answers for: the hero id the engine currently
// sees for the Tarnished, 11 while it is not in the world)
constexpr int kScriptIdOffset=-32,kScriptHeroOffset=-16,kScriptSkillOffset=48,kScriptUltimateOffset=64;
// Scripts from hks-patch-008 on append the private id 3712 (+80) and the passive hero (+96): guard, evasion, stamina and damage-reaction lookups.
constexpr int kScriptPassiveIdOffset=80,kScriptPassiveOffset=96;
std::atomic<int> scriptPassiveCopies{0},scriptPassiveValue{0};
// Diagnostic (build 155): the 128 bytes from 3710's entry of the first located script copy, as 32 hex words.
char scriptDump[32*9+1]{};
// CharaInitParam offset 0x124 holds the speffect a hero spawns with (49000 + 100 * (type - 1)); the Tarnished takes the chosen passive hero's.
constexpr int kSpawnEffectOffset=0x124;
constexpr int32_t SpawnEffect(int skill) noexcept { return 49000+100*(skill-1); }
// None keeps the preset's own spawn effect.
int32_t WantedSpawnEffect() noexcept {
    if(IsHero(PassiveHero()))return SpawnEffect(PassiveHero());
    int32_t own;std::memcpy(&own,kPresetRow+kSpawnEffectOffset,4);return own;
}
std::atomic<uint32_t> scanMilliseconds{0};
// Hero type: byte 0xDE of the preset row is the hero id the behavior script reads through env(371) (native presets hold 1..10, the Tarnished
// 11). The game's own preset lookup needs 11, so the byte is switched to kHeroType only while the Tarnished is updating in the world and
// put back by a watchdog whenever it is not.
constexpr size_t kHeroByte=0xDE;
// The animation script now gets the hero type from a patched action/script/c0000.hks, so the preset byte stays at the Tarnished's own id:
// flipping it made the character-select roster list a duplicate Wylder and load Wylder instead of the Tarnished.
constexpr bool kFlipHeroByte=false;
constexpr uint8_t kHeroType=1;
std::atomic<uint64_t> lastTick{0};
std::atomic<bool> watchdogStarted{false},heroFlipped{false},sweeperStarted{false};
// The weapon slots (4..7, 12..15), the helper items (0x4c..0x57) and the hero byte are the only bytes the runtime changes.
bool PresetEditedByte(size_t i) noexcept {
    return (i>=4&&i<8)||(i>=12&&i<16)||(i>=static_cast<size_t>(kHelperSkillOffset)&&i<static_cast<size_t>(kHelperExtraOffset)+4)||(i>=static_cast<size_t>(kSpawnEffectOffset)&&i<static_cast<size_t>(kSpawnEffectOffset)+4)||i==kHeroByte;
}
bool SanePreset(const uint8_t* row) noexcept {
    for(size_t i=0;i<sizeof kPresetRow;++i)if(!PresetEditedByte(i)&&row[i]!=kPresetRow[i])return false;
    return row[kHeroByte]>=1&&row[kHeroByte]<=11;
}
// Mainhand when none was ever chosen (build 187, user: the Tarnished's default weapon is the Club). Until the menu's flags are read the preset
// gets the Club and keeps its own offhand (the start values used to be 0, which wrote weapon id 0 into the preset before the flags were read).
constexpr int kDefaultRightWeapon=11010000;
// Offhand never chosen = empty (the preset's own is Wylder's shield); -1 is what the menu's None writes.
constexpr int kDefaultLeftWeapon=-1;
// The mainhand is written as its "starting armament" copy (Chr.Data starter-copies: id + 9000, EquipParamWeapon byte 0x107 bit 0 set): the game
// applies the skill-change / starting-damage relics only to a weapon with that bit, and levels it up with the hero like the nightfarers' own.
constexpr int kStarterCopyOffset=9000;
constexpr int StarterCopy(int id) noexcept {
    for(int i=0;i<kLoadoutWeaponCount;++i)if(kLoadoutWeapons[i]==id)return id+kStarterCopyOffset;
    return id;
}
// Staffs (33xxxxxx) and seals (34xxxxxx) carry the starting-catalyst bit instead, so the offhand gets its copy too when it is a catalyst
// (the sorcery / incantation relics take the first equipped weapon with that bit, either hand).
constexpr int OffhandCopy(int id) noexcept { return id>=33000000&&id<35000000?StarterCopy(id):id; }
struct State {int right=-2,left=-2,dormant=-2,skill=-2,ultimate=-2,passive=-2;bool applied=false;int desiredDormant=-2;uint32_t patches=0,reads=0,rescans=0,repatches=0,ticks=0,sweeps=0;int desiredRight=StarterCopy(kDefaultRightWeapon),desiredLeft=kDefaultLeftWeapon;} state;

// Reads one slot: returns -2 when the slot was never chosen through the menu (keep the preset's own weapon), otherwise the
// weapon id (-1 for no offhand).
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
bool (*choiceFlagTest)(uintptr_t,uint32_t,bool&) noexcept=nullptr;
#endif
bool ReadChoiceFlag(uintptr_t base,uint32_t flag,bool& ok) noexcept {
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
    if(choiceFlagTest)return choiceFlagTest(base,flag,ok);
#endif
    return flags::Read(base,flag,ok);
}
int ReadSlot(uintptr_t base,int slot,bool& ok) noexcept {
    bool good=true;
    if(!ReadChoiceFlag(base,kFirst+slot*16,good)){ok=good;return -2;}
    ok=good;
    int index=0;
    for(int b=0;b<10;++b){bool g=true;if(ReadChoiceFlag(base,kFirst+slot*16+1+b,g))index|=1<<b;ok=ok&&g;}
    if(slot==2){if(index==0)return -1;return index<=kDormantCount?kDormantEffects[index-1]:-1;}
    if(slot==3||slot==5)return index>=1&&index<=10?index:index==0?0:-2;
    if(slot==4)return index>=1&&index<=kUltimateHeroCount?kUltimateHeroList[index-1]:index==0?0:-2;
    if(index==0)return slot==0?-2:-1;
    if(index>kLoadoutWeaponCount)return -2;
    return kLoadoutWeapons[index-1];
}

bool SaneOwnHeroRow(const uint8_t* row) noexcept;
bool EditedOwnByte(int i) noexcept;
bool SaneNativeRow(int hero,const uint8_t* row) noexcept;
bool AcceptPreset(const uint8_t* row){return SanePreset(row);}
bool EditedPreset(size_t i){return PresetEditedByte(i);}
bool AcceptOwnHeroRow(const uint8_t* row){return SaneOwnHeroRow(row);}
bool EditedOwnHeroRow(size_t i){return EditedOwnByte(static_cast<int>(i));}
bool SaneAt(int kind,int hero,uintptr_t address) noexcept {
    __try {
        const auto* row=reinterpret_cast<const uint8_t*>(address);
        switch(kind){
        case 0:return SanePreset(row);
        case 1:return std::memcmp(row,kCarrierRow,48)==0&&std::memcmp(row+52,kCarrierRow+52,364)==0;
        case 2:return SaneNativeRow(hero,row);
        case 3:return SaneOwnHeroRow(row);
        case 4:return std::memcmp(row,kArmsCarrierRow,sizeof kArmsCarrierRow)==0;
        default:return std::memcmp(row,kScriptHead,sizeof kScriptHead)==0;
        }
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
void Merge(Target* list,std::atomic<int>& count,const scan::Result& found,int kind,int hero) noexcept {
    uintptr_t keep[kMaxTargets];int n=0;
    for(int t=0,c=count.load();t<c&&n<kMaxTargets;++t)if(list[t].address&&SaneAt(kind,hero,list[t].address))keep[n++]=list[t].address;
    for(int h=0;h<found.count&&n<kMaxTargets;++h){
        bool known=false;for(int k=0;k<n;++k)known|=keep[k]==found.addresses[h];
        if(!known)keep[n++]=found.addresses[h];
    }
    count.store(0);
    for(int k=0;k<n;++k)list[k].address=keep[k];
    count.store(n);
}

void Patch() noexcept;
void ApplyOwnRows() noexcept;
void ApplyScript() noexcept;
void PublishHeroes(int skill,int ultimate,int passive) noexcept;
// The game builds the character from the preset row before the menu's flags can be read, so the first spawn used the regulation's defaults
// (Guardian skill, Raider ultimate). chr_hero11.dll remembers the last loadout; it is applied as soon as the rows are located, while the
// flags are still unreadable (the flags take over once they can be read).
std::atomic<bool> savedLoadoutApplied{false};
std::atomic<uint32_t> helperWrites{0};
uintptr_t imageBaseForGauge=0;
void ApplySavedLoadout() noexcept {
    if(state.reads||savedLoadoutApplied.exchange(true))return;
    using Saved=bool(*)(int*,int*,int*);
    HMODULE module=GetModuleHandleW(L"chr_hero11.dll");if(!module)return;
    const auto saved=reinterpret_cast<Saved>(GetProcAddress(module,"ChrHero11SavedLoadout"));if(!saved)return;
    int skill=0,ultimate=0,passive=0;
    if(!saved(&skill,&ultimate,&passive))return;
    skillHero.store(IsHero(skill)?skill:0);ultimateHero.store(IsHero(ultimate)?ultimate:0);passiveChoice.store(IsHero(passive)?passive:0);
    Patch();ApplyOwnRows();ApplyScript();PublishHeroes(skill,ultimate,PassiveHero());
}

// Finds the Tarnished preset row and the legs effect carrier row in one pass (background thread).
// The preset row and the Tarnished's HeroParam row are matched with their sanity checks (patched bytes ignored): the game sometimes builds
// fresh copies of its tables from rows the runtime already patched, which an exact match would never find again (build 147: skill and
// ultimate visuals stayed on the old heroes after such a copy).
constexpr int kPatternCount=15;
void MakePatterns(scan::Pattern (&patterns)[kPatternCount]) noexcept {
    patterns[0]={kPresetRow,sizeof kPresetRow,AcceptPreset,EditedPreset};patterns[1]={kCarrierRow,sizeof kCarrierRow};patterns[2]={kAllHeroRows[0],sizeof kAllHeroRows[0]};
    patterns[3]={kTarnishedHeroRow,sizeof kTarnishedHeroRow,AcceptOwnHeroRow,EditedOwnHeroRow};patterns[4]={kArmsCarrierRow,sizeof kArmsCarrierRow};patterns[5]={kScriptHead,sizeof kScriptHead};
    for(int h=1;h<10;++h)patterns[5+h]={kAllHeroRows[h],sizeof kAllHeroRows[h]};
}
// Every address a copy was ever found at (newest last): the quick sweep searches their reservations, where the game puts fresh copies.
constexpr int kMaxHints=64;
uintptr_t hints[kMaxHints];std::atomic<int> hintCount{0};
std::mutex hintLock;
void RememberHints(const scan::Result* found) noexcept {
    std::lock_guard<std::mutex> guard(hintLock);
    for(int p=0;p<kPatternCount;++p)for(int h=0;h<found[p].count;++h){
        const uintptr_t a=found[p].addresses[h];bool known=false;
        for(int k=0,n=hintCount.load();k<n;++k)known|=hints[k]==a;
        if(known)continue;
        int n=hintCount.load();
        if(n==kMaxHints){std::memmove(hints,hints+1,sizeof(uintptr_t)*(kMaxHints-1));n=kMaxHints-1;}
        hints[n]=a;hintCount.store(n+1);
    }
}
// Merges a search's results into the target lists; true when a copy appeared that was not known before.
bool Fresh(const Target* list,int count,const scan::Result& r) noexcept {
    for(int h=0;h<r.count;++h){bool known=false;for(int t=0;t<count;++t)known|=list[t].address==r.addresses[h];if(!known)return true;}
    return false;
}
bool Collect(const scan::Result* found) noexcept {
    bool changed=Fresh(targets,targetCount.load(),found[0])||Fresh(carrierTargets,carrierCount.load(),found[1])||Fresh(ownHeroTargets,ownHeroCount.load(),found[3])||
        Fresh(armsTargets,armsCount.load(),found[4])||Fresh(scriptTargets,scriptCount.load(),found[5]);
    for(int hero=0;hero<10;++hero)changed=changed||Fresh(allHeroTargets[hero],allHeroCount[hero].load(),found[hero==0?2:5+hero]);
    Merge(targets,targetCount,found[0],0,0);
    Merge(carrierTargets,carrierCount,found[1],1,0);
    for(int hero=0;hero<10;++hero)Merge(allHeroTargets[hero],allHeroCount[hero],found[hero==0?2:5+hero],2,hero);
    Merge(ownHeroTargets,ownHeroCount,found[3],3,0);
    Merge(armsTargets,armsCount,found[4],4,0);
    Merge(scriptTargets,scriptCount,found[5],5,0);
    RememberHints(found);
    return changed;
}
void Scan() noexcept {
    scan::Pattern patterns[kPatternCount]{};MakePatterns(patterns);
    scan::Result found[kPatternCount]{};
    const auto elapsed=scan::FindAll(patterns,kPatternCount,found);
    // Keep previously located copies that still look right (they may already carry patched values, which the pristine patterns no longer
    // match) and add the new ones; copies that no longer look right (freed or replaced tables) are dropped.
    Collect(found);
    scanMilliseconds.store(elapsed);
    scanState.store(2);
    ApplySavedLoadout();
}
// Quick sweep (build 187): a respawn rebuilds the character from fresh copies of the preset, the HeroParam row and the animation script, which
// the full search (7-14 s) found only seconds later, so the Tarnished briefly had the regulation's Guardian skill / Raider ultimate. The
// reservations of the known copies are searched instead (milliseconds) a few times a second.
std::atomic<uint32_t> quickSweeps{0},quickFinds{0},quickMilliseconds{0};
bool QuickScan() noexcept {
    uintptr_t copy[kMaxHints];int n=0;
    {std::lock_guard<std::mutex> guard(hintLock);n=hintCount.load();std::memcpy(copy,hints,sizeof(uintptr_t)*n);}
    if(n==0)return false;
    scan::Pattern patterns[kPatternCount]{};MakePatterns(patterns);
    scan::Result found[kPatternCount]{};
    quickMilliseconds.store(scan::FindAllNear(patterns,kPatternCount,found,copy,n));
    ++quickSweeps;
    const bool changed=Collect(found);
    if(changed)++quickFinds;
    return changed;
}

// The three helper-equipment slots (character skill, ultimate, extra) for the chosen skill and ultimate heroes. The extra item belongs to whichever
// kit has one (the skill hero's first).
void HelperItems(int32_t& skillItem,int32_t& ultimateItem,int32_t& extraItem) noexcept {
    const int skill=skillHero.load(),ultimate=ultimateHero.load();
    skillItem=IsHero(skill)?kSkillItem[skill-1]:-1;ultimateItem=IsHero(ultimate)?kUltimateItem[ultimate-1]:-1;
    extraItem=IsHero(skill)&&kExtraItem[skill-1]!=-1?kExtraItem[skill-1]:IsHero(ultimate)?kExtraItem[ultimate-1]:-1;
}

// Rewrites the first right/left weapon ids (offsets 4 and 12) of every located copy of the preset row. A copy whose other bytes
// no longer match is dropped.
void Patch() noexcept {
    const int count=targetCount.load();
    for(int t=0;t<count;++t){
        auto& target=targets[t];if(!target.address)continue;
        __try {
            auto* row=reinterpret_cast<uint8_t*>(target.address);
            const bool sane=SanePreset(row);
            if(!sane){target.address=0;continue;}
            DWORD old=0;VirtualProtect(row,sizeof kPresetRow,PAGE_READWRITE,&old);
            if(state.desiredRight!=-2)std::memcpy(row+4,&state.desiredRight,4);
            if(state.desiredLeft!=-2)std::memcpy(row+12,&state.desiredLeft,4);
            {int32_t skillItem,ultimateItem,extraItem;HelperItems(skillItem,ultimateItem,extraItem);
             std::memcpy(row+kHelperSkillOffset,&skillItem,4);std::memcpy(row+kHelperUltimateOffset,&ultimateItem,4);std::memcpy(row+kHelperExtraOffset,&extraItem,4);
             const int32_t spawnEffect=WantedSpawnEffect();std::memcpy(row+kSpawnEffectOffset,&spawnEffect,4);}
            if constexpr(kFlipHeroByte){row[kHeroByte]=kHeroType;heroFlipped.store(true);}
            DWORD ignored=0;VirtualProtect(row,sizeof kPresetRow,old,&ignored);
        }__except(EXCEPTION_EXECUTE_HANDLER){target.address=0;}
    }
    // Dormant Power: third resident effect (offset 48) of the legs effect carrier row.
    const int carriers=carrierCount.load();
    for(int t=0;t<carriers;++t){
        auto& target=carrierTargets[t];if(!target.address||state.desiredDormant==-2)continue;
        __try {
            auto* row=reinterpret_cast<uint8_t*>(target.address);
            const bool sane=std::memcmp(row,kCarrierRow,48)==0&&std::memcmp(row+52,kCarrierRow+52,364)==0;
            if(!sane){target.address=0;continue;}
            DWORD old=0;VirtualProtect(row,56,PAGE_READWRITE,&old);
            std::memcpy(row+48,&state.desiredDormant,4);
            DWORD ignored=0;VirtualProtect(row,56,old,&ignored);
        }__except(EXCEPTION_EXECUTE_HANDLER){target.address=0;}
    }
    ++state.patches;
}
// Native hero rows. While the Tarnished carries hero id h in its player data the engine reads HeroParam row h: its stat block (heroStatusParamId) is
// pointed at the Tarnished's block and its ultimate texts/icons at the chosen ultimate hero's, then the original bytes are put back whenever the
// Tarnished is not in the world. Every other byte of a located row must match the shipped row.
std::atomic<bool> engagedStats{false};
bool EditedNativeByte(int i) noexcept {
    if(i>=kHeroStatusOffset&&i<kHeroStatusOffset+4)return true;
    for(int o:kUltimateTextOffsets)if(i>=o&&i<o+4)return true;
    return false;
}
bool SaneNativeRow(int hero,const uint8_t* row) noexcept {
    for(int i=0;i<static_cast<int>(sizeof kAllHeroRows[0]);++i)if(!EditedNativeByte(i)&&row[i]!=kAllHeroRows[hero][i])return false;
    return true;
}
void ApplyHeroRows(bool engaged) noexcept {
    const int engineHero=chr::world::hero::Engine(),ultimate=ultimateHero.load();
    for(int hero=0;hero<10;++hero){
        const bool wanted=engaged&&hero+1==engineHero;
        int32_t status=wanted?kTarnishedStatusBlock:0;
        if(!wanted)std::memcpy(&status,kAllHeroRows[hero]+kHeroStatusOffset,4);
        int32_t ult[4];
        for(int k=0;k<4;++k){if(wanted&&IsHero(ultimate))ult[k]=kHeroUltimateText[ultimate-1][k];else std::memcpy(&ult[k],kAllHeroRows[hero]+kUltimateTextOffsets[k],4);}
        for(int t=0,count=allHeroCount[hero].load();t<count;++t){
            auto& target=allHeroTargets[hero][t];if(!target.address)continue;
            __try {
                auto* row=reinterpret_cast<uint8_t*>(target.address);
                if(!SaneNativeRow(hero,row)){target.address=0;continue;}
                bool same=std::memcmp(row+kHeroStatusOffset,&status,4)==0;
                for(int k=0;same&&k<4;++k)same=std::memcmp(row+kUltimateTextOffsets[k],&ult[k],4)==0;
                if(same)continue;
                DWORD old=0;VirtualProtect(row,sizeof kAllHeroRows[0],PAGE_READWRITE,&old);
                std::memcpy(row+kHeroStatusOffset,&status,4);
                for(int k=0;k<4;++k)std::memcpy(row+kUltimateTextOffsets[k],&ult[k],4);
                DWORD ignored=0;VirtualProtect(row,sizeof kAllHeroRows[0],old,&ignored);
            }__except(EXCEPTION_EXECUTE_HANDLER){target.address=0;}
        }
    }
}
// The Tarnished's own HeroParam row: skill cooldown and usage count follow the chosen skill hero. Every other byte must match.
bool EditedOwnByte(int i) noexcept {
    if(i>=kCooldownOffset&&i<kCooldownOffset+8)return true;
    for(int o:kSkillTextOffsets)if(i>=o&&i<o+4)return true;
    for(int o:kUltimateTextOffsets)if(i>=o&&i<o+4)return true;
    for(int o:kPassiveTextOffsets)if(i>=o&&i<o+4)return true;
    return false;
}
bool SaneOwnHeroRow(const uint8_t* row) noexcept {
    for(int i=0;i<static_cast<int>(sizeof kTarnishedHeroRow);++i)if(!EditedOwnByte(i)&&row[i]!=kTarnishedHeroRow[i])return false;
    return true;
}
std::atomic<uint32_t> ownRowWrites{0};
void ApplyOwnRows() noexcept {
    const int skill=skillHero.load(),ultimate=ultimateHero.load(),passive=PassiveHero();
    // None: the Tarnished's own row values (as shipped) for that part.
    float cooldown;int32_t usage;
    if(IsHero(skill)){cooldown=kHeroCooldown[skill-1];usage=kHeroUsage[skill-1];}
    else{std::memcpy(&cooldown,kTarnishedHeroRow+kCooldownOffset,4);std::memcpy(&usage,kTarnishedHeroRow+kUsageOffset,4);}
    // None: title "None" and a description (CL_MenuText 900000120..123, added to menu_dlc01) and icon 0, so the HUD shows no hero's art.
    // HeroParam order: skill/ult = title, icon, summary, description; passive = name, description, icon, long description, short name.
    int32_t skillText[4],ultimateText[4],passiveText[5];
    const int32_t noneSkill[4]={kNoneTitleText,0,kNoneSkillText,kNoneSkillText},noneUltimate[4]={kNoneTitleText,0,kNoneUltimateText,kNoneUltimateText};
    const int32_t nonePassive[5]={kNoneTitleText,kNonePassiveText,0,kNonePassiveText,kNoneTitleText};
    for(int k=0;k<4;++k){
        skillText[k]=IsHero(skill)?kHeroSkillText[skill-1][k]:noneSkill[k];
        ultimateText[k]=IsHero(ultimate)?kHeroUltimateText[ultimate-1][k]:noneUltimate[k];
    }
    for(int k=0;k<5;++k){if(IsHero(passive))std::memcpy(&passiveText[k],kAllHeroRows[passive-1]+kPassiveTextOffsets[k],4);else passiveText[k]=nonePassive[k];}    for(int t=0,count=ownHeroCount.load();t<count;++t){
        auto& target=ownHeroTargets[t];if(!target.address)continue;
        __try {
            auto* row=reinterpret_cast<uint8_t*>(target.address);
            if(!SaneOwnHeroRow(row)){target.address=0;continue;}
            bool same=std::memcmp(row+kCooldownOffset,&cooldown,4)==0&&std::memcmp(row+kUsageOffset,&usage,4)==0;
            for(int k=0;same&&k<4;++k)same=std::memcmp(row+kSkillTextOffsets[k],&skillText[k],4)==0&&std::memcmp(row+kUltimateTextOffsets[k],&ultimateText[k],4)==0;
            for(int k=0;same&&k<5;++k)same=std::memcmp(row+kPassiveTextOffsets[k],&passiveText[k],4)==0;            if(same)continue;
            DWORD old=0;VirtualProtect(row,sizeof kTarnishedHeroRow,PAGE_READWRITE,&old);
            std::memcpy(row+kCooldownOffset,&cooldown,4);std::memcpy(row+kUsageOffset,&usage,4);
            for(int k=0;k<4;++k){std::memcpy(row+kSkillTextOffsets[k],&skillText[k],4);std::memcpy(row+kUltimateTextOffsets[k],&ultimateText[k],4);}
            for(int k=0;k<5;++k)std::memcpy(row+kPassiveTextOffsets[k],&passiveText[k],4);            DWORD ignored=0;VirtualProtect(row,sizeof kTarnishedHeroRow,old,&ignored);
            ownRowWrites.fetch_add(1);
        }__except(EXCEPTION_EXECUTE_HANDLER){target.address=0;}
    }
}
// The animation script's skill and ultimate hero numbers (see kScriptHead). A located copy whose header or neighbouring values no longer look right is dropped.
void ApplyScript() noexcept {
    const int skill=skillHero.load(),ultimate=ultimateHero.load();
    int passiveCopies=0;
    for(int t=0,count=scriptCount.load();t<count;++t){
        auto& target=scriptTargets[t];if(!target.address)continue;
        __try {
            auto* base=reinterpret_cast<uint8_t*>(target.address);
            int32_t baseTag,skillTag;std::memcpy(&baseTag,base+40,4);std::memcpy(&skillTag,base+56,4);
            float idNow,heroNow;std::memcpy(&idNow,base+kScriptIdOffset,4);std::memcpy(&heroNow,base+kScriptHeroOffset,4);
            const float heroValue=static_cast<float>(scriptHero.load());
            float baseHero,skillNow,ultimateNow;std::memcpy(&baseHero,base+32,4);std::memcpy(&skillNow,base+kScriptSkillOffset,4);std::memcpy(&ultimateNow,base+kScriptUltimateOffset,4);
            const bool sane=std::memcmp(base,kScriptHead,sizeof kScriptHead)==0&&baseTag==3&&skillTag==3&&idNow==371.0f&&heroNow>=1.0f&&heroNow<=11.0f&&baseHero>=1.0f&&baseHero<=10.0f&&
                skillNow>=1.0f&&skillNow<=11.0f&&ultimateNow>=1.0f&&ultimateNow<=11.0f;
            if(!sane){target.address=0;continue;}
            // None (0): skill and ultimate lookups answer the Tarnished's own id 11, which matches no hero's branch (build 187 answered the base
            // hero, Wylder, and the buttons played Claw Shot / Onslaught Stake without effect); the passive lookups (guard, dodge, stamina)
            // answer the script's base hero, the neutral behaviour.
            const float skillValue=static_cast<float>(IsHero(skill)?skill:11),ultimateValue=static_cast<float>(IsHero(ultimate)?ultimate:11);
            // (the VM tags the last constant 4, not 3 like the others: build 155 dump "45680000 0 3 0 | 3f800000 0 4 0"; only the id's tag is checked)
            float passiveId,passiveNow;int32_t passiveIdTag;
            std::memcpy(&passiveId,base+kScriptPassiveIdOffset,4);std::memcpy(&passiveIdTag,base+kScriptPassiveIdOffset+8,4);std::memcpy(&passiveNow,base+kScriptPassiveOffset,4);
            const bool hasPassive=passiveId==3712.0f&&passiveIdTag==3&&passiveNow>=1.0f&&passiveNow<=10.0f;
            const float passiveValue=static_cast<float>(IsHero(PassiveHero())?PassiveHero():static_cast<int>(baseHero));
            if(hasPassive){++passiveCopies;scriptPassiveValue.store(static_cast<int>(passiveNow));}
            if(t==0){int n=0;for(int w=16;w<32;++w){uint32_t v;std::memcpy(&v,base+w*4,4);n+=std::snprintf(scriptDump+n,sizeof scriptDump-n,"%08x ",v);}}
            if(skillNow==skillValue&&ultimateNow==ultimateValue&&heroNow==heroValue&&(!hasPassive||passiveNow==passiveValue))continue;
            std::memcpy(base+kScriptHeroOffset,&heroValue,4);
            std::memcpy(base+kScriptSkillOffset,&skillValue,4);std::memcpy(base+kScriptUltimateOffset,&ultimateValue,4);
            if(hasPassive)std::memcpy(base+kScriptPassiveOffset,&passiveValue,4);
        }__except(EXCEPTION_EXECUTE_HANDLER){target.address=0;}
    }
    scriptPassiveCopies.store(passiveCopies);
}
// chr_hero11.dll answers the engine's hero checks for the Tarnished (its hero view); it needs the chosen skill, ultimate and passive heroes.
void PublishHeroes(int skill,int ultimate,int passive) noexcept {
    using SetLoadout=void(*)(int,int,int);
    static SetLoadout set=nullptr;
    static int lastSkill=-1,lastUltimate=-1,lastPassive=-1;
    if(!set){HMODULE module=GetModuleHandleW(L"chr_hero11.dll");if(!module)return;set=reinterpret_cast<SetLoadout>(GetProcAddress(module,"ChrHero11SetLoadout"));if(!set)return;}
    if(skill==lastSkill&&ultimate==lastUltimate&&passive==lastPassive)return;
    set(skill,ultimate,passive);lastSkill=skill;lastUltimate=ultimate;lastPassive=passive;
}
}  // namespace

// The game can reload its data tables (for example after the Tarnished's look is edited). Once a second, check that the patched rows
// still hold the wanted values; reverted rows are patched again and, if no located row is still a pristine/patched copy, the process
// is scanned again.
void Verify() noexcept {
    if(scanState.load()!=2)return;
    int alive=0;bool reverted=false;
    const int count=targetCount.load();
    for(int t=0;t<count;++t){
        auto& target=targets[t];if(!target.address)continue;
        __try {
            const auto* row=reinterpret_cast<const uint8_t*>(target.address);
            const bool sane=SanePreset(row);
            if(!sane){target.address=0;continue;}
            ++alive;
            int right,left;std::memcpy(&right,row+4,4);std::memcpy(&left,row+12,4);
            if(state.desiredRight!=-2&&right!=state.desiredRight)reverted=true;
            if(state.desiredLeft!=-2&&left!=state.desiredLeft)reverted=true;
            int32_t skillItem,ultimateItem,extraItem,nowSkill,nowUltimate,nowExtra;HelperItems(skillItem,ultimateItem,extraItem);
            std::memcpy(&nowSkill,row+kHelperSkillOffset,4);std::memcpy(&nowUltimate,row+kHelperUltimateOffset,4);std::memcpy(&nowExtra,row+kHelperExtraOffset,4);
            int32_t nowSpawn;std::memcpy(&nowSpawn,row+kSpawnEffectOffset,4);
            if(nowSkill!=skillItem||nowUltimate!=ultimateItem||nowExtra!=extraItem||nowSpawn!=WantedSpawnEffect())reverted=true;
        }__except(EXCEPTION_EXECUTE_HANDLER){target.address=0;}
    }
    const int carriers=carrierCount.load();
    int carrierAlive=0;
    for(int t=0;t<carriers;++t){
        auto& target=carrierTargets[t];if(!target.address)continue;
        __try {
            const auto* row=reinterpret_cast<const uint8_t*>(target.address);
            const bool sane=std::memcmp(row,kCarrierRow,48)==0&&std::memcmp(row+52,kCarrierRow+52,364)==0;
            if(!sane){target.address=0;continue;}
            ++carrierAlive;
            int effect;std::memcpy(&effect,row+48,4);
            if(state.desiredDormant!=-2&&effect!=state.desiredDormant)reverted=true;
        }__except(EXCEPTION_EXECUTE_HANDLER){target.address=0;}
    }
    if(alive==0&&carrierAlive==0){targetCount.store(0);carrierCount.store(0);for(auto& c:allHeroCount)c.store(0);ownHeroCount.store(0);armsCount.store(0);scriptCount.store(0);scanState.store(0);++state.rescans;state.applied=false;}
    else if(reverted&&state.patches>0){state.applied=false;++state.repatches;}
}

// Puts the hero byte back to the Tarnished's own id whenever the player has stopped updating (menus, loading, native heroes).
void Restore() noexcept {
    const int count=targetCount.load();
    for(int t=0;t<count;++t){
        auto& target=targets[t];if(!target.address)continue;
        __try {
            auto* row=reinterpret_cast<uint8_t*>(target.address);
            if(!SanePreset(row)||row[kHeroByte]==kPresetRow[kHeroByte])continue;
            DWORD old=0;VirtualProtect(row+kHeroByte,1,PAGE_READWRITE,&old);
            row[kHeroByte]=kPresetRow[kHeroByte];
            DWORD ignored=0;VirtualProtect(row+kHeroByte,1,old,&ignored);
        }__except(EXCEPTION_EXECUTE_HANDLER){}
    }
    heroFlipped.store(false);
}

// ---- Relic Rites ------------------------------------------------------------------------------------------------------------------
// The Relic Rites dialog (CS::AntiqueEquipDialog) reads the hero type from the preset row (byte 0xDE) and calls an empty callback for type 11,
// which stops the game (std::function with no target -> 0xdead). While the dialog is alive the preset's hero byte is set to the chosen skill
// hero; it goes back to 11 once the dialog has not run for a moment. The dialog is detected by redirecting the entries of its virtual table
// (found through its RTTI name) to small stubs that note the time and continue to the original function.
std::atomic<uint64_t> relicTick{0};
std::atomic<bool> relicFlipped{false};
std::atomic<int> relicHooks{-1};
std::atomic<uint32_t> relicCalls{0};
std::atomic<int> relicFlipTargets{-1};
std::atomic<bool> hubFlip{false};
// Hero 11 everywhere (build 141 on): the preset keeps the Tarnished's own hero type; the relic dialog / hub flips are kept switchable for comparison.
constexpr bool kHubPresetFlip=false,kRelicDialogFlip=false;
void SetPresetHeroByte(uint8_t value) noexcept {
    for(int t=0,count=targetCount.load();t<count;++t){
        auto& target=targets[t];if(!target.address)continue;
        __try {
            auto* row=reinterpret_cast<uint8_t*>(target.address);
            if(!SanePreset(row)||row[kHeroByte]==value)continue;
            DWORD old=0;VirtualProtect(row+kHeroByte,1,PAGE_READWRITE,&old);
            row[kHeroByte]=value;
            DWORD ignored=0;VirtualProtect(row+kHeroByte,1,old,&ignored);
        }__except(EXCEPTION_EXECUTE_HANDLER){}
    }
}
// Called from the stubs (game thread, inside the dialog's own calls). Keep it tiny: no floating point, no allocation.
extern "C" void RelicDialogTouched() noexcept {
    relicTick.store(GetTickCount64(),std::memory_order_relaxed);
    relicCalls.fetch_add(1,std::memory_order_relaxed);
    if constexpr(kRelicDialogFlip)if(!relicFlipped.load(std::memory_order_relaxed)){
        relicFlipTargets.store(targetCount.load(),std::memory_order_relaxed);
        SetPresetHeroByte(static_cast<uint8_t>(skillHero.load()));
        relicFlipped.store(true,std::memory_order_relaxed);
    }
}
uintptr_t FindBytes(uintptr_t begin,uintptr_t end,const void* needle,size_t length) noexcept {
    __try {
        for(uintptr_t p=begin;p+length<=end;++p)if(std::memcmp(reinterpret_cast<const void*>(p),needle,length)==0)return p;
    }__except(EXCEPTION_EXECUTE_HANDLER){}
    return 0;
}
// Finds the virtual table of a class from its RTTI name: type descriptor -> complete object locator (offset 0) -> table.
uintptr_t FindVtable(uintptr_t base,const char* name) noexcept {
    const auto dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto nt=reinterpret_cast<const IMAGE_NT_HEADERS*>(base+dos->e_lfanew);
    const uintptr_t end=base+nt->OptionalHeader.SizeOfImage;
    const uintptr_t text=FindBytes(base,end,name,std::strlen(name)+1);if(!text)return 0;
    const uint32_t descriptorRva=static_cast<uint32_t>(text-0x10-base);
    __try {
        for(uintptr_t p=base;p+24<=end;p+=4){
            const auto* col=reinterpret_cast<const uint32_t*>(p);
            if(col[0]!=1||col[1]!=0||col[3]!=descriptorRva||col[5]!=static_cast<uint32_t>(p-base))continue;
            for(uintptr_t q=base;q+8<=end;q+=8)if(*reinterpret_cast<const uintptr_t*>(q)==p)return q+8;
        }
    }__except(EXCEPTION_EXECUTE_HANDLER){}
    return 0;
}
// Stub: preserves the argument registers (integer and the first four vector ones), calls RelicDialogTouched, then jumps to the original.
uint8_t* MakeStub(uintptr_t original) noexcept {
    auto* code=static_cast<uint8_t*>(VirtualAlloc(nullptr,128,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));if(!code)return nullptr;
    size_t n=0;auto put=[&](std::initializer_list<uint8_t> bytes){for(auto b:bytes)code[n++]=b;};
    auto put64=[&](uint64_t v){std::memcpy(code+n,&v,8);n+=8;};
    put({0x51,0x52,0x41,0x50,0x41,0x51});                       // push rcx, rdx, r8, r9
    put({0x48,0x83,0xEC,0x68});                                 // sub rsp, 0x68 (0x20 shadow + 4 xmm + alignment)
    put({0x0F,0x11,0x44,0x24,0x20,0x0F,0x11,0x4C,0x24,0x30,0x0F,0x11,0x54,0x24,0x40,0x0F,0x11,0x5C,0x24,0x50});  // movups [rsp+20..50], xmm0..3
    put({0x48,0xB8});put64(reinterpret_cast<uint64_t>(&RelicDialogTouched));  // mov rax, handler
    put({0xFF,0xD0});                                           // call rax
    put({0x0F,0x10,0x44,0x24,0x20,0x0F,0x10,0x4C,0x24,0x30,0x0F,0x10,0x54,0x24,0x40,0x0F,0x10,0x5C,0x24,0x50});  // movups xmm0..3, [rsp+20..50]
    put({0x48,0x83,0xC4,0x68});                                 // add rsp, 0x68
    put({0x41,0x59,0x41,0x58,0x5A,0x59});                       // pop r9, r8, rdx, rcx
    put({0x48,0xB8});put64(original);                           // mov rax, original
    put({0xFF,0xE0});                                           // jmp rax
    DWORD old=0;if(!VirtualProtect(code,128,PAGE_EXECUTE_READ,&old)){VirtualFree(code,0,MEM_RELEASE);return nullptr;}
    FlushInstructionCache(GetCurrentProcess(),code,n);
    return code;
}
void InstallRelicHook(uintptr_t base) noexcept {
    const uintptr_t table=FindVtable(base,".?AVAntiqueEquipDialog@CS@@");if(!table){relicHooks.store(-2);return;}
    const auto dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto nt=reinterpret_cast<const IMAGE_NT_HEADERS*>(base+dos->e_lfanew);
    const uintptr_t end=base+nt->OptionalHeader.SizeOfImage;
    int hooked=0;
    for(int slot=0;slot<64;++slot){
        auto* entry=reinterpret_cast<uintptr_t*>(table+slot*8);
        const uintptr_t original=*entry;
        if(original<base||original>=end)break;
        auto* stub=MakeStub(original);if(!stub)break;
        DWORD old=0;if(!VirtualProtect(entry,8,PAGE_READWRITE,&old))break;
        *entry=reinterpret_cast<uintptr_t>(stub);
        DWORD ignored=0;VirtualProtect(entry,8,old,&ignored);
        ++hooked;
    }
    relicHooks.store(hooked);
}
// Watchdog: once the dialog has been quiet for a moment, the preset goes back to the Tarnished's own hero type.
void RelicWatch() noexcept {
    for(;;){
        Sleep(200);
        if(relicFlipped.load()&&GetTickCount64()-lastTick.load()>1000&&GetTickCount64()-relicTick.load()>1000){SetPresetHeroByte(kPresetRow[kHeroByte]);relicFlipped.store(false);hubFlip.store(false);}
    }
}

// ---- Relic permission (build 194) ---------------------------------------------------------------------------------------------------
// 0xe6e750(AttachEffectParam row handle, hero type) answers whether a relic effect may act for a hero: bit (hero - 1) of the row's allow
// bits (row byte 0x25 bits 0..7 = heroes 1..8, byte 0x26 bits 0..1 = heroes 9..10), 1 for any other type (so 11 would pass everything).
// In the world the engine sees the Tarnished as his skill hero, so the armament relics (compatibilityId 300 "changes compatible armament's
// skill / sorcery / incantation", 200 "starting armament deals X") only acted when that hero was allowed: Flaming Strike yes (Wylder),
// sorceries never (Recluse only), incantations never (Revenant only). Replacement: the same answer, except that while the Tarnished is the
// player, groups 200 and 300 pass (his starting armament / catalyst copies decide, like for the
// nightfarers). The hero-specific groups (900, -1) keep the old answer (parked by the user).
std::atomic<bool> tarnishedActive{false};
std::atomic<int> relicPermission{-1};   // -1 not tried, 0 installing, 1 installed, -2 bytes differ, -3 protect failed
std::atomic<uint32_t> relicGranted{0};
std::atomic<int32_t> lastGranted{0},lastAsked{0},lastAskedInfo{0};   // info = hero*10 + 1 (row allows) + 2 (granted by us)
constexpr uintptr_t kRelicAllowRva=0xe6e750;
constexpr uint8_t kRelicAllowHead[16]={0x4c,0x8b,0x09,0x41,0xb0,0x01,0x4d,0x85,0xc9,0x0f,0x84,0xc4,0x00,0x00,0x00,0x0f};
extern "C" uint64_t RelicAllowed(const uint8_t* const* handle,uint64_t heroArg) noexcept {
    const uint8_t hero=static_cast<uint8_t>(heroArg);
    const uint8_t* row=handle?*handle:nullptr;
    if(!row||hero<1||hero>10)return 1;
    const bool allowed=(row[0x25+(hero-1)/8]>>((hero-1)%8)&1)!=0;
    int32_t group;std::memcpy(&group,row+0x18,4);
    if(group!=200&&group!=300)return allowed;
    int32_t effect;std::memcpy(&effect,row+0xc,4);
    // Build 196: any hero type while the Tarnished is the player (195 required the current engine hero, which may still be 11 while the
    // expedition loads and the relic effects are applied).
    const bool grant=!allowed&&tarnishedActive.load(std::memory_order_relaxed);
    lastAsked.store(effect,std::memory_order_relaxed);
    lastAskedInfo.store(hero*10+(allowed?1:0)+(grant?2:0),std::memory_order_relaxed);
    if(!grant)return allowed;
    relicGranted.fetch_add(1,std::memory_order_relaxed);
    lastGranted.store(effect,std::memory_order_relaxed);
    return 1;
}
// Diagnostic (build 195): the relic SpEffects in force on the player (stateInfo 2101..2130, e.g. 2105 skill change, 2128 sorcery/incantation
// change) as "id:stateInfo", and the player's weapon ids in the six hand slots. PlayerIns +0x190 -> modules, +8 -> SpEffect list head;
// node: +0 SpEffectParam row, +8 id, +0x38 next (0x673f40 walks the same list).
char relicEffects[256]="none";
void ObserveRelicEffects(uintptr_t actor,uintptr_t equipment) noexcept {
    static unsigned n=0;if(++n%60)return;
    char text[256];int len=std::snprintf(text,sizeof text,"fx");
    __try {
        const auto modules=*reinterpret_cast<const uintptr_t*>(actor+0x190);
        uintptr_t node=modules?*reinterpret_cast<const uintptr_t*>(modules+8):0;
        for(int k=0;node&&k<256&&len<200;++k){
            const auto row=*reinterpret_cast<const uintptr_t*>(node);
            if(row){const uint16_t info=*reinterpret_cast<const uint16_t*>(row+0x156);
                if(info>=2101&&info<=2130)len+=std::snprintf(text+len,sizeof text-len," %d:%u",*reinterpret_cast<const int32_t*>(node+8),info);}
            node=*reinterpret_cast<const uintptr_t*>(node+0x38);
        }
    }__except(EXCEPTION_EXECUTE_HANDLER){len+=std::snprintf(text+len,sizeof text-len," fault");}
    __try {
        len+=std::snprintf(text+len,sizeof text-len," wep");
        for(int s=0;s<6&&equipment;++s)len+=std::snprintf(text+len,sizeof text-len," %d",*reinterpret_cast<const int32_t*>(equipment+0x9c+4*s));
    }__except(EXCEPTION_EXECUTE_HANDLER){len+=std::snprintf(text+len,sizeof text-len," fault");}
    std::snprintf(relicEffects,sizeof relicEffects,"%s",text);
}
void SetTarnishedActive(bool active) noexcept { tarnishedActive.store(active,std::memory_order_relaxed); }

// ---- Deep of Night offline (build 198) ----------------------------------------------------------------------------------------------
// The expedition menu refuses mode 100 (Deep of Night, NightBossMenuParam row 100) when 0x6aeae0 ("online", [global]+0xb40) is false:
// 0x9e88a3 greys the entry, 0x9efd91 marks it, 0x9ec571 / 0x9ed255 / 0x9eeda7 show CL_Dialogues 506024 "Cannot set off on expedition to the
// Deep of Night in offline mode". Each is "test al,al; jne <allowed path>"; the jumps are made unconditional (short jne 75 -> jmp EB; near
// jne 0F 85 rel32 -> nop + jmp E9 rel32, same target). The game already runs Deep of Night offline after a disconnect (CL_System_Message
// 4204: "Switching to offline mode ... will not affect rating"). Multiplayer refusal (506023, 0x9eee9d) untouched. Bytes verified first.
std::atomic<int> offlineModes{-1};   // -1 not tried, else number of gates opened (5 = all), -2 bytes differ
void InstallOfflineModes(uintptr_t base) noexcept {
    struct Gate {uintptr_t rva;uint8_t expect[6];int length;};
    static const Gate gates[]={
        {0x9e88a3,{0x75,0x26},2},{0x9efd91,{0x75,0x0a},2},
        {0x9ec571,{0x0f,0x85,0xf9,0x00,0x00,0x00},6},{0x9ed255,{0x0f,0x85,0xbb,0x00,0x00,0x00},6},{0x9eeda7,{0x0f,0x85,0xbf,0x00,0x00,0x00},6}};
    for(const auto& g:gates){
        const auto* at=reinterpret_cast<const uint8_t*>(base+g.rva);
        if(at[-2]!=0x84||at[-1]!=0xc0||std::memcmp(at,g.expect,g.length)!=0){offlineModes.store(-2);return;}   // test al,al; jne
    }
    int opened=0;
    for(const auto& g:gates){
        auto* at=reinterpret_cast<uint8_t*>(base+g.rva);
        DWORD old=0;if(!VirtualProtect(at,g.length,PAGE_EXECUTE_READWRITE,&old))continue;
        if(g.length==2)at[0]=0xEB;else{at[0]=0x90;at[1]=0xE9;}
        DWORD ignored=0;VirtualProtect(at,g.length,old,&ignored);
        FlushInstructionCache(GetCurrentProcess(),at,g.length);
        ++opened;
    }
    offlineModes.store(opened);
}
// ---- Everdark toggle (build 200) ----------------------------------------------------------------------------------------------------
// The expedition target lives in the session object [nightreign+0x3c078d0]: +0xdf Nightlord index (NightBossMenuParam row 0..9, 100 = Deep of
// Night), +0xe0 "Everdark" (row = index + 10, 0xe7d910). When an expedition starts (0xb54c15 / 0xb581ae / 0xb5c54b) the game copies both
// from its session settings through two one-line setters; online, a server-revealed Everdark Sovereign arrives with +0xe0 = 1. Offline no
// Everdark is ever listed, so the setter 0x202180 ("mov rax,[session]; mov [rax+0xe0],cl; ret", 14 bytes) is replaced: while the garb menu's
// "Everdark Sovereigns (offline)" flag is on and the chosen Nightlord has an Everdark row (indices 0..6 and 8: rows 10..16, 18), the target
// becomes its Everdark version. Everything else (flag off, Deep of Night, index 7/9) stores the game's own value.
constexpr uintptr_t kSetEverdarkRva=0x202180,kSessionRva=0x3c078d0;
constexpr uint32_t kEverdarkFlag=10008440;
constexpr uint8_t kSetEverdarkHead[14]={0x48,0x8b,0x05,0x49,0x57,0xa0,0x03,0x88,0x88,0xe0,0x00,0x00,0x00,0xc3};
std::atomic<uintptr_t> everdarkBase{0};
std::atomic<int> everdarkHook{-1};   // 1 installed, -2 bytes differ, -3 protect failed
std::atomic<int32_t> everdarkLast{-1};   // last target set: index*10 + stored everdark byte (+5 when we made it Everdark)
extern "C" void SetEverdarkTarget(uint64_t value) noexcept {
    const uintptr_t base=everdarkBase.load(std::memory_order_relaxed);
    __try {
        const auto session=*reinterpret_cast<const uintptr_t*>(base+kSessionRva);
        if(!session)return;
        uint8_t everdark=static_cast<uint8_t>(value);
        const uint8_t boss=*reinterpret_cast<const uint8_t*>(session+0xdf);
        bool ours=false;
        if(!everdark&&(boss<=6||boss==8)){bool ok=true;if(flags::Read(base,kEverdarkFlag,ok)&&ok){everdark=1;ours=true;}}
        *reinterpret_cast<uint8_t*>(session+0xe0)=everdark;
        everdarkLast.store(boss*10+everdark+(ours?5:0),std::memory_order_relaxed);
    }__except(EXCEPTION_EXECUTE_HANDLER){}
}
void InstallEverdarkToggle(uintptr_t base) noexcept {
    auto* site=reinterpret_cast<uint8_t*>(base+kSetEverdarkRva);
    if(std::memcmp(site,kSetEverdarkHead,sizeof kSetEverdarkHead)!=0){everdarkHook.store(-2);return;}
    everdarkBase.store(base);
    uint8_t jump[14]={0xFF,0x25,0,0,0,0};
    const uint64_t target=reinterpret_cast<uint64_t>(&SetEverdarkTarget);std::memcpy(jump+6,&target,8);
    DWORD old=0;if(!VirtualProtect(site,sizeof jump,PAGE_EXECUTE_READWRITE,&old)){everdarkHook.store(-3);return;}
    std::memcpy(site,jump,sizeof jump);
    DWORD ignored=0;VirtualProtect(site,sizeof jump,old,&ignored);
    FlushInstructionCache(GetCurrentProcess(),site,sizeof jump);
    everdarkHook.store(1);
}
// ---- Expedition enemy scaling (build 203) -------------------------------------------------------------------------------------------
// Enemies get their multiplayer buffs in 0x3db250: MultiPlayCorrectionParam row (NpcParam -> chr+0x1d8 lookup) column chosen by the session's
// player count 0x519660(manager): 2 -> client1SpEffectId (+4), 3 -> client2 (+8), 4 -> client3 (+0xc), otherwise the buff is removed (count
// kept at chr+0x238); 0x3d2d3d asks again for override type 2 rows. Found with the guard-page watch (build 202: 628 table reads, all from
// 0x3d2cf7 / 0x3db276). Only these two calls are redirected (through a trampoline near the image), so revives, solo bonuses, HUD and the
// rest keep the real count. Solo with the expedition table's "Enemy scaling: 2 / 3 players" flag on, they answer 2 or 3.
constexpr uintptr_t kPlayerCountRva=0x519660;
constexpr uintptr_t kScaleCallRvas[2]={0x3db2b9,0x3d2d3d};
constexpr uint32_t kScale2Flag=10008441,kScale3Flag=10008442;
std::atomic<int> scaleHook{-1};   // number of calls redirected (2 = all), -2 bytes differ, -3 no trampoline
std::atomic<int> scaleLast{-1};   // last answer given (real*10 + answer)
extern "C" int ScaledPlayerCount(void* manager) noexcept {
    const uintptr_t base=everdarkBase.load(std::memory_order_relaxed);
    const int real=reinterpret_cast<int(*)(void*)>(base+kPlayerCountRva)(manager);
    int answer=real;
    if(real<=1){
        bool ok3=true,ok2=true;
        if(flags::Read(base,kScale3Flag,ok3)&&ok3)answer=3;
        else if(flags::Read(base,kScale2Flag,ok2)&&ok2)answer=2;
    }
    scaleLast.store(real*10+answer,std::memory_order_relaxed);
    return answer;
}
// Call-site redirection: every listed "call rel32" must target `expected`; each is pointed at a trampoline (allocated within +-2 GB of the
// image: jmp [rip+0] ; handler). Returns the number of sites redirected, -2 when a site's bytes differ, -3 when no trampoline could be placed.
int RedirectCalls(uintptr_t base,const uintptr_t* sites,int count,uintptr_t expected,const void* handler) noexcept {
    for(int i=0;i<count;++i){
        const auto* at=reinterpret_cast<const uint8_t*>(base+sites[i]);
        int32_t rel;std::memcpy(&rel,at+1,4);
        if(at[0]!=0xE8||sites[i]+5+rel!=expected)return -2;
    }
    uint8_t* tramp=nullptr;
    for(uintptr_t probe=(base-0x10000)&~static_cast<uintptr_t>(0xffff);probe>base-0x70000000&&!tramp;probe-=0x10000)
        tramp=static_cast<uint8_t*>(VirtualAlloc(reinterpret_cast<void*>(probe),0x1000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    if(!tramp)return -3;
    uint8_t jump[14]={0xFF,0x25,0,0,0,0};
    const uint64_t target=reinterpret_cast<uint64_t>(handler);std::memcpy(jump+6,&target,8);
    std::memcpy(tramp,jump,sizeof jump);
    DWORD old=0;VirtualProtect(tramp,0x1000,PAGE_EXECUTE_READ,&old);
    FlushInstructionCache(GetCurrentProcess(),tramp,sizeof jump);
    int done=0;
    for(int i=0;i<count;++i){
        auto* at=reinterpret_cast<uint8_t*>(base+sites[i]);
        const int32_t rel=static_cast<int32_t>(reinterpret_cast<intptr_t>(tramp)-static_cast<intptr_t>(base+sites[i]+5));
        DWORD prot=0;if(!VirtualProtect(at,5,PAGE_EXECUTE_READWRITE,&prot))continue;
        std::memcpy(at+1,&rel,4);
        DWORD ignored=0;VirtualProtect(at,5,prot,&ignored);
        FlushInstructionCache(GetCurrentProcess(),at,5);
        ++done;
    }
    return done;
}
void InstallScaling(uintptr_t base) noexcept {
    scaleHook.store(RedirectCalls(base,kScaleCallRvas,2,kPlayerCountRva,reinterpret_cast<const void*>(&ScaledPlayerCount)));
}

// ---- Hero sound banks (build 204) ---------------------------------------------------------------------------------------------------
// Each player's sound object loads the bank "hero%02d" of its hero byte (+0x130): 0x4a7b55 calls 0xeedd40(sound manager, hero) when the
// character is set up, 0x4a7d4e / 0x4a812b call 0xeee870(manager, hero) to unload it. For the Tarnished the byte is 11 -> "hero11" does not
// exist, so the skill / ultimate sounds of whatever hero he carries never load in expeditions (the Roundtable's training area has its own
// banks, which is why they play there). These three calls are redirected: hero 11 loads / unloads all ten heroes' banks instead (user:
// "why not let the Tarnished load all sounds"); any other hero goes straight to the game's function.
constexpr uintptr_t kLoadHeroBankRva=0xeedd40,kUnloadHeroBankRva=0xeee870;
constexpr uintptr_t kLoadBankSites[1]={0x4a7b55},kUnloadBankSites[2]={0x4a7d4e,0x4a812b};
std::atomic<int> bankHook{-1},bankUnhook{-1};
std::atomic<uint32_t> bankLoads{0},bankUnloads{0};
std::atomic<int> bankLastHero{-1};
extern "C" uint64_t LoadHeroBankHook(void* manager,uint64_t heroArg) noexcept {
    using Fn=uint64_t(*)(void*,uint64_t);
    const auto original=reinterpret_cast<Fn>(everdarkBase.load(std::memory_order_relaxed)+kLoadHeroBankRva);
    const uint8_t hero=static_cast<uint8_t>(heroArg);
    bankLastHero.store(hero,std::memory_order_relaxed);
    if(hero!=11)return original(manager,heroArg);
    uint64_t result=1;
    for(uint64_t h=1;h<=10;++h)if(!(original(manager,h)&0xff))result=0;
    bankLoads.fetch_add(1,std::memory_order_relaxed);
    return result;
}
extern "C" uint64_t UnloadHeroBankHook(void* manager,uint64_t heroArg) noexcept {
    using Fn=uint64_t(*)(void*,uint64_t);
    const auto original=reinterpret_cast<Fn>(everdarkBase.load(std::memory_order_relaxed)+kUnloadHeroBankRva);
    if(static_cast<uint8_t>(heroArg)!=11)return original(manager,heroArg);
    uint64_t result=0;
    for(uint64_t h=1;h<=10;++h)result=original(manager,h);
    bankUnloads.fetch_add(1,std::memory_order_relaxed);
    return result;
}
// Build 207: the 206 log showed the loader above is never reached (loads=0 through an expedition). The banks actually come from the sound
// manager's list builder (0xef8c40..): it collects the hero byte (player data +0xc7) of every session player into a set (0xeed260(set, hero)
// at 0xef8d5d), then loads "hero%02d" for each set member in 1..10 (loop `cmp bl,0xb`) - the Tarnished's 11 is collected and skipped. The
// insert call is redirected: hero 11 inserts heroes 1..10 instead, so every bank loads for him; other heroes are inserted unchanged.
constexpr uintptr_t kHeroSetInsertRva=0xeed260;
constexpr uintptr_t kHeroSetSites[1]={0xef8d5d};
std::atomic<int> heroSetHook{-1};
std::atomic<uint32_t> heroSetExpanded{0};
extern "C" uint64_t InsertSessionHeroHook(void* set,uint64_t heroArg) noexcept {
    using Fn=uint64_t(*)(void*,uint64_t);
    const auto original=reinterpret_cast<Fn>(everdarkBase.load(std::memory_order_relaxed)+kHeroSetInsertRva);
    const uint8_t hero=static_cast<uint8_t>(heroArg);
    bankLastHero.store(hero,std::memory_order_relaxed);
    if(hero!=11)return original(set,heroArg);
    uint64_t result=0;
    for(uint64_t h=1;h<=10;++h)result=original(set,h);
    heroSetExpanded.fetch_add(1,std::memory_order_relaxed);
    return result;
}
// Build 208: neither hooked path ran for the Tarnished (207 log: expanded=0, loads=0). Direct approach: 0xeedd40 builds "hero%02d", looks the
// bank up in the sound system (global 0x3c2a8a8, 0xf13c00) and requests it (0xf15450); it ignores its first argument. Whenever the
// Tarnished's updates resume after a gap (first world frame, after every loading screen), the game thread requests hero01..hero10 itself.
std::atomic<uint32_t> directBankRequests{0};
void RequestAllHeroBanks(uintptr_t base) noexcept {
    using Fn=uint64_t(*)(void*,uint64_t);
    const auto load=reinterpret_cast<Fn>(base+kLoadHeroBankRva);
    for(uint64_t h=1;h<=10;++h){__try{if(load(nullptr,h)&0xff)directBankRequests.fetch_add(1,std::memory_order_relaxed);}__except(EXCEPTION_EXECUTE_HANDLER){}}
}
void InstallHeroBanks(uintptr_t base) noexcept {
    bankHook.store(RedirectCalls(base,kLoadBankSites,1,kLoadHeroBankRva,reinterpret_cast<const void*>(&LoadHeroBankHook)));
    bankUnhook.store(RedirectCalls(base,kUnloadBankSites,2,kUnloadHeroBankRva,reinterpret_cast<const void*>(&UnloadHeroBankHook)));
    heroSetHook.store(RedirectCalls(base,kHeroSetSites,1,kHeroSetInsertRva,reinterpret_cast<const void*>(&InsertSessionHeroHook)));
}
void EnsureOfflineModes(uintptr_t base) noexcept {
    int expected=-1;
    if(base&&offlineModes.compare_exchange_strong(expected,0)){InstallOfflineModes(base);InstallEverdarkToggle(base);InstallScaling(base);InstallHeroBanks(base);}
}
void InstallRelicPermission(uintptr_t base) noexcept {
    auto* site=reinterpret_cast<uint8_t*>(base+kRelicAllowRva);
    if(std::memcmp(site,kRelicAllowHead,sizeof kRelicAllowHead)!=0){relicPermission.store(-2);return;}
    uint8_t jump[14]={0xFF,0x25,0,0,0,0};   // jmp [rip+0] ; absolute address (rcx, rdx pass straight through)
    const uint64_t target=reinterpret_cast<uint64_t>(&RelicAllowed);std::memcpy(jump+6,&target,8);
    DWORD old=0;if(!VirtualProtect(site,sizeof jump,PAGE_EXECUTE_READWRITE,&old)){relicPermission.store(-3);return;}
    std::memcpy(site,jump,sizeof jump);
    DWORD ignored=0;VirtualProtect(site,sizeof jump,old,&ignored);
    FlushInstructionCache(GetCurrentProcess(),site,sizeof jump);
    relicPermission.store(1);
}

// The game loads fresh copies of its data tables while a map loads (before the player is spawned). While the Tarnished is not updating (loading
// screens, other heroes), keep searching for the new copies and patch them as soon as they appear, so the spawn already sees the chosen values.
// ---- Rows through the game's parameter registry (build 211) -------------------------------------------------------------------------
// The memory search needs 6-13 s, which loses the race with the first character build (the Tarnished spawned with the data defaults:
// Club, Guardian skill, Raider ultimate). The game keeps every table in CS::SoloParamRepositoryImp: its object is found through the class's
// RTTI virtual table and a pointer to it in the image's writable sections; its table entries (Elden Ring layout: repository +0x88 + i*0x48 ->
// ParamResCap, whose param file sits behind +0x80 / +0x80) are followed and a file is accepted only when it holds the wanted row id with
// bytes that pass the same sanity checks as the search (preset 51000, HeroParam 1..11, the two EquipParamProtector carriers). Param file:
// row count u16 at +0x0a, row entries from +0x40 (0x18 bytes: id, padding, 64-bit data offset, 64-bit name offset), ids ascending.
std::atomic<uintptr_t> repoObject{0};
std::atomic<int> repoState{0};   // 0 not found yet, 1 rows located, -1 no virtual table
std::atomic<uint32_t> repoTries{0},repoFiles{0};
uintptr_t RowIn(uintptr_t file,int32_t id) noexcept {
    __try {
        if(!file||(file&7))return 0;
        const uint16_t count=*reinterpret_cast<const uint16_t*>(file+0x0a);
        if(count==0||count>30000)return 0;
        int lo=0,hi=count-1;
        while(lo<=hi){
            const int mid=(lo+hi)/2;
            const auto* entry=reinterpret_cast<const uint8_t*>(file+0x40+static_cast<uintptr_t>(mid)*0x18);
            const int32_t rowId=*reinterpret_cast<const int32_t*>(entry);
            if(rowId==id){const uint64_t offset=*reinterpret_cast<const uint64_t*>(entry+8);return offset>0x40&&offset<0x4000000?file+offset:0;}
            if(rowId<id)lo=mid+1;else hi=mid-1;
        }
    }__except(EXCEPTION_EXECUTE_HANDLER){}
    return 0;
}
uintptr_t ReadPointer(uintptr_t at) noexcept { __try{const uintptr_t p=*reinterpret_cast<const uintptr_t*>(at);return p>0x10000&&p<0x7fffffffffffull&&!(p&7)?p:0;}__except(EXCEPTION_EXECUTE_HANDLER){return 0;} }
uintptr_t FindRepositoryObject(uintptr_t base) noexcept {
    static uintptr_t table=0;   // the RTTI search reads the whole image: once
    if(!table)table=FindVtable(base,".?AVSoloParamRepositoryImp@CS@@");
    if(!table){repoState.store(-1);return 0;}
    const auto dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto nt=reinterpret_cast<const IMAGE_NT_HEADERS*>(base+dos->e_lfanew);
    const auto* section=IMAGE_FIRST_SECTION(nt);
    for(unsigned s=0;s<nt->FileHeader.NumberOfSections;++s,++section){
        if(!(section->Characteristics&IMAGE_SCN_MEM_WRITE))continue;
        const uintptr_t first=base+section->VirtualAddress,last=first+section->Misc.VirtualSize;
        for(uintptr_t q=first;q+8<=last;q+=8){
            const uintptr_t object=ReadPointer(q);
            if(object&&object!=table&&ReadPointer(object)==table)return object;
        }
    }
    return 0;
}
void LocateRowsThroughRepository(uintptr_t base) noexcept {
    ++repoTries;
    uintptr_t repo=repoObject.load();
    if(!repo){repo=FindRepositoryObject(base);if(!repo)return;repoObject.store(repo);}
    scan::Result found[kPatternCount]{};
    auto add=[&](int pattern,uintptr_t row,int kind,int hero){if(row&&found[pattern].count<scan::kMaxHits&&SaneAt(kind,hero,row))found[pattern].addresses[found[pattern].count++]=row;};
    uint32_t files=0;
    for(int i=0;i<0x400;++i){
        const uintptr_t rescap=ReadPointer(repo+0x88+static_cast<uintptr_t>(i)*0x48);if(!rescap)continue;
        const uintptr_t inner=ReadPointer(rescap+0x80);if(!inner)continue;
        const uintptr_t candidates[3]={ReadPointer(inner+0x80),inner+0x80,inner};
        for(uintptr_t file:candidates){
            if(!file)continue;
            bool any=false;
            if(const uintptr_t r=RowIn(file,51000)){add(0,r,0,0);any=true;}
            for(int hero=1;hero<=11;++hero)if(const uintptr_t r=RowIn(file,hero)){if(hero==11)add(3,r,3,0);else add(hero==1?2:5+hero-1,r,2,hero-1);any=true;}
            if(const uintptr_t r=RowIn(file,6100300)){add(1,r,1,0);any=true;}
            if(const uintptr_t r=RowIn(file,ArmsCarrierRow())){add(4,r,4,0);any=true;}
            if(any)++files;
        }
    }
    repoFiles.store(files);
    if(found[0].count==0)return;   // tables not loaded yet
    Collect(found);
    if(scanState.load()!=2)scanState.store(2);
    repoState.store(1);
}
// Until the Tarnished's first world update: every 100 ms locate the rows through the registry (cheap), read the loadout flags as soon as a save
// makes them readable (the saved loadout before that), and patch - so the character is built from the chosen set.
void RepositoryLoop(uintptr_t base) noexcept;

bool ReadChoices(uintptr_t imageBase) noexcept;
std::atomic<uintptr_t> earlyBase{0};
std::atomic<int> earlyScans{0};
constexpr int kMaxEarlyScans=40;   // ~5 minutes of back-to-back searches when another hero is played and the Tarnished never updates
void Sweeper() noexcept {
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    uint64_t lastSweep=0;
    for(;;){
        Sleep(400);
        const uint64_t now=GetTickCount64(),last=lastTick.load();
        // Before the Tarnished's first world update (build 206): full searches back to back, with the loadout read from the flags when possible.
        const bool early=last==0;
        const uint64_t idle=early?1500:now-last;
        if(scanState.load()!=2||idle>120000)continue;
        // (build 211: not while the registry loop has the rows)
        if(early){if(earlyScans.load()>=kMaxEarlyScans||repoState.load()==1)continue;const uintptr_t b=earlyBase.load();if(b)ReadChoices(b);++earlyScans;}
        // The game also creates fresh copies while playing (the animation script is reloaded with the character, tables are reloaded between
        // areas): in the world the quick sweep runs every 400 ms and patches new copies at once, the full search every 30 s as a fallback;
        // while loading the full search runs back to back.
        // Build 209: while the preset row has not been found, no quick sweep (it only searches where copies were seen before): full searches.
        if(idle<1500&&now-lastSweep<30000&&targetCount.load()>0){
            if(QuickScan()){Patch();ApplyOwnRows();ApplyScript();ApplyHeroRows(engagedStats.load());}
            continue;
        }
        Scan();
        Patch();
        ApplyOwnRows();
        ApplyScript();
        ApplyHeroRows(engagedStats.load());
        lastSweep=GetTickCount64();
        ++state.sweeps;
    }
}

// Diagnostic: finds where the player's map id lives (the Roundtable is map 10_00_00_00 = 0x0A000000) so the engine hero id can stay 11 in the hub.
// Position, Elden Ring layout (actor+0x190 modules, +0x68 physics, +0x70 position); separate so a different layout cannot hide the map values.
int AppendPosition(uintptr_t actor,char* out,size_t size) noexcept {
    __try {
        const auto modules=*reinterpret_cast<const uintptr_t*>(actor+0x190);
        const auto physics=modules?*reinterpret_cast<const uintptr_t*>(modules+0x68):0;
        if(!physics)return std::snprintf(out,size," pos=none(%llx)",static_cast<unsigned long long>(modules));
        const auto* p=reinterpret_cast<const float*>(physics+0x70);
        return std::snprintf(out,size," pos=%.1f,%.1f,%.1f",p[0],p[1],p[2]);
    }__except(EXCEPTION_EXECUTE_HANDLER){return std::snprintf(out,size," pos=fault");}
}
char mapProbe[260]="none";
void ProbeMap(uintptr_t base) noexcept {
    static unsigned n=0;
    if(++n%90)return;
    __try {
        const auto manager=*reinterpret_cast<const uintptr_t*>(base+0x3c0f0a8);if(!manager)return;
        const auto actor=*reinterpret_cast<const uintptr_t*>(manager+0x174e8);if(!actor)return;
        const auto data=*reinterpret_cast<const uintptr_t*>(actor+0x5a0);
        char text[260];int len=std::snprintf(text,sizeof text,"actor");
        for(int o:{0x38,0x3c,0x40,0x44,0xc0,0x2f4,0x2fc,0x5e0})len+=std::snprintf(text+len,sizeof text-len," %x=%08x",o,*reinterpret_cast<const uint32_t*>(actor+o));
        if(data)len+=std::snprintf(text+len,sizeof text-len," data c4=%08x",*reinterpret_cast<const uint32_t*>(data+0xc4));
        len+=AppendPosition(actor,text+len,sizeof text-len);
        std::snprintf(mapProbe,sizeof mapProbe,"%s",text);
    }__except(EXCEPTION_EXECUTE_HANDLER){}
}

// Reads the six loadout slots from the save's event flags into `state`; false while the flags cannot be read (no save loaded yet). Called by
// Tick on the game thread and, before the Tarnished's first update, by the early sweep (build 206) - never both at once (lastTick gates it).
bool ReadChoices(uintptr_t imageBase) noexcept {
    bool ok=true;
    const int right=ReadSlot(imageBase,0,ok);
    bool okLeft=true;const int left=ReadSlot(imageBase,1,okLeft);
    bool okDormant=true;const int dormant=ReadSlot(imageBase,2,okDormant);
    bool okSkill=true;const int skill=ReadSlot(imageBase,3,okSkill);
    bool okUltimate=true;const int ultimate=ReadSlot(imageBase,4,okUltimate);
    bool okPassive=true;const int passive=ReadSlot(imageBase,5,okPassive);
    if(!ok||!okLeft||!okDormant||!okSkill||!okUltimate||!okPassive)return false;
    ++state.reads;
    // A readable unchosen slot is authoritative None, even when its raw -2
    // matches the initial state. The startup sidecar may have supplied another
    // character's heroes before these flags became available.
    const int resolvedSkill=skill==-2?kDefaultSkillHero:skill;
    const int resolvedUltimate=ultimate==-2?kDefaultUltimateHero:ultimate;
    const int resolvedPassive=passive==-2?0:passive;
    if(right!=state.right||left!=state.left||dormant!=state.dormant||skill!=state.skill||ultimate!=state.ultimate||passive!=state.passive||
       skillHero.load()!=resolvedSkill||ultimateHero.load()!=resolvedUltimate||passiveChoice.load()!=resolvedPassive){
        state.right=right;state.left=left;state.dormant=dormant;state.skill=skill;state.ultimate=ultimate;state.passive=passive;
        skillHero.store(resolvedSkill);ultimateHero.store(resolvedUltimate);
        passiveChoice.store(resolvedPassive);
        chr::world::hero::SetEngine(skillHero.load());
        state.desiredRight=StarterCopy(right==-2?kDefaultRightWeapon:right);state.desiredLeft=left==-2?kDefaultLeftWeapon:OffhandCopy(left);state.desiredDormant=dormant;state.applied=false;}
    return true;
}

// Build 206: the first table search used to start with the Tarnished's first world update and takes 6-10 s, so now and then the game had
// already built him from the untouched preset (Wylder's: his garb, greatsword, shield and moveset) - he stayed Wylder until a reload (user,
// builds 204/205; log: scan=1 heroRows=0 while in the world). The search now starts at game startup and, until that first update, runs back to
// back (the Sweeper treats that phase as loading), reading the loadout flags as soon as a save makes them readable and patching every copy found.
void RepositoryLoop(uintptr_t base) noexcept {
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    for(int i=0;i<6000&&lastTick.load()==0;++i){   // until the Tarnished's first world update (at most 10 minutes)
        Sleep(100);
        LocateRowsThroughRepository(base);
        if(repoState.load()!=1)continue;
        if(!ReadChoices(base))ApplySavedLoadout();
        Patch();ApplyOwnRows();ApplyScript();
    }
}
void StartEarly(uintptr_t imageBase) noexcept {
    if(!imageBase)return;
    earlyBase.store(imageBase);
    {const uintptr_t b=imageBase;std::thread([b]{RepositoryLoop(b);}).detach();}
    if(!sweeperStarted.exchange(true)){std::thread(Sweeper).detach();std::thread(RelicWatch).detach();}
    int expected=0;
    if(scanState.compare_exchange_strong(expected,1))std::thread([]{SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);Scan();}).detach();
}

void Tick(uintptr_t imageBase) noexcept {
    if(!imageBase)return;
    imageBaseForGauge=imageBase;
    ProbeMap(imageBase);
    {const uint64_t now=GetTickCount64(),previous=lastTick.exchange(now);if(previous==0||now-previous>3000)RequestAllHeroBanks(imageBase);}
    if(!sweeperStarted.exchange(true)){std::thread(Sweeper).detach();std::thread(RelicWatch).detach();}
    {int expected=-1;if(relicPermission.compare_exchange_strong(expected,0))InstallRelicPermission(imageBase);}
    // The table search reads the whole image, so it runs once on its own thread.
    {int expected=-1;if(relicHooks.compare_exchange_strong(expected,0)){const uintptr_t b=imageBase;std::thread([b]{SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);InstallRelicHook(b);}).detach();}}
    if constexpr(kFlipHeroByte){if(!watchdogStarted.exchange(true))std::thread([]{
        for(;;){Sleep(250);if(heroFlipped.load()&&GetTickCount64()-lastTick.load()>1500){Restore();state.applied=false;}}
    }).detach();}
    if(!ReadChoices(imageBase))return;
    if(scanState.load()==0){scanState.store(1);std::thread([]{SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);Scan();}).detach();}
    if(++state.ticks%300==0)Verify();
    if(!state.applied&&scanState.load()==2){Patch();state.applied=true;}
    chr::world::hero::SetEngine(skillHero.load());
    scriptHero.store(chr::world::hero::Engine());
    PublishHeroes(skillHero.load(),ultimateHero.load(),PassiveHero());
    // Experiment (build 140): the relic dialog's vessel data is built from the preset's hero byte before the dialog opens, so keep the byte at the
    // skill hero for the whole Roundtable stay and at 11 everywhere else.
    if(scanState.load()==2){
        if(kHubPresetFlip?chr::world::hero::InHub():false){SetPresetHeroByte(static_cast<uint8_t>(skillHero.load()));relicFlipped.store(true);hubFlip.store(true);}
        else if(hubFlip.exchange(false)){SetPresetHeroByte(kPresetRow[kHeroByte]);relicFlipped.store(false);}
    }
    if(scanState.load()==2){ApplyOwnRows();ApplyScript();if constexpr(chr::world::hero::kEngageDynamic){engagedStats.store(true);ApplyHeroRows(true);}}
}

int32_t ArmsCarrierRow() noexcept { return 6100200; }

namespace {
// ---- passive armor effects -----------------------------------------------------------------------------------------------------------
// Part of each hero's passive is a resident effect on that hero's own armor (EquipParamProtector 5000000 + 1000 * (hero - 1) + 100/300, third
// resident effect at row +48): Steel Guard, Eagle Eye, Magnificent Poise, Fighter's Resolve, Bagcraft's item stacks... The Tarnished's body,
// arms and legs slots always hold one of its own rows (a ported Elden Ring piece or an effect carrier), whose third effect is free, so the chosen
// passive hero's body effect goes into the equipped body row and its legs effect into the equipped arms row; Dormant Power goes into the
// equipped legs row (the legs carrier, or real greaves). Rows are found by id through the in-memory EquipParamProtector file: header row count
// (u16) at +0x0a, row entries from +0x40 (0x18 bytes: id, padding, 64-bit data offset, 64-bit name offset), located from a known carrier row.
constexpr int32_t kPassiveBodyEffect[10]={-1,701550,702000,-1,49340,-1,-1,49370,-1,-1};
constexpr int32_t kPassiveLegsEffect[10]={49300,49310,49320,49330,704300,49350,49360,707050,49980,49990};
constexpr int32_t kLegsCarrierId=6100300;
constexpr int kThirdEffect=48;
struct ParamFile{uintptr_t base;uint32_t count;};
ParamFile protectorFiles[4];
std::atomic<int> protectorFileCount{0};
std::atomic<uint32_t> armorEffectWrites{0};

bool LocateProtectorFile(uintptr_t row,ParamFile& file) noexcept {
    __try {
        // The row's entry lies before the data: search backwards for (id, 0, offset) whose offset leads back to this row.
        for(uintptr_t p=(row-0x18)&~static_cast<uintptr_t>(7);p+0x200000>row&&p>0x10000;p-=8){
            if(*reinterpret_cast<const int32_t*>(p)!=kLegsCarrierId||*reinterpret_cast<const int32_t*>(p+4)!=0)continue;
            const int64_t offset=*reinterpret_cast<const int64_t*>(p+8);
            if(offset<=0||static_cast<uintptr_t>(offset)>row)continue;
            const uintptr_t base=row-static_cast<uintptr_t>(offset);
            if(p<base+0x40||(p-base-0x40)%0x18)continue;
            const uint32_t count=*reinterpret_cast<const uint16_t*>(base+0x0a);
            if(count<100||p>=base+0x40+count*0x18ull)continue;
            file={base,count};
            return true;
        }
    }__except(EXCEPTION_EXECUTE_HANDLER){}
    return false;
}
void FindProtectorFiles() noexcept {
    int n=0;
    for(int t=0,count=carrierCount.load();t<count&&n<4;++t){
        ParamFile file{};
        if(!carrierTargets[t].address||!LocateProtectorFile(carrierTargets[t].address,file))continue;
        bool known=false;for(int k=0;k<n;++k)known|=protectorFiles[k].base==file.base;
        if(!known)protectorFiles[n++]=file;
    }
    protectorFileCount.store(n);
}
uintptr_t ProtectorRow(const ParamFile& file,int32_t id) noexcept {
    __try {
        for(uint32_t i=0;i<file.count;++i){
            const uintptr_t entry=file.base+0x40+i*0x18ull;
            if(*reinterpret_cast<const int32_t*>(entry)==id)return file.base+*reinterpret_cast<const uint64_t*>(entry+8);
        }
    }__except(EXCEPTION_EXECUTE_HANDLER){}
    return 0;
}
// Only effects this runtime manages are ever replaced (empty, the old static torso-carrier value, passive and Dormant Power effects).
bool ManagedEffect(int32_t value) noexcept {
    if(value==-1||value==49300)return true;
    for(int32_t e:kPassiveBodyEffect)if(e==value)return true;
    for(int32_t e:kPassiveLegsEffect)if(e==value)return true;
    for(int i=0;i<kDormantCount;++i)if(kDormantEffects[i]==value)return true;
    return false;
}
// Rows the Tarnished never shares: anything but the native heroes' armor (5000000..5009999) and the bare default rows below 1000000.
bool PrivateRow(int32_t id) noexcept { return id>=1000000&&!(id>=5000000&&id<5010000); }
void SetThirdEffect(int32_t id,int32_t effect) noexcept {
    if(!PrivateRow(id))return;
    for(int f=0,count=protectorFileCount.load();f<count;++f){
        const uintptr_t row=ProtectorRow(protectorFiles[f],id);if(!row)continue;
        __try {
            auto* slot=reinterpret_cast<int32_t*>(row+kThirdEffect);
            if(*slot==effect||!ManagedEffect(*slot))continue;
            DWORD old=0;VirtualProtect(slot,4,PAGE_READWRITE,&old);
            *slot=effect;
            DWORD ignored=0;VirtualProtect(slot,4,old,&ignored);
            ++armorEffectWrites;
        }__except(EXCEPTION_EXECUTE_HANDLER){}
    }
}
void ApplyArmorEffects(uintptr_t equipment) noexcept {
    if(scanState.load()!=2)return;
    static unsigned ticks=0;
    if((protectorFileCount.load()==0&&ticks%60==0)||ticks%600==0)FindProtectorFiles();
    ++ticks;
    if(protectorFileCount.load()==0)return;
    int32_t slots[4]{};
    __try {for(int i=0;i<4;++i)slots[i]=*reinterpret_cast<const int32_t*>(equipment+0xdc+i*4);}
    __except(EXCEPTION_EXECUTE_HANDLER){return;}
    const int passive=PassiveHero();
    // Only when something changed, or once a second (the game may load fresh table copies).
    static int32_t last[6]{};
    const int32_t now[6]{slots[1],slots[2],slots[3],passive,state.desiredDormant,protectorFileCount.load()};
    if(std::memcmp(last,now,sizeof now)==0&&ticks%60!=0)return;
    std::memcpy(last,now,sizeof now);
    SetThirdEffect(slots[1],IsHero(passive)?kPassiveBodyEffect[passive-1]:-1);
    SetThirdEffect(slots[2],IsHero(passive)?kPassiveLegsEffect[passive-1]:-1);
    if(state.desiredDormant!=-2&&slots[3]!=kLegsCarrierId)SetThirdEffect(slots[3],state.desiredDormant);
}
}  // namespace

// The skill gauge (cooldown, usage count) is copied from HeroParam into the player's gauge component (PlayerIns +0x1b8 -> +0x148) only when the
// character is built (0x48b990), so a skill chosen in the Roundtable kept the previous skill's cooldown until a rebuild (build 163: the Revenant's
// Summon Spirit had a cooldown until a character swap). After the Tarnished's HeroParam row carries the new skill's values, the game's own
// re-initialisation (rva 0x670300, takes the PlayerIns) runs again. Game thread only.
std::atomic<int> gaugeSkill{0};
std::atomic<uint32_t> gaugeRefreshes{0};
// ---- Spell relics per catalyst (build 197) ------------------------------------------------------------------------------------------
// 0x674190 gives ONE weapon (the first hand slot whose row has the starting-catalyst bit) the startMagicId of the LAST stateInfo-2128 effect,
// sorcery or incantation alike; fine for the Recluse / Revenant (one catalyst), wrong for a Tarnished with a staff and a seal (the seal got
// the sorcery). For the Tarnished's own catalyst copies (staff 33xx9000 / seal 34xx9000, + upgrade level) this sets: staff = the sorcery
// relic's spell (startMagicId < 6000), seal = the incantation relic's (>= 6000), otherwise the weapon's own default (row +0x278). Only
// while a 2128 effect is in force. Equipment block: +0x1c gaitem handles, +0x9c weapon ids (same index). The live weapon is reached like the
// game does: 0x6a1d70(ref, &handle) fills ref+8 with the instance; its current spell is instance+0x2c (setter 0x6a23a0). Rows: 0xea7fc0(ref, id)
// fills ref+8 with the EquipParamWeapon row.
std::atomic<uint32_t> spellWrites{0};
std::atomic<int32_t> spellSorcery{-1},spellIncantation{-1};
struct GameRef {uint32_t handle;uint32_t pad;uintptr_t target;uint8_t rest[0x30];};
bool IsCatalystCopy(int32_t id) noexcept { return id>=33000000&&id<35000000&&id%10000>=kStarterCopyOffset&&id%10000<kStarterCopyOffset+100; }
void FixCatalystSpells(uintptr_t actor,uintptr_t equipment) noexcept {
    static unsigned n=0;if(++n%30)return;
    const uintptr_t base=imageBaseForGauge;if(!base||!equipment)return;
    int32_t sorcery=-1,incantation=-1;bool any=false;
    __try {
        const auto modules=*reinterpret_cast<const uintptr_t*>(actor+0x190);
        uintptr_t node=modules?*reinterpret_cast<const uintptr_t*>(modules+8):0;
        for(int k=0;node&&k<512;++k){
            const auto row=*reinterpret_cast<const uintptr_t*>(node);
            if(row&&*reinterpret_cast<const uint16_t*>(row+0x156)==2128){
                const int32_t magic=*reinterpret_cast<const int32_t*>(row+0x3fc);
                if(magic>0){any=true;(magic<6000?sorcery:incantation)=magic;}
            }
            node=*reinterpret_cast<const uintptr_t*>(node+0x38);
        }
    }__except(EXCEPTION_EXECUTE_HANDLER){return;}
    spellSorcery.store(sorcery);spellIncantation.store(incantation);
    if(!any)return;
    using RefFn=void*(*)(GameRef*,const uint32_t*);
    using RowFn=void*(*)(GameRef*,int32_t);
    const auto weaponRef=reinterpret_cast<RefFn>(base+0x6a1d70);
    const auto weaponRow=reinterpret_cast<RowFn>(base+0xea7fc0);
    for(int i=0;i<6;++i){
        __try {
            const int32_t id=*reinterpret_cast<const int32_t*>(equipment+0x9c+4*i);
            if(!IsCatalystCopy(id))continue;
            const uint32_t handle=*reinterpret_cast<const uint32_t*>(equipment+0x1c+4*i);
            if(!handle||handle==0xffffffffu)continue;
            int32_t want=id<34000000?sorcery:incantation;
            if(want<0){
                GameRef rowRef{};rowRef.handle=0xffffffffu;std::memset(rowRef.rest,0xff,4);   // as the game's callers prepare it
                weaponRow(&rowRef,id);
                if(!rowRef.target)continue;
                want=*reinterpret_cast<const int32_t*>(rowRef.target+0x278);
            }
            GameRef ref{};
            weaponRef(&ref,&handle);
            if(!ref.target)continue;
            auto* spell=reinterpret_cast<int32_t*>(ref.target+0x2c);
            if(*spell!=want){*spell=want;spellWrites.fetch_add(1,std::memory_order_relaxed);}
        }__except(EXCEPTION_EXECUTE_HANDLER){}
    }
}
void ObserveRelics(uintptr_t actor,uintptr_t equipment) noexcept { if(actor){ObserveRelicEffects(actor,equipment);FixCatalystSpells(actor,equipment);} }
void DescribeRelics(char* buffer,size_t size) noexcept {
    std::snprintf(buffer,size,"Relics repo=%d/%llx tries=%u files=%u earlyScans=%d offlineModes=%d everdarkHook=%d everdarkLast=%d scaleHook=%d scaleLast=%d banks=%d/%d/%d loads=%u unloads=%u expanded=%u direct=%u bankHero=%d permission=%d granted=%u lastGranted=%d lastAsked=%d/%d tarnished=%d engine=%d sorcery=%d incantation=%d spellWrites=%u %s",repoState.load(),static_cast<unsigned long long>(repoObject.load()),repoTries.load(),repoFiles.load(),earlyScans.load(),offlineModes.load(),everdarkHook.load(),everdarkLast.load(),scaleHook.load(),scaleLast.load(),bankHook.load(),bankUnhook.load(),heroSetHook.load(),bankLoads.load(),bankUnloads.load(),heroSetExpanded.load(),directBankRequests.load(),bankLastHero.load(),relicPermission.load(),relicGranted.load(),
        lastGranted.load(),lastAsked.load(),lastAskedInfo.load(),tarnishedActive.load()?1:0,chr::world::hero::Engine(),spellSorcery.load(),
        spellIncantation.load(),spellWrites.load(),relicEffects);
}
void RefreshSkillGauge(uintptr_t actor) noexcept {
    if(!state.reads&&!savedLoadoutApplied.load())return;
    if(ownHeroCount.load()==0)return;
    const int skill=skillHero.load();
    // Re-initialise when the skill changed, when the character was rebuilt (respawn: new gauge component, built from whatever HeroParam copy
    // the game used) or when a copy of the Tarnished's HeroParam row was (re)patched since the last initialisation.
    uintptr_t component=0;
    __try {const auto holder=*reinterpret_cast<const uintptr_t*>(actor+0x1b8);component=holder?*reinterpret_cast<const uintptr_t*>(holder+0x148):0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return;}
    if(!component)return;
    static uintptr_t lastComponent=0;static uint32_t lastOwnWrites=0;
    const uint32_t writes=ownRowWrites.load();
    if(gaugeSkill.load()==skill&&component==lastComponent&&writes==lastOwnWrites)return;
    static int verified=-1;
    if(verified<0){
        static constexpr uint8_t expected[]{0x40,0x53,0x48,0x83,0xec,0x20,0x48,0x8b,0x01,0x48,0x8b,0xd9,0xff,0x90,0x90,0x01,0,0};
        verified=std::memcmp(reinterpret_cast<const void*>(imageBaseForGauge+0x670300),expected,sizeof expected)==0?1:0;
    }
    if(!verified)return;
    ApplyOwnRows();
    using Reinit=void(*)(uintptr_t);
    __try { reinterpret_cast<Reinit>(imageBaseForGauge+0x670300)(actor); }
    __except(EXCEPTION_EXECUTE_HANDLER){return;}
    gaugeSkill.store(skill);lastComponent=component;lastOwnWrites=ownRowWrites.load();
    ++gaugeRefreshes;
}

// The character's skill, ultimate and extra helper items, as the game keeps them once the character is built: equipment block +0xb4/+0xb8/+0xbc
// and player data +0x324/+0x328/+0x32c (build 150 trace). They are taken from the preset only when the character is built, so a loadout chosen
// in the Roundtable only showed its gadgets (e.g. Wylder's arm gadget from his ultimate) after a rebuild. They are written here directly, like
// the armor slots, keeping the level the game adds to each id (the last two digits, e.g. 60230014).
void SyncHelperItems(uintptr_t equipment,uintptr_t data) noexcept {
    if(!state.reads&&!savedLoadoutApplied.load())return;
    int32_t wanted[3];HelperItems(wanted[0],wanted[1],wanted[2]);
    const uintptr_t blocks[2]{equipment+0xb4,data+0x324};
    __try {
        for(uintptr_t block:blocks){
            if(!block)continue;
            auto* items=reinterpret_cast<volatile LONG*>(block);
            for(int k=0;k<3;++k){
                const LONG now=items[k];
                const LONG level=now>=60000000&&now<61000000?now%100:0;
                const LONG target=wanted[k]==-1?-1:wanted[k]+level;
                if(now==target)continue;
                // Only helper-item values (or empty) are ever replaced.
                if(now!=-1&&(now<60000000||now>=61000000))continue;
                InterlockedCompareExchange(&items[k],target,now);
                ++helperWrites;
            }
        }
    }__except(EXCEPTION_EXECUTE_HANDLER){}
    ApplyArmorEffects(equipment);
}

void SetEngaged(bool engaged) noexcept {
    engagedStats.store(engaged);
    if(!engaged)scriptHero.store(11);
    if(scanState.load()==2){ApplyHeroRows(engaged);ApplyScript();}
}

void RequestRescan() noexcept {
    if(scanState.load()==2){targetCount.store(0);carrierCount.store(0);for(auto& c:allHeroCount)c.store(0);ownHeroCount.store(0);armsCount.store(0);scriptCount.store(0);scanState.store(0);state.applied=false;++state.rescans;}
}

int HeroRowCount() noexcept {int n=0;for(auto& c:allHeroCount)n+=c.load();return n;}

void DescribeMap(char* buffer,size_t size) noexcept { std::snprintf(buffer,size,"MapProbe %s | script+64: %s",mapProbe,scriptDump); }

void Describe(char* buffer,size_t size) noexcept {
    // The status line is written from the start (title screen), long before the Tarnished updates in the world: start the first search here so
    // the rows are known by the time menus such as Relic Rites open.
    {int expected=0;if(scanState.compare_exchange_strong(expected,1))std::thread([]{SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);Sleep(5000);Scan();}).detach();}
    std::snprintf(buffer,size,"StarterWeapons heroType=%d flipped=%d right=%d left=%d dormant=%d scan=%d heroRows=%d heroStatsEngaged=%d skillHero=%d ultimateHero=%d passiveHero=%d savedLoadout=%d helperWrites=%u gaugeRefreshes=%u quickSweeps=%u quickFinds=%u quickMs=%u protectorFiles=%d armorEffectWrites=%u scriptPassiveCopies=%d scriptPassive=%d scriptTargets=%d armsRow=%d ownHeroTargets=%d armsTargets=%d presetTargets=%d carrierTargets=%d scanMs=%u patches=%u reads=%u rescans=%u repatches=%u sweeps=%u relicHooks=%d relicCalls=%u relicFlipped=%d relicFlipTargets=%d",
        (int)kHeroType,heroFlipped.load()?1:0,state.right,state.left,state.dormant,scanState.load(),HeroRowCount(),engagedStats.load()?1:0,skillHero.load(),ultimateHero.load(),PassiveHero(),savedLoadoutApplied.load()?1:0,helperWrites.load(),gaugeRefreshes.load(),quickSweeps.load(),quickFinds.load(),quickMilliseconds.load(),protectorFileCount.load(),armorEffectWrites.load(),scriptPassiveCopies.load(),scriptPassiveValue.load(),scriptCount.load(),(int)ArmsCarrierRow(),ownHeroCount.load(),armsCount.load(),targetCount.load(),carrierCount.load(),scanMilliseconds.load(),state.patches,state.reads,state.rescans,state.repatches,state.sweeps,relicHooks.load(),relicCalls.load(),relicFlipped.load()?1:0,relicFlipTargets.load());
}
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
namespace {
int testChoices[6]{-1,-1,-1,-1,-1,-1};bool testChoiceReadable=true;
bool TestChoiceFlag(uintptr_t,uint32_t flag,bool& ok) noexcept {
    ok=testChoiceReadable;if(!ok||flag<kFirst||flag>=kFirst+96)return false;
    const auto offset=flag-kFirst;const int slot=offset/16,bit=offset%16;
    if(!bit)return testChoices[slot]>=0;
    return bit<=10&&testChoices[slot]>=0&&(testChoices[slot]&(1<<(bit-1)));
}
}
bool TestFreshLoadoutAuthority() noexcept {
    const auto previous=state;const int oldSkill=skillHero.load(),oldUlt=ultimateHero.load(),oldPassive=passiveChoice.load();
    const auto oldWrites=helperWrites.load();const auto oldEngine=chr::world::hero::Engine();
    choiceFlagTest=TestChoiceFlag;state=State{};skillHero.store(1);ultimateHero.store(7);passiveChoice.store(4);
    bool passed=true;testChoiceReadable=false;
    passed=passed&&!ReadChoices(0)&&skillHero.load()==1; // Unavailable flags retain the temporary fallback.
    testChoiceReadable=true;
    passed=passed&&ReadChoices(0)&&skillHero.load()==0&&ultimateHero.load()==0&&PassiveHero()==0;
    int32_t skill=0,ult=0,extra=0;HelperItems(skill,ult,extra);passed=passed&&skill==-1&&ult==-1&&extra==-1;
    alignas(16) uint8_t equipment[0x140]{},data[0x400]{};
    int32_t stale[3]{60230014,60300014,60400014};memcpy(equipment+0xb4,stale,sizeof stale);memcpy(data+0x324,stale,sizeof stale);
    SyncHelperItems(reinterpret_cast<uintptr_t>(equipment),reinterpret_cast<uintptr_t>(data));
    int32_t cleared[3]{-1,-1,-1};passed=passed&&!memcmp(equipment+0xb4,cleared,sizeof cleared)&&!memcmp(data+0x324,cleared,sizeof cleared);
    const auto writes=helperWrites.load();state.applied=true;
    for(int frame=0;frame<180;++frame){passed=ReadChoices(0)&&passed;SyncHelperItems(reinterpret_cast<uintptr_t>(equipment),reinterpret_cast<uintptr_t>(data));}
    passed=passed&&helperWrites.load()==writes&&state.applied; // Stable None does not repatch/reset on every frame.
    testChoices[3]=8;passed=ReadChoices(0)&&passed;HelperItems(skill,ult,extra);passed=passed&&skill==kSkillItem[7]&&skillHero.load()==8;
    testChoices[3]=0;passed=ReadChoices(0)&&passed;HelperItems(skill,ult,extra);passed=passed&&skill==-1&&extra==-1;
    testChoices[3]=-1;passed=ReadChoices(0)&&passed;passed=passed&&skillHero.load()==0;
    state=previous;skillHero.store(oldSkill);ultimateHero.store(oldUlt);passiveChoice.store(oldPassive);helperWrites.store(oldWrites);
    chr::world::hero::SetEngine(oldEngine);choiceFlagTest=nullptr;return passed;
}
#endif
}  // namespace chr::world::starter
#endif
