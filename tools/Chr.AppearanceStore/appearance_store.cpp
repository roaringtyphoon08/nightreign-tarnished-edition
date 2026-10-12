#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#include "json_internal.h"
#include <algorithm>
#include <cstring>
#include <limits>
#include <vector>
#pragma comment(lib,"bcrypt.lib")

namespace chr::appearance {
using namespace detail;
namespace {
constexpr const char* StatNames[]{"vigor","mind","endurance","strength","dexterity","intelligence","faith","arcane"};
constexpr const char* Categories[]{"passive","skill","stance","ultimate"};
struct Handle {HANDLE h=INVALID_HANDLE_VALUE;explicit Handle(HANDLE x):h(x){}~Handle(){if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);}Handle(const Handle&)=delete;};
void WinCheck(bool yes,const char* message){if(!yes)throw Error(std::string(message)+"; Windows error "+std::to_string(GetLastError()));}
std::string Hex(const unsigned char* p,std::size_t n){constexpr char h[]="0123456789abcdef";std::string s;s.reserve(n*2);for(std::size_t i=0;i<n;++i){s+=h[p[i]>>4];s+=h[p[i]&15];}return s;}
std::string RandomId(){std::array<unsigned char,16> b{};Require(BCryptGenRandom(nullptr,b.data(),static_cast<ULONG>(b.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)==0,"UUID random source failed");b[6]=(b[6]&15)|0x40;b[8]=(b[8]&63)|0x80;auto x=Hex(b.data(),b.size());return x.substr(0,8)+"-"+x.substr(8,4)+"-"+x.substr(12,4)+"-"+x.substr(16,4)+"-"+x.substr(20);}
Json Parse(const std::string& s){return Parser(s).Parse();}
void Seal(Json& j,const char* key){j.object.erase(key);j.object[key]=Json::Text(Sha256(Dump(j)));}
void HashCheck(const Json& j,const char* key){auto hash=Text(Field(j,key));Require(LowerHex(hash,64),"Malformed integrity hash");auto copy=j;copy.object.erase(key);Require(Sha256(Dump(copy))==hash,"Integrity mismatch; preserve file and inspect verified backup");}
void ValidateAppearance(const Json& j){
    Keys(j,{"schema_version","encoding","face_hex","body_type"});Number(Field(j,"schema_version"),1,1);
    Require(Text(Field(j,"encoding"))=="face-v4-hex","Unsupported appearance encoding");
    const auto hex=Text(Field(j,"face_hex"));Require(LowerHex(hex,576),"FACE must contain576 lowercase hex digits");
    Require(hex.substr(0,24)=="464143450400000020010000","Unsupported FACE magic/version/size");
    auto body=Text(Field(j,"body_type"));Require(body=="A"||body=="B","Body type must be A or B");
}
void ValidateCharacter(const Json& j,const Catalog& catalog,bool active){
    Keys(j,{"name","passive","skill","stance","ultimate","level15","starter_weapon","armor","appearance"});HumanText(Text(Field(j,"name")),32);
    for(auto key:Categories){auto it=catalog.options.find(key);Require(it!=catalog.options.end()&&it->second.count(Text(Field(j,key))),std::string("Unsupported build choice: ")+key);}
    const auto& stats=Field(j,"level15");Keys(stats,{"vigor","mind","endurance","strength","dexterity","intelligence","faith","arcane"});std::int64_t total=0;for(auto key:StatNames)total+=Number(Field(stats,key),1,99);Require(total==225,"Level15 stats must total225");
    Require(catalog.commonWeapons.count(Number(Field(j,"starter_weapon"),0,INT32_MAX))==1,"Unsupported common starter weapon");
    const auto& armor=Field(j,"armor");if(armor.kind!=Json::Null){Keys(armor,{"head","body","arms","legs"});for(auto key:{"head","body","arms","legs"}){const auto& v=Field(armor,key);if(v.kind!=Json::Null){auto id=Number(v,0,INT32_MAX);auto it=catalog.armorSlots.find(id);Require(it!=catalog.armorSlots.end()&&it->second==key,"Unsupported armor slot/item");}}}
    const auto& appearance=Field(j,"appearance");if(appearance.kind!=Json::Null){Require(active,"Only slot1 supports appearance");ValidateAppearance(appearance);}
}
Json BindingJson(const Binding& binding){
    HumanText(binding.savePath,32760);HumanText(binding.account,256);if(binding.nativeSlot)HumanText(*binding.nativeSlot,256);
    // Accept the established Python-canonical lexical spelling. Avoid changing
    // account/path identity by resolving it or opening the native save here.
    const auto& p=binding.savePath;Require(p.find('/')==std::string::npos&&p.rfind("\\\\?\\",0)!=0&&p.rfind("\\\\.\\",0)!=0,"Binding path must use canonical Windows spelling");
    const bool drive=p.size()>3&&p[0]>='a'&&p[0]<='z'&&p[1]==':'&&p[2]=='\\';
    const bool unc=p.size()>4&&p.rfind("\\\\",0)==0;Require(drive||unc,"Binding path must be absolute");
    for(char c:p)Require(!(c>='A'&&c<='Z'),"Binding path must be canonical lower case");
    Require(p.find(':',drive?2:0)==std::string::npos,"Binding alternate streams refused");
    std::size_t start=drive?3:2,components=0;while(start<p.size()){auto end=p.find('\\',start);if(end==std::string::npos)end=p.size();auto part=p.substr(start,end-start);Require(!part.empty()&&part!="."&&part!="..","Binding path is not canonical/resolved");++components;start=end+1;}
    Require(!unc||components>=3,"UNC binding needs server/share/file");Require(p.back()!='\\',"Binding must name a save file");
    return Json::Dict({{"schema_version",Json::Number(1)},{"game",Json::Text("nightreign")},{"save_path",Json::Text(p)},{"account",Json::Text(binding.account)},{"native_slot",binding.nativeSlot?Json::Text(*binding.nativeSlot):Json{}}});
}
void ValidateRoot(const Json& j,const Catalog& catalog,const std::string& binding){
    if(j.kind==Json::Object){auto it=j.object.find("format_version");if(it!=j.object.end()&&it->second.kind==Json::Integer&&it->second.integer==1)throw Error("Development v1 requires explicit Python copy migration into fresh v2 sidecar; no mutation performed");}
    Keys(j,{"format_version","revision","save_binding","slots","integrity_sha256"});Number(Field(j,"format_version"),2,2);Number(Field(j,"revision"),0,MaximumRevision);
    Require(Dump(Field(j,"save_binding"))==binding,"Save binding mismatch; no automatic rebinding");
    const auto& slots=Field(j,"slots");Require(slots.kind==Json::Array&&slots.array.size()==8,"Expected eight-slot envelope");std::set<std::string> ids;
    for(std::size_t i=0;i<8;++i){const auto& record=slots.array[i];if(record.kind==Json::Null)continue;Keys(record,{"slot_id","character","record_sha256"});auto id=Text(Field(record,"slot_id"));Uuid(id);Require(ids.insert(id).second,"Duplicate slot UUID");ValidateCharacter(Field(record,"character"),catalog,i==0);HashCheck(record,"record_sha256");}HashCheck(j,"integrity_sha256");
}
Json Empty(const std::string& binding){auto j=Json::Dict({{"format_version",Json::Number(2)},{"revision",Json::Number(0)},{"save_binding",Parse(binding)},{"slots",Json::List(std::vector<Json>(8))}});Seal(j,"integrity_sha256");return j;}
Snapshot Snap(const Json& j){return {Dump(j),Text(Field(j,"integrity_sha256")),Number(Field(j,"revision"),0,MaximumRevision)};}
bool Same(const Draft& a,const Draft& b){return a.transactionId==b.transactionId&&a.bindingHash==b.bindingHash&&a.baseIntegrity==b.baseIntegrity&&a.recordJson==b.recordJson&&a.expectedRevision==b.expectedRevision;}
void RegularPath(const std::filesystem::path& path){
    auto ext=path.extension().wstring();std::transform(ext.begin(),ext.end(),ext.begin(),[](wchar_t c){return static_cast<wchar_t>(c>=L'A'&&c<=L'Z'?c+32:c);});Require(ext==L".json","Sidecar must be .json, never SL2");
    for(auto p=path;!p.empty();){auto attrs=GetFileAttributesW(p.c_str());if(attrs!=INVALID_FILE_ATTRIBUTES){Require(!(attrs&FILE_ATTRIBUTE_REPARSE_POINT),"Sidecar reparse path refused");if(p==path)Require(!(attrs&FILE_ATTRIBUTE_DIRECTORY),"Sidecar is not a file");}else{auto e=GetLastError();Require(e==ERROR_FILE_NOT_FOUND||e==ERROR_PATH_NOT_FOUND,"Cannot inspect sidecar path");}auto parent=p.parent_path();if(parent==p)break;p=parent;}
}
std::string ReadFile(const std::filesystem::path& path){
    RegularPath(path);Handle h(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));WinCheck(h.h!=INVALID_HANDLE_VALUE,"Open sidecar failed");LARGE_INTEGER size{};WinCheck(GetFileSizeEx(h.h,&size)!=0,"Read sidecar size failed");Require(size.QuadPart>=0&&size.QuadPart<=static_cast<LONGLONG>(MaximumStoreBytes),"Sidecar exceeds1MiB");std::string bytes(static_cast<std::size_t>(size.QuadPart),'\0');DWORD got=0;if(!bytes.empty())WinCheck(::ReadFile(h.h,bytes.data(),static_cast<DWORD>(bytes.size()),&got,nullptr)&&got==bytes.size(),"Read complete sidecar failed");return bytes;
}
struct FileLock {
    std::filesystem::path path;HANDLE handle=INVALID_HANDLE_VALUE;
    explicit FileLock(const std::filesystem::path& target):path(target.wstring()+L".lock"){
        RegularPath(target);std::filesystem::create_directories(target.parent_path());
        handle=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        WinCheck(handle!=INVALID_HANDLE_VALUE,"Sidecar locked; inspect owner before explicit recovery");
    }
    ~FileLock(){if(handle!=INVALID_HANDLE_VALUE){CloseHandle(handle);DeleteFileW(path.c_str());}}
};
void AtomicWrite(const std::filesystem::path& target,const std::string& raw){
    RegularPath(target);Require(raw.size()<=MaximumStoreBytes,"Sidecar exceeds1MiB");auto id=RandomId();auto temp=std::filesystem::path(target.wstring()+L".pending-"+std::wstring(id.begin(),id.end()));
    try{{Handle h(CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_WRITE_THROUGH,nullptr));WinCheck(h.h!=INVALID_HANDLE_VALUE,"Create temporary failed");DWORD written=0;WinCheck(WriteFile(h.h,raw.data(),static_cast<DWORD>(raw.size()),&written,nullptr)&&written==raw.size(),"Write temporary failed");WinCheck(FlushFileBuffers(h.h)!=0,"Flush temporary failed");}
        WinCheck(MoveFileExW(temp.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0,"Atomic sidecar replacement failed");
    }catch(...){DeleteFileW(temp.c_str());throw;}
}
std::filesystem::path Backup(const std::filesystem::path& target,const std::string& raw,std::int64_t revision){
    auto dir=std::filesystem::path(target.wstring()+L".backups");auto filename="committed-v2-r"+std::to_string(revision)+"-"+Sha256(raw)+".json";auto path=dir/filename;RegularPath(path);std::filesystem::create_directories(dir);
    if(!std::filesystem::exists(path))AtomicWrite(path,raw);
    Require(ReadFile(path)==raw,"Existing backup damaged; primary was not replaced");return path;
}
}

