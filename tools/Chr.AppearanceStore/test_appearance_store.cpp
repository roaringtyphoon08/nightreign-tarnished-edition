#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "json_internal.h"
#include <fstream>
#include <iostream>
#include <cstring>
#include <thread>
#include <atomic>

using namespace chr::appearance;
using namespace chr::appearance::detail;
namespace {
unsigned checks=0;
void Check(bool ok,const char* message){++checks;if(!ok)throw std::runtime_error(message);}
template<class F>void Reject(F function){bool refused=false;try{function();}catch(const Error&){refused=true;}Check(refused,"Expected refusal");}
std::string Read(const std::filesystem::path& p){std::ifstream in(p,std::ios::binary);return {std::istreambuf_iterator<char>(in),{}};}
void Write(const std::filesystem::path& p,const std::string& x){std::ofstream out(p,std::ios::binary);out<<x;Check(out.good(),"Fixture write failed");}
Catalog Cat(){Catalog c;for(auto key:{"passive","skill","stance","ultimate"})c.options[key]={"wylder","guardian","raider","recluse"};c.commonWeapons={11010000,12000000};c.armorSlots={{6000100,"body"}};return c;}
Binding Bound(){return {"c:\\fakeaccount\\123\\chr_tarnished_test.sl2","123",std::nullopt};}
std::string Character(){return R"({"name":"Tarnished","passive":"wylder","skill":"guardian","stance":"raider","ultimate":"recluse","level15":{"vigor":50,"mind":25,"endurance":30,"strength":40,"dexterity":30,"intelligence":20,"faith":20,"arcane":10},"starter_weapon":11010000,"armor":null,"appearance":null})";}
std::array<std::uint8_t,288> Face(){std::array<std::uint8_t,288> f{};std::memcpy(f.data(),"FACE",4);f[4]=4;f[8]=32;f[9]=1;std::fill(f.begin()+0x2c,f.begin()+0xac,std::uint8_t{128});return f;}
ApplyAcknowledgement Ack(const Prepared& p){return {p.draft.transactionId,p.recordHash,p.draft.bindingHash,"synthetic-owned-world-epoch1",p.draft.expectedRevision,true};}
Prepared Prep(Store& s){return s.Prepare(s.Begin(Character(),Face(),'A',s.Read().revision));}
void Seal(Json& j,const char* key){j.object.erase(key);j.object[key]=Json::Text(Sha256(Dump(j)));}
void Reseal(Json& root){for(auto& r:root.object["slots"].array)if(r.kind!=Json::Null)Seal(r,"record_sha256");Seal(root,"integrity_sha256");}
void ParserTests(){
    Check(Sha256("")=="e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855","SHA empty");
    Check(Sha256("abc")=="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad","SHA abc");
    Check(CanonicalJson(" {\"z\":true, \"a\": [null, -2,\"\\u00e9\\ud83d\\ude00\\u007f\"]}")=="{\"a\":[null,-2,\"\\u00e9\\ud83d\\ude00\\u007f\"],\"z\":true}","Canonical Unicode");
    Check(CanonicalJson("\xef\xbb\xbf{}\n")=="{}","BOM");
    for(auto invalid:{"{\"a\":1,\"a\":2}","{\"a\":NaN}","[Infinity]","1.0","1e999","01","-","9223372036854775808","-9223372036854775809","{]","[1,]","true false","\"\\ud800\"","\"\\udc00\"","\"\\ud800\\u0000\"","\"\\x41\"","\"\n\"","{\"x\":1}junk"})Reject([&]{CanonicalJson(invalid);});
    for(auto invalid:{std::string("\"\xc0\x80\""),std::string("\"\xed\xa0\x80\""),std::string("\"\xf4\x90\x80\x80\""),std::string(33,'[')+std::string(33,']'),std::string(MaximumStoreBytes+1,' ')})Reject([&]{CanonicalJson(invalid);});
    for(auto blank:{std::string("\xc2\xa0"),std::string("\xe3\x80\x80"),std::string(" \xe2\x80\xaf ")})Reject([&]{HumanText(blank,32);});
    HumanText("\xc3\xa9 \xf0\x9f\x98\x80",3);Check(true,"Unicode length counts scalars, notUTF8bytes");
}
void FileTests(const std::filesystem::path& dir){
    auto file=dir/"native.json";Store store(file,Cat(),Bound());Check(store.Read().revision==0&&!std::filesystem::exists(file),"Read missing writes nothing");
    auto d=store.Begin(Character(),Face(),'A',0);auto p=store.Prepare(d);store.Cancel(d);Reject([&]{store.CommitAfterApply(p,Ack(p));});Check(!std::filesystem::exists(file),"Cancel writes nothing");
    p=Prep(store);auto wrong=Ack(p);wrong.applied=false;Reject([&]{store.CommitAfterApply(p,wrong);});
    for(int field=0;field<5;++field){wrong=Ack(p);if(field==0)wrong.transactionId="other";if(field==1)wrong.recordHash=std::string(64,'0');if(field==2)wrong.bindingHash=std::string(64,'0');if(field==3)++wrong.expectedRevision;if(field==4)wrong.applicationGeneration="";Reject([&]{store.CommitAfterApply(p,wrong);});}
    auto edited=p;edited.draft.recordJson+=' ';Reject([&]{store.CommitAfterApply(edited,Ack(edited));});
    auto first=store.CommitAfterApply(p,Ack(p));Check(first.revision==1,"First commit");const auto firstBytes=Read(file);auto firstRoot=Parser(first.json).Parse();const auto id=Text(Field(Field(firstRoot,"slots").array[0],"slot_id"));Reject([&]{store.CommitAfterApply(p,Ack(p));});
    Store a(file,Cat(),Bound()),b(file,Cat(),Bound());auto pa=Prep(a),pb=Prep(b);auto win=a.CommitAfterApply(pa,Ack(pa));Reject([&]{b.CommitAfterApply(pb,Ack(pb));});Check(Read(a.LastBackup())==firstBytes,"Exact old-byte backup");Check(b.Read().integrity==win.integrity,"Stale write preserved winner");
    // Any current byte content change invalidates even same-revision draft.
    p=Prep(store);auto modified=Parser(store.Read().json).Parse();modified.object["slots"].array[0].object["character"].object["name"]=Json::Text("External");Reseal(modified);Write(file,Dump(modified));Reject([&]{store.CommitAfterApply(p,Ack(p));});store.Cancel(p.draft);
    auto stable=Read(file);p=Prep(store);Write(file.wstring()+L".lock","other owner");Reject([&]{store.CommitAfterApply(p,Ack(p));});Check(Read(file)==stable&&Read(file.wstring()+L".lock")=="other owner","Existing lock retained");std::filesystem::remove(file.wstring()+L".lock");
    // Deny deletion of current file. Backup may complete, atomic replace must
    // fail with all old bytes intact; no test-only production write hooks.
    HANDLE held=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);Check(held!=INVALID_HANDLE_VALUE,"Hold current file");Reject([&]{store.CommitAfterApply(p,Ack(p));});CloseHandle(held);Check(Read(file)==stable,"Failed replace preserves old");Check(Read(store.LastBackup())==stable,"Failed replace retains verified backup");
    for(const auto& entry:std::filesystem::directory_iterator(dir))Check(entry.path().filename().wstring().find(L".pending-")==std::wstring::npos,"Temporary cleaned after refusal");
    auto recovery=store.CommitAfterApply(p,Ack(p));Check(recovery.revision==3,"Retry after resolved IO failure");Check(Text(Field(Field(Parser(recovery.json).Parse(),"slots").array[0],"slot_id"))==id,"UUID stable across edits");
    stable=Read(file);p=Prep(store);auto backup=std::filesystem::path(file.wstring()+L".backups")/("committed-v2-r3-"+Sha256(stable)+".json");Write(backup,"damaged");Reject([&]{store.CommitAfterApply(p,Ack(p));});Check(Read(file)==stable,"Damaged existing backup blocks replace");store.Cancel(p.draft);
    for(int field=0;field<3;++field){auto binding=Bound();if(field==0)binding.account="other";if(field==1)binding.savePath="c:\\fakeaccount\\123\\other.sl2";if(field==2)binding.nativeSlot="slot2";Store wrongStore(file,Cat(),binding);Reject([&]{wrongStore.Read();});}
    for(const auto& invalid:{std::string("{\"format_version\":1,\"revision\":0,\"slots\":[]}"),std::string("{\"format_version\":3}"),std::string("[]"),std::string("{\"revision\":0,\"revision\":1}"),stable.substr(0,stable.size()/2)}){Write(file,invalid);Reject([&]{store.Read();});Check(Read(file)==invalid,"Damaged bytes preserved");}Write(file,stable);
    for(int field=0;field<8;++field){auto j=Parser(stable).Parse();auto& record=j.object["slots"].array[0];if(field==0)record.object["slot_id"]=Json::Text("00000000-0000-0000-0000-000000000000");if(field==1)record.object["character"].object["name"]=Json::Text("");if(field==2)record.object["character"].object["appearance"].object["body_type"]=Json::Text("C");if(field==3)record.object["character"].object["starter_weapon"]=Json::Number(9);if(field==4)record.object["character"].object["level15"].object["vigor"]=Json::Number(51);if(field==5)j.object["slots"].array[1]=record;if(field==6)record.object["character"].object["unknown"]=Json{};if(field==7)j.object["revision"]=Json::Number(-1);Reseal(j);Write(file,Dump(j));Reject([&]{store.Read();});}Write(file,stable);
    auto j=Parser(stable).Parse();j.object["revision"]=Json::Number(MaximumRevision);Reseal(j);Write(file,Dump(j));Reject([&]{Prep(store);});Write(file,stable);
    Reject([&]{Store x(dir/"game.sl2",Cat(),Bound());});auto bad=Bound();bad.savePath="relative.sl2";Reject([&]{Store x(file,Cat(),bad);});bad=Bound();bad.savePath="C:\\Fake\\save.sl2";Reject([&]{Store x(file,Cat(),bad);});
    // Atomic writer lock makes exactly one independently prepared store win.
    auto race=dir/"race.json";Store r1(race,Cat(),Bound()),r2(race,Cat(),Bound());auto q1=Prep(r1),q2=Prep(r2);std::atomic<unsigned> succeeded{0},failed{0};auto job=[&](Store& s,const Prepared& q){try{s.CommitAfterApply(q,Ack(q));++succeeded;}catch(const Error&){++failed;}};std::thread t1(job,std::ref(r1),std::cref(q1)),t2(job,std::ref(r2),std::cref(q2));t1.join();t2.join();Check(succeeded==1&&failed==1&&r1.Read().revision==1,"Concurrent CAS has one winner");
    auto badFace=Face();badFace[4]=3;Reject([&]{store.Begin(Character(),badFace,'A',store.Read().revision);});Reject([&]{store.Begin(Character(),Face(),'X',store.Read().revision);});
}
void Interop(const std::filesystem::path& dir){
    auto file=dir/"python.json";auto source=Read(file);Store store(file,Cat(),Bound());auto before=store.Read();auto root=Parser(before.json).Parse();auto oldSlots=Field(root,"slots");Check(before.integrity==Text(Field(root,"integrity_sha256")),"Python hash parsed");auto character=Field(oldSlots.array[0],"character");character.object["name"]=Json::Text("Native \xc3\xa9 \xf0\x9f\x98\x80");character.object["starter_weapon"]=Json::Number(12000000);auto f=Face();f[0x42]=255;f[287]=37;
    auto p=store.Prepare(store.Begin(Dump(character),f,'B',before.revision));auto result=store.CommitAfterApply(p,Ack(p));Check(Read(store.LastBackup())==source,"Exact Python bytes backed up");auto after=Parser(result.json).Parse();for(std::size_t i=1;i<8;++i)Check(Dump(Field(after,"slots").array[i])==Dump(oldSlots.array[i]),"Other seven Python slots retained");
    Check(Text(Field(Field(after,"slots").array[0],"slot_id"))==Text(Field(oldSlots.array[0],"slot_id")),"Python slot UUID retained");Write(dir/"interop-result.json",result.json);
}
}
int wmain(int argc,wchar_t** argv){try{Check(argc==2,"Expected fresh test fixture directory");auto dir=std::filesystem::path(argv[1]);Check(std::filesystem::is_directory(dir),"Fixture directory missing");ParserTests();FileTests(dir);Interop(dir);std::cout<<"{\"passed\":true,\"checks\":"<<checks<<"}\n";return 0;}catch(const std::exception& e){std::cerr<<"check "<<checks<<": "<<e.what()<<"\n";return 1;}}
