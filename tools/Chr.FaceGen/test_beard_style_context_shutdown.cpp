// Original normal CRT teardown regression. Link this owner TU first.
// CPU contexts only; no game process, graphics device or forced termination.
#include "style_data.h"
#include CHR_FACEGEN_STYLE_REGISTRY_HEADER
#include <array>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>
namespace {
constexpr auto Count=chr::facegen::style_registry::records.size();
bool initialized=false;size_t completed=0,failures=0;
struct Report{~Report(){if(!initialized)return;if(failures||completed!=Count){std::printf("FAIL:%zu/%zu late owners\n",completed,failures);std::fflush(stdout);std::abort();}
    std::printf("PASS:%zu late style contexts evaluated and destroyed after main\n",Count);std::fflush(stdout);}} report;
struct Owners{std::array<uint64_t,Count> handles{};~Owners(){if(!initialized)return;for(size_t i=0;i<Count;++i){
    const auto& record=chr::facegen::style_registry::records[i];std::array<float,130> coefficients{};std::vector<uint8_t> output(record.positionBytes,0xa5);
    if(ChrFaceGenStyleEvaluateV1(handles[i],coefficients.data(),coefficients.size(),0,output.data(),output.size())||
       ChrFaceGenStyleDestroyV1(handles[i])||ChrFaceGenStyleDestroyV1(handles[i])!=1)++failures;++completed;
}}} owners;
std::vector<uint8_t> Read(const std::string& path){std::ifstream file(path,std::ios::binary|std::ios::ate);if(!file)throw 1;
    const auto bytes=file.tellg();if(bytes<=0||bytes>8*1024*1024)throw 1;std::vector<uint8_t> data(static_cast<size_t>(bytes));file.seekg(0);
    if(!file.read(reinterpret_cast<char*>(data.data()),bytes))throw 1;return data;}
}
int main(int argc,char** argv){if(argc!=2)return 2;try{
    for(size_t i=0;i<Count;++i){const auto& record=chr::facegen::style_registry::records[i];
        const auto number=(record.family==2?1500:record.family==3?2000:record.family==4?3000:record.family==5?5000:7000)+record.selector;
        const auto payload=Read(std::string(argv[1])+"/fg_a_"+std::to_string(number)+".bin");
        if(ChrFaceGenStyleCreateV1(1,record.family,record.selector,payload.data(),payload.size(),&owners.handles[i]))return 3;
    }
    initialized=true;std::printf("main returning normally with%zu live style owners\n",Count);return 0;
}catch(...){return 4;}}
