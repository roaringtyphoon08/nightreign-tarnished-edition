#include "preset_bank.h"
#include <cstdio>
#include <cstdlib>
namespace p=chr::world::presets;
int checks=0;
void Check(bool v){++checks;if(!v){std::printf("FAIL %d\n",checks);std::exit(1);}}
template<class F>void Refused(F f){bool failed=false;try{f();}catch(...){failed=true;}Check(failed);}
int main(){
    p::Character c{};const uint8_t header[]{'F','A','C','E',4,0,0,0,32,1,0,0};std::memcpy(c.appearance.face.data(),header,12);
    c.appearance.name[0]=u'A';c.appearance.nameUnits=1;for(auto& s:c.stats)s=26;
    c.armor={3,5,7,9};c.loadout={27,1,7,11,21,9};Check(p::Valid(c));
    p::Bank bank{};for(auto& slot:p::Parse(p::Serialize(bank,"one"),"one"))Check(!slot);
    for(int i=0;i<8;++i){c.appearance.face[40]=static_cast<uint8_t>(i);c.appearance.bodyType=i%2;c.appearance.name[0]=static_cast<char16_t>(u'A'+i);bank[i]=c;}
    const auto text=p::Serialize(bank,"one");auto read=p::Parse(text,"one");for(int i=0;i<8;++i)Check(p::Encode(*read[i])==p::Encode(*bank[i]));
    Refused([&]{p::Parse(text,"two");});auto damaged=text;damaged[damaged.size()/2]^=1;Refused([&]{p::Parse(damaged,"one");});
    Refused([&]{p::Parse(text.substr(0,30),"one");});Refused([&]{p::Decode("deadbeef");});
    auto bad=c;bad.stats[0]=99;Check(!p::Valid(bad));bad=c;bad.loadout[5]=2047;Check(!p::Valid(bad));bad=c;bad.armor[0]=2047;Check(!p::Valid(bad));
    bad=c;bad.appearance.face[0]=0;Check(!p::Valid(bad));bad=c;bad.appearance.nameUnits=17;Check(!p::Valid(bad));
    const std::filesystem::path file="preset-bank-test.json";
    Check(!std::filesystem::exists(file));Check(!p::Read(file,"one")[0]);p::Write(file,bank,"one");Check(p::Serialize(p::Read(file,"one"),"one")==text);
    bank[3]=std::nullopt;p::Write(file,bank,"one");Check(!p::Read(file,"one")[3]);Check(p::Read(file.wstring()+L".bak","one")[3].has_value());
    Refused([&]{p::Read(file,"other-slot");});Check(p::Read(file,"one")[0].has_value());
    std::printf("PASS: %d preset persistence checks: eight distinct full snapshots, round-trip, overwrite backup, empty slots, corruption, range validation and save isolation\n",checks);
}
