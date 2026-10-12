#define WIN32_LEAN_AND_MEAN
#include "player_storage.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
namespace fs=std::filesystem;
unsigned checks=0;
void Check(bool ok){++checks;if(!ok){std::fprintf(stderr,"Storage test failed at check %u\n",checks);std::exit(1);}}
int main(){
    using namespace chr::storage;
    wchar_t temporary[MAX_PATH]{};Check(GetTempPathW(MAX_PATH,temporary)!=0);
    const auto root=fs::path(temporary)/(L"chr-storage-test-"+std::to_wstring(GetCurrentProcessId()));
    Check(!fs::exists(root));fs::create_directory(root);
    const std::wstring a(17,L'1'),b(17,L'2');
    const auto game=root/L"Nightreign";
    fs::create_directories(game/a);
    Paths first,second;
    Check(Resolve(root,L"",L"CHR_TARNISHED_TEST.sl2",first));
    Check(first.account==std::string(17,'1'));
    Check(first.sidecar.parent_path()==game/a/L"TarnishedProfiles"/L"CHR_TARNISHED_TEST");
    Check(!fs::exists(game/a/L"CHR_TARNISHED_TEST.sl2")); // Never writes a game save.
    std::ofstream(first.sidecar)<<"keep-existing-profile";
    Check(Resolve(root,a,L"CHR_TARNISHED_TEST.sl2",second));
    std::ifstream input(first.sidecar);std::string existing;input>>existing;input.close();Check(existing=="keep-existing-profile");
    Check(Resolve(root,a,L"CHR_SECOND.sl2",second));Check(second.sidecar!=first.sidecar);
    fs::create_directory(game/b);
    Check(!Resolve(root,L"",L"CHR_TARNISHED_TEST.sl2",second)); // Ambiguous.
    Check(Resolve(root,b,L"CHR_TARNISHED_TEST.sl2",second));Check(second.sidecar!=first.sidecar);
    for(auto bad:{L"../escape",L"123",L"1111111111111111x",L"11111111111111111/.."})
        Check(!Resolve(root,bad,L"CHR_TARNISHED_TEST.sl2",second));
    for(auto bad:{L"NR0000.sl2",L"CHR_../x.sl2",L"CHR_bad:stream.sl2",L"CHR_x.sl2.bak",L"CHR_.sl2",L"C:\\CHR_x.sl2"})
        Check(!Resolve(root,a,bad,second));
    Check(!Resolve(root,std::wstring(17,L'3'),L"CHR_TARNISHED_TEST.sl2",second));
    // A file cannot be substituted for the owned profile directory.
    fs::remove_all(game/b/L"TarnishedProfiles");std::ofstream(game/b/L"TarnishedProfiles")<<"not a directory";
    Check(!Resolve(root,b,L"CHR_TARNISHED_TEST.sl2",second));
    // This directory was created by this test with a fixed prefix under TEMP.
    Check(fs::equivalent(root.parent_path(),fs::path(temporary)));fs::remove_all(root);
    std::printf("PASS %u portable player-storage checks; synthetic directories only\n",checks);
}
