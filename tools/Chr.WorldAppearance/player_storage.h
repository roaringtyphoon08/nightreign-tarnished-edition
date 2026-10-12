#pragma once
// Shared by both custom DLLs. No developer account, profile or save is embedded.
#include <windows.h>
#include <shlobj.h>
#include <filesystem>
#include <string>
#include <mutex>
#include <memory>
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"ole32.lib")

namespace chr::storage {
struct Paths {
    std::filesystem::path sidecar, relics, loadout;
    std::string save, account;
};
inline Paths paths;
inline std::mutex initialization;
inline bool ready=false;
inline const Paths& Data() noexcept {return paths;}
inline bool AccountName(const std::wstring& name) noexcept {
    if(name.size()!=17)return false;
    for(wchar_t c:name)if(c<L'0'||c>L'9')return false;
    return true;
}
inline bool SaveName(const std::wstring& name) noexcept {
    if(name.size()<9||name.size()>64||name.rfind(L"CHR_",0)!=0||name.compare(name.size()-4,4,L".sl2")!=0)return false;
    for(size_t i=4;i<name.size()-4;++i){wchar_t c=name[i];
        if(!((c>=L'A'&&c<=L'Z')||(c>=L'a'&&c<=L'z')||(c>=L'0'&&c<=L'9')||c==L'_'||c==L'-'))return false;}
    return true;
}
inline bool PlainDirectory(const std::filesystem::path& path) noexcept {
    const auto flags=GetFileAttributesW(path.c_str());
    return flags!=INVALID_FILE_ATTRIBUTES&&(flags&FILE_ATTRIBUTE_DIRECTORY)&&!(flags&FILE_ATTRIBUTE_REPARSE_POINT);
}
inline bool MakeDirectory(const std::filesystem::path& path) noexcept {
    if(!CreateDirectoryW(path.c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)return false;
    return PlainDirectory(path);
}
// Refuse redirected subdirectories and ambiguous accounts; never select the
// first arbitrary save. A launcher may explicitly select an existing account.
inline bool Resolve(const std::filesystem::path& roaming,const std::wstring& selected,
                    const std::wstring& save,Paths& output) noexcept {
    output={};
    try {
        if(!roaming.is_absolute()||!PlainDirectory(roaming)||!SaveName(save))return false;
        const auto game=roaming/L"Nightreign";
        if(!PlainDirectory(game))return false;
        std::wstring account=selected;
        if(!account.empty()){if(!AccountName(account)||!PlainDirectory(game/account))return false;}
        else {
            for(const auto& entry:std::filesystem::directory_iterator(game)) {
                const auto name=entry.path().filename().wstring();
                if(!AccountName(name)||!PlainDirectory(entry.path()))continue;
                if(!account.empty())return false;
                account=name;
            }
            if(account.empty())return false;
        }
        const auto user=game/account;
        const auto parent=user/L"TarnishedProfiles";
        const auto folder=parent/std::filesystem::path(save).stem();
        if(!MakeDirectory(parent)||!MakeDirectory(folder))return false;
        Paths result;
        result.sidecar=folder/L"characters.json";
        result.relics=folder/L"tarnished-relics.txt";
        result.loadout=folder/L"tarnished-loadout.txt";
        result.save=(user/save).u8string();
        for(char& c:result.save)if(c>='A'&&c<='Z')c=char(c-'A'+'a');
        for(wchar_t c:account)result.account.push_back(static_cast<char>(c)); // Validated ASCII digits.
        output=std::move(result);return true;
    }catch(...){return false;}
}
inline bool Environment(const wchar_t* name,std::wstring& value) {
    wchar_t buffer[128]{};SetLastError(ERROR_SUCCESS);
    const DWORD count=GetEnvironmentVariableW(name,buffer,128);
    if(count>=128)return false;
    if(!count){value.clear();return GetLastError()==ERROR_ENVVAR_NOT_FOUND;}
    value.assign(buffer,count);return true;
}
inline bool Initialize() noexcept {
    try {
        std::lock_guard<std::mutex> lock(initialization);if(ready)return true;
        std::wstring account,save;
        if(!Environment(L"CHR_TARNISHED_ACCOUNT",account)||!Environment(L"CHR_TARNISHED_SAVEFILE",save))return false;
        if(save.empty())save=L"CHR_TARNISHED_TEST.sl2"; // Must match the shipped ME3 profile.
        PWSTR location=nullptr;
        if(FAILED(SHGetKnownFolderPath(FOLDERID_RoamingAppData,0,nullptr,&location)))return false;
        const std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> owned(location,&CoTaskMemFree);
        const std::filesystem::path root(location);
        ready=Resolve(root,account,save,paths);return ready;
    }catch(...){return false;}
}
}
