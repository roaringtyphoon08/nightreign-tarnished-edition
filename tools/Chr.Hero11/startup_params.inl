// Resolve saved equipment before the engine consumes a parameter row. The
// existing renderer still handles menu changes; this closes its startup race.
namespace startup {
#include "../ReleaseConfig/starter_weapons_data.h"
#include "../ReleaseConfig/armor_menu_table.h"
#include "../ReleaseConfig/hero_stats_data.h"
using Lookup = void (*)(void*, int32_t);
Lookup presetLookup = nullptr, heroLookup = nullptr, armorLookup = nullptr;
Lookup statsLookup = nullptr;
using CalculateStats = void (*)(uintptr_t, void*, int);
using SetLevel = void (*)(uintptr_t, int);
CalculateStats calculateStats = nullptr;
SetLevel setLevel = nullptr;
volatile LONG statReads=0,statRefreshes=0;
volatile LONG firstPreset = 0, firstHero = 0, firstArmor = 0;
constexpr int passiveOffsets[]{124,128,132,148,156};
constexpr int bodyEffects[]{-1,701550,702000,-1,49340,-1,-1,49370,-1,-1};
constexpr int armEffects[]{49300,49310,49320,49330,704300,49350,49360,707050,49980,49990};
bool Hero(int h) noexcept { return h >= 1 && h <= 10; }
int ReadIndex(int slot, bool& ok) noexcept {
    const uint32_t flag = kLoadoutFlagBase + 256 + slot * 16;
    const bool chosen = hksReadFlag(base, flag, ok);
    if (!ok || !chosen) return 0;
    int result = 0;
    for (int b=0;b<10;++b) {
        bool good=true;
        if (hksReadFlag(base,flag+1+b,good)) result |= 1<<b;
        ok = ok && good;
    }
    return result;
}
int Choice(int slot, volatile LONG& fallback) noexcept {
    bool ok=true;const int index=ReadIndex(slot,ok);
    if (!ok) return Hero(fallback) ? static_cast<int>(fallback) : 0;
    const int hero=Hero(index)?index:0;
    InterlockedExchange(&fallback,hero);
    return hero;
}
struct Choices { int right, left, dormant, skill, ultimate, passive; bool weaponsReady, dormantReady; };
Choices ReadChoices() noexcept {
    Choices c{};bool rightOk=true,leftOk=true;
    const int r=ReadIndex(0,rightOk),l=ReadIndex(1,leftOk);
    c.weaponsReady=rightOk&&leftOk;
    c.right=(r>=1&&r<=kLoadoutWeaponCount?kLoadoutWeapons[r-1]:11010000)+9000;
    c.left=l>=1&&l<=kLoadoutWeaponCount?kLoadoutWeapons[l-1]:-1;
    if(c.left>=33000000&&c.left<35000000)c.left+=9000;
    c.dormantReady=true;const int d=ReadIndex(2,c.dormantReady);
    c.dormant=d>=1&&d<=kDormantCount?kDormantEffects[d-1]:-1;
    c.skill=Choice(3,viewSkill);c.ultimate=Choice(4,viewUltimate);c.passive=Choice(5,viewPassive);
    return c;
}
void Put(uint8_t* row,int offset,int32_t value) noexcept {std::memcpy(row+offset,&value,4);}
int32_t Get(const uint8_t* row,int offset) noexcept {int32_t v;std::memcpy(&v,row+offset,4);return v;}
bool PresetMutable(int i) noexcept {
    return (i>=4&&i<8)||(i>=12&&i<16)||(i>=0x4c&&i<0x58)||(i>=0x124&&i<0x128);
}
bool PreparePreset(uint8_t* row,int id,const Choices& c) noexcept {
    if(id!=51000)return false;
    for(int i=0;i<sizeof kPresetRow;++i)if(!PresetMutable(i)&&row[i]!=kPresetRow[i])return false;
    if(c.weaponsReady){Put(row,4,c.right);Put(row,12,c.left);}
    Put(row,0x4c,Hero(c.skill)?kSkillItem[c.skill-1]:-1);
    Put(row,0x50,Hero(c.ultimate)?kUltimateItem[c.ultimate-1]:-1);
    Put(row,0x54,Hero(c.skill)&&kExtraItem[c.skill-1]!=-1?kExtraItem[c.skill-1]:Hero(c.ultimate)?kExtraItem[c.ultimate-1]:-1);
    Put(row,0x124,Hero(c.passive)?49000+100*(c.passive-1):Get(kPresetRow,0x124));
    return true;
}
bool HeroMutable(int i) noexcept {
    if(i>=kCooldownOffset&&i<kCooldownOffset+8)return true;
    for(int o:kSkillTextOffsets)if(i>=o&&i<o+4)return true;
    for(int o:kUltimateTextOffsets)if(i>=o&&i<o+4)return true;
    for(int o:passiveOffsets)if(i>=o&&i<o+4)return true;
    return false;
}
bool PrepareHero(uint8_t* row,int id,const Choices& c) noexcept {
    if(id!=11)return false;
    for(int i=0;i<sizeof kTarnishedHeroRow;++i)if(!HeroMutable(i)&&row[i]!=kTarnishedHeroRow[i])return false;
    if(Hero(c.skill)){
        std::memcpy(row+kCooldownOffset,&kHeroCooldown[c.skill-1],4);Put(row,kUsageOffset,kHeroUsage[c.skill-1]);
    }else std::memcpy(row+kCooldownOffset,kTarnishedHeroRow+kCooldownOffset,8);
    const int noneSkill[]{900000120,0,900000121,900000121},noneUlt[]{900000120,0,900000122,900000122};
    const int nonePassive[]{900000120,900000123,0,900000123,900000120};
    for(int k=0;k<4;++k){Put(row,kSkillTextOffsets[k],Hero(c.skill)?kHeroSkillText[c.skill-1][k]:noneSkill[k]);Put(row,kUltimateTextOffsets[k],Hero(c.ultimate)?kHeroUltimateText[c.ultimate-1][k]:noneUlt[k]);}
    for(int k=0;k<5;++k)Put(row,passiveOffsets[k],Hero(c.passive)?Get(kAllHeroRows[c.passive-1],passiveOffsets[k]):nonePassive[k]);
    return true;
}
int ArmorSlot(int id) noexcept {
    // Five earlier imported sets remain valid in existing saved characters.
    for(int set=6200000;set<=6240000;set+=10000)
        for(int slot=1;slot<4;++slot)if(id==set+slot*100)return slot;
    if(id!=6100100&&id!=6100200&&id!=6100300&&(id<7000000||id>11000000))return -1;
    for(int slot=1;slot<4;++slot){
        if(id==6100000+slot*100)return slot;
        for(int i=0;i<kArmorMenuCount[slot];++i)if(id==kArmorMenuRows[slot][i])return slot;
    }
    return -1;
}
bool ManagedEffect(int v) noexcept {
    if(v==-1)return true;
    for(int e:bodyEffects)if(v==e)return true;
    for(int e:armEffects)if(v==e)return true;
    for(int e:kDormantEffects)if(v==e)return true;
    return false;
}
bool PrepareArmor(uint8_t* row,int id,const Choices& c) noexcept {
    const int slot=ArmorSlot(id);
    if(slot<0||!ManagedEffect(Get(row,48)))return false;
    if(slot==3&&!c.dormantReady)return false;
    const int effect=slot==3?c.dormant:Hero(c.passive)?(slot==1?bodyEffects:armEffects)[c.passive-1]:-1;
    Put(row,48,effect);return true;
}
// Copy/validate before changing any game bytes. Preserve each lookup's complete
// output reference (armor has additional fields beyond the common row pointer).
void Apply(void* reference,int id,int kind) noexcept {
    __try {
        if(!reference||*static_cast<int32_t*>(reference)!=id)return;
        auto* row=*reinterpret_cast<uint8_t**>(static_cast<uint8_t*>(reference)+8);
        if(!row)return;
        const auto c=ReadChoices();
        const size_t size=kind==0?sizeof kPresetRow:kind==1?sizeof kTarnishedHeroRow:52;
        uint8_t wanted[sizeof kPresetRow];std::memcpy(wanted,row,size);
        const bool valid=kind==0?PreparePreset(wanted,id,c):kind==1?PrepareHero(wanted,id,c):PrepareArmor(wanted,id,c);
        if(!valid)return;
        if(std::memcmp(row,wanted,size)){
            DWORD old=0;if(!VirtualProtect(row,size,PAGE_READWRITE,&old))return;
            // All mutable fields are aligned 32-bit words. Leave unrelated bytes
            // untouched even if another runtime worker changed them meanwhile.
            for(int i=0;i<static_cast<int>(size);i+=4){
                const bool owned=kind==0?PresetMutable(i):kind==1?HeroMutable(i):i==48;
                if(owned&&Get(row,i)!=Get(wanted,i))InterlockedExchange(reinterpret_cast<volatile LONG*>(row+i),Get(wanted,i));
            }
            DWORD ignored;VirtualProtect(row,size,old,&ignored);
        }
        auto* first=kind==0?&firstPreset:kind==1?&firstHero:&firstArmor;
        // Wait to report the preset until saved weapon flags are available.
        if((kind!=0||c.weaponsReady)&&InterlockedCompareExchange(first,1,0)==0){
            char line[240];sprintf_s(line,"Startup row before use: kind=%d id=%d right=%d left=%d dormant=%d heroes=%d/%d/%d flags=%d/%d",kind,id,c.right,c.left,c.dormant,c.skill,c.ultimate,c.passive,c.weaponsReady,c.dormantReady);Log(line);
        }
    }__except(EXCEPTION_EXECUTE_HANDLER) { }
}
void Preset(void* out,int32_t id) {presetLookup(out,id);if(id==51000)Apply(out,id,0);}
void HeroRow(void* out,int32_t id) {heroLookup(out,id);if(id==11)Apply(out,id,1);}
void Armor(void* out,int32_t id) {armorLookup(out,id);if(ArmorSlot(id)>=0)Apply(out,id,2);}
bool ReadStats(int (&values)[8]) noexcept {
    bool ok=true;const bool initialized=hksReadFlag(base,10008200,ok);
    if(!ok)return false;
    for(int s=0;s<8;++s){
        int v=initialized?0:26;
        if(initialized)for(int b=0;b<7;++b){bool good=true;if(hksReadFlag(base,10008128+s*8+b,good))v|=1<<b;ok=ok&&good;}
        values[s]=v<10?10:v>99?99:v;
    }
    return ok;
}
bool PrepareStats(uint8_t* row,int id,const int (&values)[8]) noexcept {
    if(id<110000||id>110003)return false;
    const int index=id-110000;
    for(int i=0;i<28;++i)if((i<6||i>=14)&&row[i]!=kHeroDefaultRows[index][i])return false;
    int rows[4][8]{};chr::world::stats::ComputeRows(values,kWylderStats,rows);
    for(int s=0;s<8;++s)row[6+s]=static_cast<uint8_t>(rows[index][s]);
    return true;
}
void Stats(void* out,int32_t id) {
    statsLookup(out,id);
    if(id<110000||id>110003)return;
    __try {
        if(!out||*static_cast<int32_t*>(out)!=id)return;
        auto* row=*reinterpret_cast<uint8_t**>(static_cast<uint8_t*>(out)+8);if(!row)return;
        int values[8]{};if(!ReadStats(values))return;
        uint8_t wanted[28];std::memcpy(wanted,row,28);if(!PrepareStats(wanted,id,values))return;
        if(std::memcmp(wanted+6,row+6,8)){
            DWORD old;if(!VirtualProtect(row+6,8,PAGE_READWRITE,&old))return;
            std::memcpy(row+6,wanted+6,8);DWORD ignored;VirtualProtect(row+6,8,old,&ignored);
        }
        if(InterlockedIncrement(&statReads)==1){char line[180];sprintf_s(line,"Saved stats before use: row=%d level15=%d,%d,%d,%d,%d,%d,%d,%d",id,values[0],values[1],values[2],values[3],values[4],values[5],values[6],values[7]);Log(line);}
    }__except(EXCEPTION_EXECUTE_HANDLER){}
}
// Game-thread only, invoked after the stat menu publishes its flags. Use the
// native calculation (including active effects) and its same-level setter so
// derived status is rebuilt, rather than editing displayed attributes alone.
void RefreshStats(uintptr_t data) noexcept {
    if(!calculateStats||!setLevel||!data)return;
    __try {
        if(*reinterpret_cast<int32_t*>(data+0xe8)!=51000)return;
        const auto hero=*reinterpret_cast<uint8_t*>(data+0xc7);
        const int level=*reinterpret_cast<int32_t*>(data+0x68);
        if(hero<1||hero>11||level<1||level>15)return;
        int values[8];if(!ReadStats(values))return;
        uint8_t expected[28]{};calculateStats(data,expected,level);
        bool changed=false;
        for(int s=0;s<8;++s){if(expected[6+s]<1||expected[6+s]>99)return;changed|=*reinterpret_cast<int32_t*>(data+0x34+s*4)!=expected[6+s];}
        if(!changed)return;
        setLevel(data,level);
        const LONG n=InterlockedIncrement(&statRefreshes);
        if(n<=32){char line[160];sprintf_s(line,"Live stats refreshed: level=%d allocation=%d,%d,%d,%d,%d,%d,%d,%d count=%ld",level,values[0],values[1],values[2],values[3],values[4],values[5],values[6],values[7],n);Log(line);}
    }__except(EXCEPTION_EXECUTE_HANDLER){}
}
void Jump(uint8_t* code,uintptr_t target) noexcept {
    const uint8_t op[]{0xff,0x25,0,0,0,0};std::memcpy(code,op,6);std::memcpy(code+6,&target,8);
}
bool Install() noexcept {
    constexpr uint8_t prologue[]{0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x6c,0x24,0x10,0x48,0x89,0x74,0x24,0x18};
    constexpr uintptr_t rvas[]{0xe88090,0xe785b0,0xe9a2b0,0xe78730};
    constexpr uint8_t presetTable[]{0x45,0x33,0xc0,0x41,0x8d,0x50,0x18,0xe8,0x87,0x65,0x01,0};
    constexpr uint8_t heroTable[]{0x45,0x33,0xc0,0xba,0xda,0,0,0,0xe8,0x66,0x60,0x02,0};
    constexpr uint8_t armorTable[]{0x45,0x33,0xc0,0x41,0x8d,0x50,0x01,0xe8,0x4a,0x43,0,0};
    constexpr uint8_t statsTable[]{0x45,0x33,0xc0,0x41,0x8d,0x50,0x19,0xe8,0xe7,0x5e,0x02,0};
    constexpr uint8_t calculateBytes[]{0x40,0x55,0x53,0x56,0x57,0x41,0x54,0x41,0x56,0x41,0x57,0x48,0x8b,0xec,0x48,0x81,0xec,0x80,0,0,0};
    constexpr uint8_t setLevelBytes[]{0x40,0x53,0x48,0x83,0xec,0x40,0x89,0x51,0x68,0x44,0x8b,0xc2,0x48,0x8d,0x54,0x24,0x20,0x48,0x8b,0xd9,0xe8,0x87,0xfd,0xff,0xff};
    for(auto r:rvas)if(!Matches(r,prologue,sizeof prologue)){Log("Startup rows: lookup bytes differ; skipped");return false;}
    if(!Matches(0xe880ed,presetTable,sizeof presetTable)||!Matches(0xe7860d,heroTable,sizeof heroTable)||!Matches(0xe9a32a,armorTable,sizeof armorTable)){Log("Startup rows: table selectors differ; skipped");return false;}
    if(!Matches(0xe7878d,statsTable,sizeof statsTable)||!Matches(0x209bc0,calculateBytes,sizeof calculateBytes)||!Matches(0x209e20,setLevelBytes,sizeof setLevelBytes)){Log("Startup stats: native bytes differ; skipped");return false;}
    auto* code=static_cast<uint8_t*>(VirtualAlloc(nullptr,4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));if(!code)return false;
    Lookup wrappers[]{Preset,HeroRow,Armor,Stats};Lookup* originals[]{&presetLookup,&heroLookup,&armorLookup,&statsLookup};
    for(int i=0;i<4;++i){std::memcpy(code+i*32,prologue,sizeof prologue);Jump(code+i*32+15,base+rvas[i]+15);*originals[i]=reinterpret_cast<Lookup>(code+i*32);}
    DWORD old;if(!VirtualProtect(code,4096,PAGE_EXECUTE_READ,&old)){VirtualFree(code,0,MEM_RELEASE);return false;}
    FlushInstructionCache(GetCurrentProcess(),code,128);
    DWORD protections[4]{};
    for(int i=0;i<4;++i)if(!VirtualProtect(reinterpret_cast<void*>(base+rvas[i]),15,PAGE_EXECUTE_READWRITE,&protections[i])){
        for(int j=0;j<i;++j){DWORD ignored;VirtualProtect(reinterpret_cast<void*>(base+rvas[j]),15,protections[j],&ignored);}VirtualFree(code,0,MEM_RELEASE);return false;
    }
    for(int i=0;i<4;++i){auto* entry=reinterpret_cast<uint8_t*>(base+rvas[i]);Jump(entry,reinterpret_cast<uintptr_t>(wrappers[i]));entry[14]=0x90;DWORD ignored;VirtualProtect(entry,15,protections[i],&ignored);FlushInstructionCache(GetCurrentProcess(),entry,15);}
    calculateStats=reinterpret_cast<CalculateStats>(base+0x209bc0);setLevel=reinterpret_cast<SetLevel>(base+0x209e20);
    Log("Startup rows: synchronous Tarnished preset, hero, armor and stats lookups installed");return true;
}
}
