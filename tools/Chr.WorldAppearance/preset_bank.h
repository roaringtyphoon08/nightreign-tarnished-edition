#pragma once
#include "save_controller.h"
#include "../Chr.AppearanceStore/json_internal.h"
#include <fstream>
#include <windows.h>

namespace chr::world::presets {
struct Character {
    AppearanceValue appearance{};
    // Chosen bit followed by ten index bits, matching the existing menus.
    std::array<uint16_t,4> armor{};
    std::array<uint16_t,6> loadout{};
    std::array<uint8_t,8> stats{};
};
using Bank=std::array<std::optional<Character>,8>;
inline bool Valid(const Character& c) noexcept {
    if(!world::Valid(c.appearance)||c.appearance.nameUnits>16)return false;
    int total=0;for(auto v:c.stats){if(v<10||v>99)return false;total+=v;}if(total>208)return false;
    constexpr int armorCounts[]{212,251,123,137},loadoutCounts[]{98,98,33,10,10,10};
    for(size_t i=0;i<4;++i)if(c.armor[i]>2047||(c.armor[i]>>1)>armorCounts[i])return false;
    for(size_t i=0;i<6;++i)if(c.loadout[i]>2047||(c.loadout[i]>>1)>loadoutCounts[i])return false;
    return true;
}
inline std::string Encode(const Character& c){
    appearance::detail::Require(Valid(c),"Invalid preset character");
    std::string bytes;for(auto b:c.appearance.face)bytes.push_back(static_cast<char>(b));
    bytes.push_back(static_cast<char>(c.appearance.bodyType));bytes.push_back(static_cast<char>(c.appearance.nameUnits));
    auto word=[&](uint16_t v){bytes.push_back(static_cast<char>(v));bytes.push_back(static_cast<char>(v>>8));};
    for(size_t i=0;i<16;++i)word(c.appearance.name[i]);
    for(auto v:c.armor)word(v);for(auto v:c.loadout)word(v);for(auto v:c.stats)bytes.push_back(static_cast<char>(v));
    constexpr char hex[]="0123456789abcdef";std::string out;for(unsigned char v:bytes){out+=hex[v>>4];out+=hex[v&15];}return out;
}
inline Character Decode(const std::string& hex){
    using namespace appearance::detail;Require(LowerHex(hex,700),"Invalid preset payload");
    size_t p=0;auto byte=[&](){auto n=[](char c){return c<='9'?c-'0':c-'a'+10;};const auto v=static_cast<uint8_t>(16*n(hex[p])+n(hex[p+1]));p+=2;return v;};
    auto word=[&](){auto lo=byte();return static_cast<uint16_t>(lo+(byte()<<8));};
    Character c{};for(auto& b:c.appearance.face)b=byte();c.appearance.bodyType=byte();c.appearance.nameUnits=byte();
    for(size_t i=0;i<16;++i)c.appearance.name[i]=word();for(auto& v:c.armor)v=word();for(auto& v:c.loadout)v=word();for(auto& v:c.stats)v=byte();
    Require(Valid(c),"Invalid preset values");return c;
}
inline std::string Serialize(const Bank& bank,const std::string& binding){
    using namespace appearance::detail;std::vector<Json> slots;
    for(const auto& c:bank)slots.push_back(c?Json::Text(Encode(*c)):Json{});
    auto root=Json::Dict({{"version",Json::Number(1)},{"catalog",Json::Text("armor004-loadout015")},{"binding",Json::Text(binding)},{"slots",Json::List(slots)}});
    root.object["sha256"]=Json::Text(appearance::Sha256(Dump(root)));return Dump(root);
}
inline Bank Parse(const std::string& text,const std::string& binding){
    using namespace appearance::detail;Require(text.size()<16384,"Preset bank too large");auto root=Parser(text).Parse();
    const auto hash=Text(Field(root,"sha256"));root.object.erase("sha256");Require(hash==appearance::Sha256(Dump(root)),"Preset integrity failed");
    Require(Field(root,"version").integer==1&&Text(Field(root,"catalog"))=="armor004-loadout015"&&Text(Field(root,"binding"))==binding,"Preset binding/version mismatch");
    const auto& slots=Field(root,"slots");Require(slots.kind==Json::Array&&slots.array.size()==8,"Expected eight presets");Bank bank{};
    for(size_t i=0;i<8;++i)if(slots.array[i].kind!=Json::Null)bank[i]=Decode(Text(slots.array[i]));return bank;
}
inline Bank Read(const std::filesystem::path& path,const std::string& binding){
    if(!std::filesystem::exists(path))return {};
    appearance::detail::Require(std::filesystem::file_size(path)<16384,"Preset bank too large");
    std::ifstream file(path,std::ios::binary);appearance::detail::Require(file.good(),"Cannot read preset bank");
    std::string text((std::istreambuf_iterator<char>(file)),std::istreambuf_iterator<char>());return Parse(text,binding);
}
inline void Write(const std::filesystem::path& path,const Bank& bank,const std::string& binding){
    const auto text=Serialize(bank,binding);const auto temp=path.wstring()+L".tmp",backup=path.wstring()+L".bak";
    HANDLE file=CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    appearance::detail::Require(file!=INVALID_HANDLE_VALUE,"Cannot prepare preset bank");DWORD written=0;
    const bool ok=WriteFile(file,text.data(),static_cast<DWORD>(text.size()),&written,nullptr)&&written==text.size()&&FlushFileBuffers(file);
    CloseHandle(file);appearance::detail::Require(ok,"Cannot flush preset bank");
    if(std::filesystem::exists(path))appearance::detail::Require(CopyFileW(path.c_str(),backup.c_str(),FALSE)!=FALSE,"Cannot back up preset bank");
    appearance::detail::Require(MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=FALSE,"Cannot replace preset bank");
}
}