std::string Sha256(const std::string& bytes){
    Require(bytes.size()<=MaximumStoreBytes,"Hash input exceeds bounded sidecar size");BCRYPT_ALG_HANDLE algorithm=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;
    Require(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)==0,"SHA256 provider failed");
    std::array<unsigned char,32> result{};bool ok=BCryptCreateHash(algorithm,&hash,nullptr,0,nullptr,0,0)==0;
    if(ok)ok=BCryptHashData(hash,reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data())),static_cast<ULONG>(bytes.size()),0)==0;
    if(ok)ok=BCryptFinishHash(hash,result.data(),static_cast<ULONG>(result.size()),0)==0;
    if(hash)BCryptDestroyHash(hash);BCryptCloseAlgorithmProvider(algorithm,0);Require(ok,"SHA256 computation failed");return Hex(result.data(),result.size());
}
std::string CanonicalJson(const std::string& json){auto result=Dump(Parse(json));Require(result.size()<=MaximumStoreBytes,"Canonical JSON exceeds1MiB");return result;}
Store::Store(std::filesystem::path path,Catalog catalog,Binding binding):path_(std::filesystem::absolute(path).lexically_normal()),catalog_(std::move(catalog)),bindingJson_(Dump(BindingJson(binding))){RegularPath(path_);for(auto key:Categories)Require(catalog_.options.count(key)==1&&!catalog_.options.at(key).empty(),"Missing catalog category");Require(!catalog_.commonWeapons.empty(),"Missing starter catalog");}
Snapshot Store::ReadUnlocked(){RegularPath(path_);if(!std::filesystem::exists(path_))return Snap(Empty(bindingJson_));auto j=Parse(ReadFile(path_));ValidateRoot(j,catalog_,bindingJson_);return Snap(j);}
Snapshot Store::Read(){std::lock_guard<std::mutex> guard(mutex_);return ReadUnlocked();}
void Store::RequireDraft(const Draft& d)const{Require(draft_.has_value()&&Same(d,*draft_),"Draft cancelled, altered, stale or from another store");}
Draft Store::Begin(const std::string& characterJson,const std::array<std::uint8_t,FaceBytes>& face,char bodyType,std::int64_t expected){
    std::lock_guard<std::mutex> guard(mutex_);Require(!draft_,"Cancel or finish existing draft first");Require(expected>=0&&expected<MaximumRevision,"Revision invalid/exhausted");Require(bodyType=='A'||bodyType=='B',"Body type invalid");
    auto current=ReadUnlocked();Require(current.revision==expected,"Stale revision; reload profile");auto character=Parse(characterJson);
    Require(character.kind==Json::Object,"Expected character object");character.object["appearance"]=Json::Dict({{"schema_version",Json::Number(1)},{"encoding",Json::Text("face-v4-hex")},{"face_hex",Json::Text(Hex(face.data(),face.size()))},{"body_type",Json::Text(std::string(1,bodyType))}});ValidateCharacter(character,catalog_,true);
    auto root=Parse(current.json);const auto& old=Field(root,"slots").array[0];auto record=Json::Dict({{"slot_id",old.kind==Json::Null?Json::Text(RandomId()):Field(old,"slot_id")},{"character",std::move(character)}});Seal(record,"record_sha256");
    Draft d{RandomId(),Sha256(bindingJson_),current.integrity,Dump(record),expected};draft_=d;return d;
}
Prepared Store::Prepare(const Draft& d){std::lock_guard<std::mutex> guard(mutex_);RequireDraft(d);auto current=ReadUnlocked();Require(current.revision==d.expectedRevision&&current.integrity==d.baseIntegrity,"Profile changed during editing; cancel and reload");Prepared p{d,Text(Field(Parse(d.recordJson),"record_sha256"))};prepared_=p;return p;}
void Store::Cancel(const Draft& d){std::lock_guard<std::mutex> guard(mutex_);RequireDraft(d);draft_.reset();prepared_.reset();}
Snapshot Store::CommitAfterApply(const Prepared& p,const ApplyAcknowledgement& ack){
    std::lock_guard<std::mutex> guard(mutex_);Require(prepared_&&Same(p.draft,prepared_->draft)&&p.recordHash==prepared_->recordHash,"Draft not prepared/current");RequireDraft(p.draft);
    Require(ack.applied&&ack.transactionId==p.draft.transactionId&&ack.recordHash==p.recordHash&&ack.bindingHash==p.draft.bindingHash&&ack.expectedRevision==p.draft.expectedRevision,"Missing/mismatched successful actual-apply acknowledgement");HumanText(ack.applicationGeneration,256);
    FileLock lock(path_);auto current=ReadUnlocked();Require(current.revision==p.draft.expectedRevision&&current.integrity==p.draft.baseIntegrity,"Profile changed before commit; restore actor/cancel/reload");Require(current.revision<MaximumRevision,"Revision exhausted");
    auto root=Parse(current.json);root.object["slots"].array[0]=Parse(p.draft.recordJson);root.object["revision"]=Json::Number(current.revision+1);Seal(root,"integrity_sha256");ValidateRoot(root,catalog_,bindingJson_);auto result=Snap(root);
    if(std::filesystem::exists(path_))lastBackup_=Backup(path_,ReadFile(path_),current.revision);
    AtomicWrite(path_,result.json+"\n");draft_.reset();prepared_.reset();return result;
}
std::filesystem::path Store::LastBackup(){std::lock_guard<std::mutex> guard(mutex_);return lastBackup_;}
}
