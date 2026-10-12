// Game callbacks exchange bounded snapshots under worldLock. The existing
// renderer worker owns bank I/O; SaveController owns appearance application.
namespace preset=chr::world::presets;
auto presetReadFlag=&chr::world::flags::Read;
auto presetWriteFlag=&chr::world::flags::Write;
constexpr uint32_t PresetPending=10008448,PresetSlotBits=10008449,PresetSave=10008452,PresetResult=10008453,PresetOccupied=10008456;
preset::Bank presetBank{};
uint32_t presetSaveIdentity=0;
bool presetReady=false,presetRefused=false,presetFlagsPublished=false;
int presetStage=0,presetIndex=0,presetResult=3; // 0 idle,1 save queued,2 worker,3 applying,4 done
preset::Character presetRequest{};
uint64_t presetOwnerGeneration=0;
uint64_t presetEpoch=0;
int64_t presetRevision=0;
std::filesystem::path PresetPath(uint32_t slot){wchar_t name[64];swprintf_s(name,L"presets-slot-%04x.json",slot);return std::filesystem::path(chr::storage::Data().sidecar).parent_path()/name;}
std::string PresetBinding(uint32_t slot){return chr::appearance::Sha256(std::string(chr::storage::Data().save)+"|"+chr::storage::Data().account+"|"+std::to_string(slot));}
bool PresetReadBits(uint32_t first,int count,uint16_t& out) noexcept {
    out=0;for(int bit=0;bit<count;++bit){bool ok=true;if(presetReadFlag(base,first+bit,ok))out|=1u<<bit;if(!ok)return false;}return true;
}
bool PresetWriteBits(uint32_t first,int count,uint16_t value) noexcept {
    for(int bit=0;bit<count;++bit)if(!presetWriteFlag(base,first+bit,(value&(1u<<bit))!=0))return false;return true;
}
bool PresetCaptureBuild(preset::Character& c) noexcept {
    for(int s=0;s<4;++s)if(!PresetReadBits(10008000+s*16,11,c.armor[s]))return false;
    for(int s=0;s<6;++s)if(!PresetReadBits(10008256+s*16,11,c.loadout[s]))return false;
    bool ok=true;const bool initialized=presetReadFlag(base,10008200,ok);if(!ok)return false;
    for(int s=0;s<8;++s){uint16_t v=26;if(initialized&&!PresetReadBits(10008128+s*8,7,v))return false;c.stats[s]=static_cast<uint8_t>(v);}
    return preset::Valid(c);
}
bool PresetRestoreBuild(const preset::Character& c) noexcept {
    // Check the entire storage block before making any changes on this thread.
    preset::Character before=c;if(!PresetCaptureBuild(before))return false;
    for(int s=0;s<4;++s)if(!PresetWriteBits(10008000+s*16,11,c.armor[s]))return false;
    for(int s=0;s<6;++s){
        // Never-chosen Dormant Power must clear a previous preset's effect.
        const uint16_t value=s==2&&!(c.loadout[s]&1)?1:c.loadout[s];
        if(!PresetWriteBits(10008256+s*16,11,value))return false;
    }
    int total=0;for(int s=0;s<8;++s){total+=c.stats[s];if(!PresetWriteBits(10008128+s*8,7,c.stats[s]))return false;}
    if(!PresetWriteBits(10008192,8,static_cast<uint16_t>(208-total))||!PresetWriteBits(10008200,1,1)||!PresetWriteBits(10008216,1,0))return false;
#ifdef CHR_WORLD_HERO_STATS
    chr::world::stats::ReloadChoices();
#endif
    return true;
}
void WorldPresetWorker() noexcept {
    uint32_t slot;bool load=false,save=false;int index=0;preset::Character request{};
    {WorldGuard guard;slot=worldSlot;if(!slot)return;
        if(slot!=presetSaveIdentity){presetSaveIdentity=slot;presetReady=false;presetRefused=false;presetFlagsPublished=false;presetStage=0;load=true;}
        else if(presetStage==1){presetStage=2;save=true;index=presetIndex;request=presetRequest;}
    }
    if(load){
        preset::Bank bank{};bool good=true;
        try{bank=preset::Read(PresetPath(slot),PresetBinding(slot));}catch(...){good=false;Log("Preset bank refused; original file preserved");}
        WorldGuard guard;if(slot==presetSaveIdentity){presetBank=bank;presetReady=true;presetRefused=!good;}return;
    }
    if(save){
        preset::Bank bank;{WorldGuard guard;bank=presetBank;}bank[index]=request;bool good=true;
        try{preset::Write(PresetPath(slot),bank,PresetBinding(slot));}catch(...){good=false;Log("Preset save failed; previous bank preserved");}
        WorldGuard guard;if(slot!=presetSaveIdentity)return;
        if(good)presetBank=bank;presetResult=good?0:3;presetStage=4;
        char line[100];sprintf_s(line,"Preset save: character=%04x slot=%d success=%d",slot,index+1,good);Log(line);
    }
}
void WorldPresetTick(const WorldOwner& input,const saveworld::AppearanceValue& actual) noexcept {
    WorldGuard guard;
    if(!presetReady||!worldHasSource||worldEditing||worldSlot!=presetSaveIdentity||chr::world::slot::Current()!=worldSlot)return;
    if(input.actor!=worldOwner.actor||input.data!=worldOwner.worldData)return;
    if(!presetFlagsPublished){
        if(!PresetWriteBits(PresetPending,1,0))return;
        presetFlagsPublished=true;
    }
    for(int i=0;i<8;++i)PresetWriteBits(PresetOccupied+i,1,presetBank[i]?1:0);
    if(presetStage==3){
        uint16_t pending=0;if(PresetReadBits(PresetPending,1,pending)&&!pending&&worldController->Cancel(presetEpoch)){presetResult=3;presetStage=4;}
        const auto status=worldController->GetStatus();
        if(worldOwner.actorGeneration!=presetOwnerGeneration||status.phase==saveworld::Phase::Fault){presetResult=3;presetStage=4;}
        else if(status.phase==saveworld::Phase::Idle){
            presetResult=status.revision>presetRevision&&PresetRestoreBuild(presetRequest)?1:3;presetStage=4;
            char line[100];sprintf_s(line,"Preset load: character=%04x slot=%d result=%d",worldSlot,presetIndex+1,presetResult);Log(line);
        }
    }
    if(presetStage==4){
        if(PresetWriteBits(PresetResult,2,static_cast<uint16_t>(presetResult))&&PresetWriteBits(PresetPending,1,0))presetStage=0;
        return;
    }
    if(presetStage)return;
    uint16_t pending=0;if(!PresetReadBits(PresetPending,1,pending)||!pending)return;
    uint16_t index=0,save=0;
    if(!PresetReadBits(PresetSlotBits,3,index)||!PresetReadBits(PresetSave,1,save))return;
    presetIndex=index;
    if(presetRefused||!chr::world::hero::InHub()||worldController->GetStatus().phase!=saveworld::Phase::Idle){presetResult=3;presetStage=4;return;}
    if(save){
        presetRequest={};presetRequest.appearance=actual;
        if(!PresetCaptureBuild(presetRequest)){presetResult=3;presetStage=4;return;}
        presetStage=1;return;
    }
    if(!presetBank[index]){presetResult=2;presetStage=4;return;}
    presetRequest=*presetBank[index];presetRevision=worldController->GetStatus().revision;presetOwnerGeneration=worldOwner.actorGeneration;
    if(worldEditorSerial==UINT64_MAX){presetResult=3;presetStage=4;return;}
    const auto epoch=++worldEditorSerial;presetEpoch=epoch;
    if(!worldController->OpenEditor(epoch,worldOwner,actual)){presetResult=3;presetStage=4;return;}
    if(!worldController->CloseEditor(epoch,2,worldOwner,presetRequest.appearance)){worldController->Cancel(epoch);presetResult=3;presetStage=4;return;}
    presetStage=3;worldStateDirty.store(1,std::memory_order_release);
}
