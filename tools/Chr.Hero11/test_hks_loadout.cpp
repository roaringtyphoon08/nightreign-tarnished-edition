#include "hero11.cpp"
#include <cstdlib>
namespace {
int checks=0, flagHero=0, flagSlot=3, unreadBit=-1;
bool flagsReady=false, selected=true;
void Check(bool ok) {++checks;if(!ok){std::printf("FAIL %d\n",checks);std::exit(1);}}
bool ReadFlags(uintptr_t, uint32_t flag, bool& ok) {
    const int bit=static_cast<int>(flag)-(10008000+256+flagSlot*16);
    ok=flagsReady&&bit!=unreadBit;
    if(bit==0)return selected;
    return bit>0&&bit<=10&&(flagHero&(1<<(bit-1)));
}
struct MockVm {int role,answer=-999,pushes=0;};
int ReadInt(uintptr_t state,int index) {Check(index==1);return reinterpret_cast<MockVm*>(state)->role;}
void PushInt(uintptr_t state,int value) {auto& vm=*reinterpret_cast<MockVm*>(state);vm.answer=value;++vm.pushes;}
int bindings=0;
int indices[6]{},unreadSlot=-1;
bool LoadoutFlags(uintptr_t,uint32_t flag,bool& ok) {
    const int relative=static_cast<int>(flag)-10008256,slot=relative/16,bit=relative%16;
    ok=slot>=0&&slot<6&&slot!=unreadSlot;
    return ok&&(bit==0|| (bit<=10&&(indices[slot]&(1<<(bit-1)))));
}
void ParamTests() {
    using namespace startup;
    hksReadFlag=LoadoutFlags;
    uint8_t preset[sizeof kPresetRow],hero[sizeof kTarnishedHeroRow],armor[52]{};
    for(int r=0;r<=kLoadoutWeaponCount;++r)for(int l=0;l<=kLoadoutWeaponCount;++l){
        indices[0]=r;indices[1]=l;const auto c=ReadChoices();
        std::memcpy(preset,kPresetRow,sizeof preset);Check(PreparePreset(preset,51000,c));
        Check(Get(preset,4)==(r?kLoadoutWeapons[r-1]:11010000)+9000);
        const int left=l?kLoadoutWeapons[l-1]:-1;
        Check(Get(preset,12)==left+(left>=33000000&&left<35000000?9000:0));
        for(int i=0;i<sizeof preset;++i)if(!PresetMutable(i))Check(preset[i]==kPresetRow[i]);
    }
    for(int p=0;p<=10;++p)for(int s=0;s<=10;++s)for(int u=0;u<=10;++u){
        indices[3]=s;indices[4]=u;indices[5]=p;const auto c=ReadChoices();
        Check(c.skill==s&&c.ultimate==u&&c.passive==p);
        std::memcpy(preset,kPresetRow,sizeof preset);Check(PreparePreset(preset,51000,c));
        Check(Get(preset,0x124)==(p?49000+100*(p-1):Get(kPresetRow,0x124)));
        Check(Get(preset,0x4c)==(s?kSkillItem[s-1]:-1));Check(Get(preset,0x50)==(u?kUltimateItem[u-1]:-1));
        std::memcpy(hero,kTarnishedHeroRow,sizeof hero);Check(PrepareHero(hero,11,c));
        for(int i=0;i<sizeof hero;++i)if(!HeroMutable(i))Check(hero[i]==kTarnishedHeroRow[i]);
        Check(Get(hero,124)==(p?Get(kAllHeroRows[p-1],124):900000120));
        Put(armor,48,-1);Check(PrepareArmor(armor,6100100,c));Check(Get(armor,48)==(p?bodyEffects[p-1]:-1));
        Put(armor,48,-1);Check(PrepareArmor(armor,6100200,c));Check(Get(armor,48)==(p?armEffects[p-1]:-1));
    }
    for(int d=0;d<=kDormantCount;++d){indices[2]=d;auto c=ReadChoices();Put(armor,48,-1);Check(PrepareArmor(armor,6100300,c));Check(Get(armor,48)==(d?kDormantEffects[d-1]:-1));}
    auto c=ReadChoices();
    for(int set=6200000;set<=6240000;set+=10000)for(int slot=1;slot<4;++slot){Put(armor,48,-1);Check(PrepareArmor(armor,set+slot*100,c));}
    for(int slot=1;slot<4;++slot)for(int i=0;i<kArmorMenuCount[slot];++i){Put(armor,48,-1);Check(PrepareArmor(armor,kArmorMenuRows[slot][i],c));}
    Check(!PrepareArmor(armor,5000100,c));Check(!PrepareArmor(armor,8000100,c));
    Put(armor,48,123456);Check(!PrepareArmor(armor,6100100,c));Check(Get(armor,48)==123456);
    std::memcpy(preset,kPresetRow,sizeof preset);preset[0]^=1;Check(!PreparePreset(preset,51000,c));
    std::memcpy(hero,kTarnishedHeroRow,sizeof hero);hero[0]^=1;Check(!PrepareHero(hero,11,c));
    std::memcpy(preset,kPresetRow,sizeof preset);Check(!PreparePreset(preset,50000,c));
    std::memcpy(hero,kTarnishedHeroRow,sizeof hero);Check(!PrepareHero(hero,1,c));
    unreadSlot=0;c=ReadChoices();Check(!c.weaponsReady);Check(PreparePreset(preset,51000,c));Check(Get(preset,4)==Get(kPresetRow,4));
    unreadSlot=5;viewPassive=7;c=ReadChoices();Check(c.passive==7);
    unreadSlot=2;c=ReadChoices();Put(armor,48,-1);Check(!PrepareArmor(armor,6100300,c));unreadSlot=-1;
    indices[0]=indices[1]=indices[2]=indices[3]=indices[4]=indices[5]=1023;c=ReadChoices();
    Check(c.right==11019000&&c.left==-1&&c.dormant==-1&&c.skill==0&&c.ultimate==0&&c.passive==0);
    // Exercise the memory-protection path and output-reference preservation.
    std::memcpy(preset,kPresetRow,sizeof preset);
    struct Ref {int32_t id,pad;uint8_t* row;uint64_t tail[4];} ref{51000,123,preset,{12,34,56,78}};
    Apply(&ref,51000,0);Check(Get(preset,4)==11019000);Check(ref.pad==123&&ref.row==preset&&ref.tail[3]==78);
    Apply(nullptr,51000,0);ref.row=nullptr;Apply(&ref,51000,0);
}
int allocation[8]{45,10,25,33,60,10,10,15},levelSets=0;
bool statFlagsReady=true,statInitialized=true;
bool StatFlags(uintptr_t,uint32_t flag,bool& ok){
    ok=statFlagsReady;if(flag==10008200)return statInitialized;
    const int offset=static_cast<int>(flag)-10008128;
    if(offset<0||offset>=64){ok=false;return false;}
    return (allocation[offset/8]&(1<<(offset%8)))!=0;
}
void CalculateMock(uintptr_t,void* out,int level){Check(level==15);auto* bytes=static_cast<uint8_t*>(out);for(int s=0;s<8;++s)bytes[6+s]=static_cast<uint8_t>(allocation[s]);}
void SetLevelMock(uintptr_t data,int level){Check(level==15);++levelSets;for(int s=0;s<8;++s)*reinterpret_cast<int32_t*>(data+0x34+s*4)=allocation[s];}
void StatTests(){
    using namespace startup;hksReadFlag=StatFlags;
    for(int v=0;v<kHeroStatVectorCount;++v)for(int c=0;c<4;++c){
        uint8_t row[28];std::memcpy(row,kHeroDefaultRows[c],28);Check(PrepareStats(row,110000+c,kHeroStatVectors[v]));
        for(int s=0;s<8;++s)Check(row[6+s]==kHeroStatVectorRows[v][c][s]);
        Check(std::memcmp(row,kHeroDefaultRows[c],6)==0&&std::memcmp(row+14,kHeroDefaultRows[c]+14,14)==0);
        Check(PrepareStats(row,110000+c,allocation)); // Previously modified rows remain valid.
        row[0]^=1;Check(!PrepareStats(row,110000+c,allocation));Check(!PrepareStats(row,10000+c,allocation));
    }
    int got[8];Check(ReadStats(got)&&std::memcmp(got,allocation,sizeof got)==0);
    statFlagsReady=false;Check(!ReadStats(got));statFlagsReady=true;
    statInitialized=false;Check(ReadStats(got));for(int v:got)Check(v==26);statInitialized=true;
    uint8_t player[0x900]{};const auto data=reinterpret_cast<uintptr_t>(player);
    Put(player,0xe8,51000);player[0xc7]=11;Put(player,0x68,15);
    calculateStats=CalculateMock;setLevel=SetLevelMock;
    RefreshStats(data);Check(levelSets==1);for(int s=0;s<8;++s)Check(Get(player,0x34+s*4)==allocation[s]);
    RefreshStats(data);Check(levelSets==1);allocation[0]=40;allocation[1]=15;RefreshStats(data);Check(levelSets==2);
    Put(player,0xe8,50000);Put(player,0x34,0);RefreshStats(data);Check(levelSets==2&&Get(player,0x34)==0);
    Put(player,0xe8,51000);statFlagsReady=false;RefreshStats(data);Check(levelSets==2);statFlagsReady=true;
    Put(player,0x68,0);RefreshStats(data);Check(levelSets==2);RefreshStats(0);
}
bool swordActive=true, swordRowPresent=true;int forcedIcon=-1, packed=0;
uint8_t swordRow[0xc0]{};
bool SwordActive(void*) {return swordActive;}
void* SwordRow(void* ref,int32_t id) {
    const uint16_t icon=static_cast<uint16_t>(forcedIcon>=0?forcedIcon:id/100*100==60710000?10331:10330);
    std::memcpy(swordRow+0xbe,&icon,2);
    const uintptr_t row=swordRowPresent?reinterpret_cast<uintptr_t>(swordRow):0;
    std::memcpy(static_cast<uint8_t*>(ref)+8,&row,8);return ref;
}
void* SwordPack(void* output,int32_t icon) {
    ++packed;std::memset(output,0,0x40);static_cast<uint8_t*>(output)[0x38]=1;
    std::memcpy(static_cast<uint8_t*>(output)+0x3c,&icon,4);return output;
}
int HudOriginalMock(void* output,uint8_t first,uint8_t second,void* item,int state,void* data) {
    Check(first==17&&second==23&&item==reinterpret_cast<void*>(456)&&state==789&&data==reinterpret_cast<void*>(123));
    std::memset(output,0x61,0x160);return 8723;
}
void SwordHudTests() {
    using namespace executorHud;
    uintptr_t noManager=0;const auto oldBase=base;
    base=reinterpret_cast<uintptr_t>(&noManager)-kPlayerManager;original=HudOriginalMock;
    uint8_t forwarded[0x160]{};
    Check(Draw(forwarded,17,23,reinterpret_cast<void*>(456),789,reinterpret_cast<void*>(123))==8723);
    for(uint8_t byte:forwarded)Check(byte==0x61);base=oldBase;
    active=SwordActive;weaponRow=SwordRow;packIcon=SwordPack;viewSkill=8;
    uint8_t player[0x400]{},actorBytes[0x600]{},output[0x160],before[sizeof output];
    const uintptr_t data=reinterpret_cast<uintptr_t>(player),actor=reinterpret_cast<uintptr_t>(actorBytes);
    std::memcpy(actorBytes+0x5a0,&data,8);player[0xc7]=11;
    for(int family:{60700000,60710000})for(int level=0;level<100;++level){
        const int helper=family+level;std::memcpy(player+0x324,&helper,4);
        uint8_t saved[sizeof player];std::memcpy(saved,player,sizeof saved);
        std::memset(output,0xa5,sizeof output);std::memcpy(before,output,sizeof output);
        Check(Repair(output,data,actor));Check(output[0]==1);
        int icon=0;std::memcpy(&icon,output+0x44,4);Check(icon==(family==60700000?10330:10331));
        for(size_t i=1;i<sizeof output;++i)if(i<8||i>=0x48)Check(output[i]==before[i]);
        Check(!std::memcmp(saved,player,sizeof saved));
    }
    auto unchanged=[&](){std::memset(output,0xa5,sizeof output);std::memcpy(before,output,sizeof output);
        const int old=packed;Check(!Repair(output,data,actor));Check(packed==old);Check(!std::memcmp(output,before,sizeof output));};
    swordActive=false;unchanged();swordActive=true;
    viewSkill=0;unchanged();viewSkill=7;unchanged();viewSkill=8;
    player[0xc7]=8;unchanged();player[0xc7]=11;
    const uintptr_t wrong=data+1;std::memcpy(actorBytes+0x5a0,&wrong,8);unchanged();std::memcpy(actorBytes+0x5a0,&data,8);
    for(int id:{-1,60900014,11010014,0}){std::memcpy(player+0x324,&id,4);unchanged();}
    const int helper=60700014;std::memcpy(player+0x324,&helper,4);
    swordRowPresent=false;unchanged();swordRowPresent=true;
    forcedIcon=0;unchanged();forcedIcon=10331;unchanged();forcedIcon=-1;
    Check(!Repair(nullptr,data,actor));Check(!Repair(output,0,actor));Check(!Repair(output,data,0));
    std::printf("PASS: Executor HUD variants, upgrade levels, stowed/other-hero rejection and bounded output writes\n");
}
uintptr_t Register(uintptr_t state,const char* name,uintptr_t fn) {
    Check(state==123);
    if(bindings++==0){Check(std::strcmp(name,"env")==0);Check(fn==456);return 789;}
    Check(std::strcmp(name,"chrTarnishedLoadout")==0);Check(fn==reinterpret_cast<uintptr_t>(&HksLoadout));return 999;
}
}
int main() {
    hksReadFlag=ReadFlags;hksInteger=ReadInt;hksPushInteger=PushInt;hksRegister=Register;
    Check(RegisterEnvAndLoadout(123,"env",456)==789);Check(bindings==2);
    for(int role=3710;role<=3712;++role){
        flagSlot=role==3710?3:role==3711?4:5;
        for(int hero=0;hero<=10;++hero){
            viewSkill=viewUltimate=viewPassive=hero;
            flagsReady=false;Check(HksChosenHero(role)==(hero?hero:role==3712?1:11));
            flagsReady=true;selected=true;flagHero=hero;
            Check(HksChosenHero(role)==(hero?hero:role==3712?1:11));
            // Readable live choices override a different previous-session loadout.
            viewSkill=viewUltimate=viewPassive=10-hero;
            Check(HksChosenHero(role)==(hero?hero:role==3712?1:11));
            selected=false;Check(HksChosenHero(role)==(role==3712?1:11));selected=true;
        }
        viewSkill=viewUltimate=viewPassive=7;flagHero=1023;
        Check(HksChosenHero(role)==(role==3712?1:11));
        unreadBit=3;Check(HksChosenHero(role)==7);unreadBit=-1;
        flagHero=5;MockVm vm{role};Check(HksLoadout(reinterpret_cast<uintptr_t>(&vm))==1);Check(vm.answer==5&&vm.pushes==1);
    }
    Check(HksChosenHero(371)==11);Check(HksChosenHero(-1)==11);
    ParamTests();
    StatTests();
    SwordHudTests();
    std::printf("PASS: %d HKS and startup parameter checks (all weapon pairs and hero combinations, dormant powers, row ownership, unreadable flags, VM ABI)\n",checks);
}
