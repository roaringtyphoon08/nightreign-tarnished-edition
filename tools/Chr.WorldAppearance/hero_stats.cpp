#include "hero_stats.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#ifdef CHR_WORLD_HERO_STATS
#include "event_flags.h"
#include "hero_stats_data.h"
#include "param_scan.h"
#include "slot_identity.h"
#include <thread>
#include <vector>
#endif

namespace chr::world::stats {

void ComputeRows(const int (&finalStats)[kAttributes], const int (&wylder)[kCheckpoints][kAttributes],
                 int (&rows)[kCheckpoints][kAttributes]) noexcept {
    for(int s=0;s<kAttributes;++s){
        const int top=wylder[kCheckpoints-1][s];
        for(int c=0;c<kCheckpoints;++c){
            int value=c==kCheckpoints-1||top==0?finalStats[s]:(finalStats[s]*wylder[c][s]*2+top)/(2*top);
            value=std::max(1,std::min(kMaximum,value));
            if(c>0)value=std::max(value,rows[c-1][s]);
            rows[c][s]=value;
        }
        rows[kCheckpoints-1][s]=finalStats[s];
    }
}

int PointsLeft(const int (&values)[kAttributes]) noexcept {
    int sum=0;for(int v:values)sum+=v;return kBudget-sum;
}

bool ApplyRequest(int (&values)[kAttributes], int op, int attribute) noexcept {
    if(op==7){for(int& v:values)v=kMinimum;return true;}
    if(op==8){for(int& v:values)v=kDefaultValue;return true;}
    static constexpr int delta[7]{0,1,5,10,-1,-5,-10};
    if(op<1||op>6||attribute<0||attribute>=kAttributes)return false;
    int value=values[attribute]+delta[op];
    if(delta[op]>0)value=std::min(value,values[attribute]+std::max(0,PointsLeft(values)));
    values[attribute]=std::max(kMinimum,std::min(kMaximum,value));
    return true;
}

#ifdef CHR_WORLD_HERO_STATS
namespace {
#ifndef CHR_WORLD_HERO_STATS_FLAGBASE
#error "CHR_WORLD_HERO_STATS_FLAGBASE (first armor-menu flag) is required"
#endif
// Flag layout from the menu flag base: attribute s bits at +128+s*8 (7 bits), points left +192 (8 bits), initialised +200,
// request op +209 (4 bits), request attribute +213 (3 bits), request pending +216.
constexpr uint32_t kStatFlags=CHR_WORLD_HERO_STATS_FLAGBASE+128;
constexpr uint32_t kLeftFlags=kStatFlags+64,kInitFlag=kStatFlags+72,kOpFlags=kStatFlags+81,kAttributeFlags=kStatFlags+85,kPendingFlag=kStatFlags+88;
constexpr int kMaxTargets=64;

struct State {
    bool loaded=false,dirty=true;int values[kAttributes]{};
    uint32_t requests=0,rejected=0,patches=0,rescans=0,repatches=0,ticks=0;
    int levelRows[kCheckpoints][kAttributes]{};
};
State state;
// Memory addresses of the checkpoint rows (row index, address); found once by a background scan of the process.
struct Target {uintptr_t address;int row;};
Target targets[kMaxTargets];
std::atomic<int> targetCount{0};
std::atomic<int> scanState{0};  // 0 not started, 1 scanning, 2 done
std::atomic<uint32_t> scanMilliseconds{0};

bool Rd(uintptr_t base,uint32_t flag,bool& ok) noexcept {return flags::Read(base,flag,ok);}

bool LoadFlags(uintptr_t base) noexcept {
    bool ok=true;
    const bool initialised=Rd(base,kInitFlag,ok);
    if(!ok)return false;
    if(!initialised){for(int& v:state.values)v=kDefaultValue;return true;}
    for(int s=0;s<kAttributes;++s){
        int value=0;
        for(int b=0;b<7;++b){bool good=true;if(Rd(base,kStatFlags+s*8+b,good))value|=1<<b;ok=ok&&good;}
        state.values[s]=std::max(kMinimum,std::min(kMaximum,value));
    }
    return ok;
}

bool StoreFlags(uintptr_t base) noexcept {
    bool ok=true;
    for(int s=0;s<kAttributes;++s)for(int b=0;b<7;++b)ok=flags::Write(base,kStatFlags+s*8+b,((state.values[s]>>b)&1)!=0)&&ok;
    const int left=std::max(0,PointsLeft(state.values));
    for(int b=0;b<8;++b)ok=flags::Write(base,kLeftFlags+b,((left>>b)&1)!=0)&&ok;
    ok=flags::Write(base,kInitFlag,true)&&ok;
    return ok;
}

// Finds the four default checkpoint rows. The level-1 row is searched first and the other three are expected right behind it; if that
// layout does not hold, every row is searched on its own. Runs on a background thread.
void Scan() noexcept {
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    scanState.store(1);
    uint32_t elapsed=0;
    {
        scan::Pattern first{kHeroDefaultRows[0],28};scan::Result found{};
        elapsed=scan::FindAll(&first,1,&found);
        for(int h=0;h<found.count;++h){
            const auto* base=reinterpret_cast<const uint8_t*>(found.addresses[h]);
            bool adjacent=true;
            __try {for(int row=1;row<kHeroDefaultRowCount;++row)if(std::memcmp(base+28*row,kHeroDefaultRows[row],28)!=0)adjacent=false;}
            __except(EXCEPTION_EXECUTE_HANDLER){adjacent=false;}
            if(!adjacent)continue;
            for(int row=0;row<kHeroDefaultRowCount;++row){const int slot=targetCount.load();if(slot<kMaxTargets){targets[slot]={found.addresses[h]+28*row,row};targetCount.store(slot+1);}}
        }
    }
    if(targetCount.load()==0){
        scan::Pattern all[kHeroDefaultRowCount];scan::Result found[kHeroDefaultRowCount]{};
        for(int row=0;row<kHeroDefaultRowCount;++row)all[row]={kHeroDefaultRows[row],28};
        elapsed+=scan::FindAll(all,kHeroDefaultRowCount,found);
        for(int row=0;row<kHeroDefaultRowCount;++row)
            for(int h=0;h<found[row].count;++h){const int slot=targetCount.load();if(slot<kMaxTargets){targets[slot]={found[row].addresses[h],row};targetCount.store(slot+1);}}
    }
    scanMilliseconds.store(elapsed);
    scanState.store(2);
}

// Quick sweep (build 188): the game makes fresh copies of the checkpoint rows (training mode, a new area, a respawn) while the old copies stay
// alive, so Verify never rescanned and the fresh copy kept the regulation's defaults (user: training mode showed an older allocation). Every
// 400 ms in the world the reservations of the known copies are searched for pristine rows, which are added and patched on the next tick.
std::atomic<uint64_t> lastTick{0};
std::atomic<uint32_t> quickSweeps{0},quickFinds{0};
void QuickLoop() noexcept {
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    for(;;){
        Sleep(400);
        if(scanState.load()!=2||GetTickCount64()-lastTick.load()>1500)continue;
        uintptr_t hints[kMaxTargets];int n=0;
        for(int t=0,c=targetCount.load();t<c&&n<kMaxTargets;++t)if(targets[t].address)hints[n++]=targets[t].address;
        if(n==0)continue;
        scan::Pattern all[kHeroDefaultRowCount];scan::Result found[kHeroDefaultRowCount]{};
        for(int row=0;row<kHeroDefaultRowCount;++row)all[row]={kHeroDefaultRows[row],28};
        scan::FindAllNear(all,kHeroDefaultRowCount,found,hints,n);
        ++quickSweeps;
        bool added=false;
        for(int row=0;row<kHeroDefaultRowCount;++row)
            for(int h=0;h<found[row].count;++h){
                bool known=false;for(int t=0,c=targetCount.load();t<c;++t)known|=targets[t].address==found[row].addresses[h];
                if(known)continue;
                // Reuse a dropped slot first.
                int slot=-1;for(int t=0,c=targetCount.load();t<c;++t)if(!targets[t].address){slot=t;break;}
                if(slot<0){slot=targetCount.load();if(slot>=kMaxTargets)continue;targets[slot]={found[row].addresses[h],row};targetCount.store(slot+1);}
                else targets[slot]={found[row].addresses[h],row};
                added=true;
            }
        if(added){++quickFinds;state.dirty=true;}
    }
}

// Writes the four checkpoint rows' attribute bytes (offsets 6..13) into every located copy. A copy that no longer looks like a
// checkpoint row is dropped.
void Patch() noexcept {
    ComputeRows(state.values,kWylderStats,state.levelRows);
    const int count=targetCount.load();
    for(int t=0;t<count;++t){
        auto& target=targets[t];if(!target.address)continue;
        __try {
            auto* row=reinterpret_cast<uint8_t*>(target.address);
            const bool sane=row[0]==kHeroDefaultRows[target.row][0]&&row[4]==kHeroDefaultRows[target.row][4]&&row[5]==kHeroDefaultRows[target.row][5]
                &&std::memcmp(row+14,kHeroDefaultRows[target.row]+14,14)==0;
            if(!sane){target.address=0;continue;}
            DWORD old=0;VirtualProtect(row,28,PAGE_READWRITE,&old);
            for(int s=0;s<kAttributes;++s)row[6+s]=static_cast<uint8_t>(state.levelRows[target.row][s]);
            DWORD ignored=0;VirtualProtect(row,28,old,&ignored);
        }__except(EXCEPTION_EXECUTE_HANDLER){target.address=0;}
    }
    ++state.patches;
}
}  // namespace

// The game can reload its data tables (for example after the Tarnished's look is edited), replacing the rows this module patched with
// fresh defaults at new addresses. Once a second, check that every located row still carries the wanted stat bytes; rows that reverted
// are patched again, and if no located row is still a checkpoint row the whole process is scanned again.
void Verify() noexcept {
    if(scanState.load()!=2)return;
    const int count=targetCount.load();
    int alive=0;bool reverted=false;
    for(int t=0;t<count;++t){
        auto& target=targets[t];if(!target.address)continue;
        __try {
            const auto* row=reinterpret_cast<const uint8_t*>(target.address);
            const bool sane=row[0]==kHeroDefaultRows[target.row][0]&&row[4]==kHeroDefaultRows[target.row][4]&&row[5]==kHeroDefaultRows[target.row][5]
                &&std::memcmp(row+14,kHeroDefaultRows[target.row]+14,14)==0;
            if(!sane){target.address=0;continue;}
            ++alive;
            for(int s=0;s<kAttributes;++s)if(row[6+s]!=static_cast<uint8_t>(state.levelRows[target.row][s]))reverted=true;
        }__except(EXCEPTION_EXECUTE_HANDLER){target.address=0;}
    }
    if(alive==0){targetCount.store(0);scanState.store(0);++state.rescans;state.dirty=true;}
    else if(reverted&&state.patches>0){state.dirty=true;++state.repatches;}
}

void Tick(uintptr_t imageBase,uintptr_t playerData) noexcept {
    if(!imageBase)return;
    lastTick.store(GetTickCount64());
    // Loading another save slot ("Load game") keeps the process: the allocation was read once per session and then even written into the
    // new slot's flags (user: stats carried over between saves). Read it again whenever the loaded slot changes.
    {static uint32_t slot=0;const uint32_t now=chr::world::slot::Current();if(now&&now!=slot){if(slot)state.loaded=false;slot=now;}}
    if(!state.loaded){
        if(!LoadFlags(imageBase))return;     // flag storage not ready yet
        if(!StoreFlags(imageBase))return;
        state.loaded=true;state.dirty=true;
    }
    bool ok=true;
    if(Rd(imageBase,kPendingFlag,ok)&&ok){
        int op=0,attribute=0;
        for(int b=0;b<4;++b){bool good=true;if(Rd(imageBase,kOpFlags+b,good))op|=1<<b;}
        for(int b=0;b<3;++b){bool good=true;if(Rd(imageBase,kAttributeFlags+b,good))attribute|=1<<b;}
        ++state.requests;
        if(ApplyRequest(state.values,op,attribute))state.dirty=true;else ++state.rejected;
        // Publish the new values first and clear the request last: the menu waits for the pending flag to drop.
        StoreFlags(imageBase);
        for(int b=0;b<4;++b)flags::Write(imageBase,kOpFlags+b,false);
        for(int b=0;b<3;++b)flags::Write(imageBase,kAttributeFlags+b,false);
        flags::Write(imageBase,kPendingFlag,false);
    }
    // Build 213 resolves each private checkpoint synchronously in Hero11. Apply
    // the allocation to the live player on this game-thread callback as well.
    using Refresh=void(*)(uintptr_t);
    static Refresh refresh=nullptr;
    if(!refresh)if(HMODULE module=GetModuleHandleW(L"chr_hero11.dll"))refresh=reinterpret_cast<Refresh>(GetProcAddress(module,"ChrHero11RefreshStats"));
    if(refresh&&playerData){refresh(playerData);state.dirty=false;return;}
    {static std::atomic<bool> started{false};if(!started.exchange(true))std::thread(QuickLoop).detach();}
    if(scanState.load()==0){scanState.store(1);std::thread(Scan).detach();}
    if(++state.ticks%300==0)Verify();
    if(state.dirty&&scanState.load()==2){Patch();state.dirty=false;}
}

void RequestRescan() noexcept {
    // The game may have reloaded its tables (the editor just closed): look for fresh copies and patch them again.
    if(scanState.load()==2){targetCount.store(0);scanState.store(0);state.dirty=true;++state.rescans;}
}
void ReloadChoices() noexcept {state.loaded=false;state.dirty=true;}

void Describe(char* buffer,size_t size) noexcept {
    std::snprintf(buffer,size,"HeroStats loaded=%d values=%d,%d,%d,%d,%d,%d,%d,%d left=%d requests=%u rejected=%u scan=%d targets=%d scanMs=%u patches=%u rescans=%u repatches=%u quickSweeps=%u quickFinds=%u",
        state.loaded?1:0,state.values[0],state.values[1],state.values[2],state.values[3],state.values[4],state.values[5],state.values[6],state.values[7],
        PointsLeft(state.values),state.requests,state.rejected,scanState.load(),targetCount.load(),scanMilliseconds.load(),state.patches,state.rescans,state.repatches,quickSweeps.load(),quickFinds.load());
}
#endif
}  // namespace chr::world::stats
