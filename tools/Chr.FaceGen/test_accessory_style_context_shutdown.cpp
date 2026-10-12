// This owner TU is linked FIRST. Its owners survive main and exercise normal
// cross-TU CRT teardown without a game, graphics device or forced ExitProcess.
#include "style_data.h"
#include CHR_FACEGEN_STYLE_REGISTRY_HEADER
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

namespace {
bool initialized=false;
unsigned completed=0,failures=0;
struct Report {
    ~Report(){
        if(!initialized)return;
        if(failures || completed!=23){std::printf("FAIL late style destruction %u/%u\n",completed,failures);std::fflush(stdout);std::abort();}
        std::printf("PASS:23 late style contexts evaluated and destroyed after main\n");std::fflush(stdout);
    }
} report;
struct LateOwners {
    std::array<std::uint64_t,23> handles{};
    ~LateOwners(){
        if(!initialized)return;
        for(size_t index=0;index<handles.size();++index){
            const auto& record=chr::facegen::style_registry::records[index];
            std::array<float,130> coefficients{};std::vector<std::uint8_t> output(record.positionBytes,0xa5);
            const int evaluated=ChrFaceGenStyleEvaluateV1(handles[index],coefficients.data(),coefficients.size(),0,output.data(),output.size());
            const int destroyed=ChrFaceGenStyleDestroyV1(handles[index]);
            const int twice=ChrFaceGenStyleDestroyV1(handles[index]);
            if(evaluated!=0 || destroyed!=0 || twice!=1)++failures;
            ++completed;
        }
    }
} owners;
std::vector<std::uint8_t> Read(const std::string& path){
    std::ifstream file(path,std::ios::binary|std::ios::ate);if(!file)throw 1;
    const auto size=file.tellg();if(size<=0 || size>8*1024*1024)throw 1;
    std::vector<std::uint8_t> data(static_cast<size_t>(size));file.seekg(0);
    if(!file.read(reinterpret_cast<char*>(data.data()),size))throw 1;return data;
}
}
int main(int argc,char** argv){
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);
    if(argc!=2)return 2;
    try{
        for(size_t index=0;index<owners.handles.size();++index){
            const auto& record=chr::facegen::style_registry::records[index];
            const auto number=(record.family==2?1500:record.family==3?2000:record.family==5?5000:7000)+record.selector;
            const std::string path=std::string(argv[1])+"/fg_a_"+std::to_string(number)+".bin";
            const auto payload=Read(path);
            if(ChrFaceGenStyleCreateV1(1,record.family,record.selector,payload.data(),payload.size(),&owners.handles[index]))return 3;
        }
        initialized=true;std::printf("main returning-normally with23 live style owners\n");std::fflush(stdout);return 0;
    }catch(...){return 4;}
}

