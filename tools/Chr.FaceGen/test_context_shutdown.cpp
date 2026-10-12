// Link this owner translation unit FIRST. Owners intentionally survive main,
// reproducing the renderer's cross-TU CRT destruction order without game code.
#include "runtime_data.h"
#include "brow_data.h"
#include "lash_data.h"
#include "../Chr.FaceRender/face_evaluation.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <vector>
#include <cstring>

namespace {
bool initialized=false,faceActive=false;
unsigned expected=0,completed=0,failures=0;
void Print(const char* name,const char* stage,int status=0) {
    std::printf("%s %s status=%d\n",name,stage,status);std::fflush(stdout);
}
struct FinalReport {
    ~FinalReport() {
        if(!initialized) return;
        if(failures || completed!=expected) {Print("shutdown","FAIL",int(failures+1));std::abort();}
        std::printf("PASS: %u late context destructors completed after main\n",completed);std::fflush(stdout);
    }
} finalReport;
struct AfterFace {
    ~AfterFace() {
        if(!initialized || !faceActive) return;
        // Fresh process, exactly one face Create: first monotonic handle is1.
        // The real shared_ptr destructor must already have removed that handle.
        const int status=ChrFaceGenRuntimeDestroyV1(1);
        if(status!=1) ++failures;
        ++completed;Print("face","late-destroy-complete",status==1?0:1);
    }
} afterFace;
std::shared_ptr<const chr::render::FaceCpuContext> faceOwner;
struct BeforeFace {
    ~BeforeFace() {if(initialized && faceActive) Print("face","late-destroy-begin");}
} beforeFace;
struct LateHandle {
    const char* name;
    int (*destroy)(std::uint64_t) noexcept;
    std::uint64_t handle=0;
    ~LateHandle() {
        if(!initialized || !handle) return;
        Print(name,"late-destroy-begin");
        const int status=destroy(handle);
        if(status!=0 || destroy(handle)!=1) ++failures;
        ++completed;Print(name,"late-destroy-complete",status);
    }
};
LateHandle browOwner{"brow",ChrFaceGenBrowDestroyV1};
LateHandle lashOwner{"lash",ChrFaceGenLashDestroyV1};
std::vector<std::uint8_t> Load(const char* path) {
    std::ifstream input(path,std::ios::binary|std::ios::ate);
    if(!input) throw 1;
    const auto size=input.tellg();if(size<=0 || size>8*1024*1024) throw 1;
    std::vector<std::uint8_t> bytes(static_cast<size_t>(size));input.seekg(0);
    if(!input.read(reinterpret_cast<char*>(bytes.data()),size)) throw 1;
    return bytes;
}
}
int main(int argc,char** argv) {
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);
    if(argc!=5) return 2;
    const bool all=std::strcmp(argv[1],"all")==0;
    const bool face=all || std::strcmp(argv[1],"face")==0;
    const bool brow=all || std::strcmp(argv[1],"brow")==0;
    const bool lash=all || std::strcmp(argv[1],"lash")==0;
    if(!face && !brow && !lash) return 2;
    try {
        if(face) {const auto data=Load(argv[2]);faceOwner=chr::render::FaceCpuContext::Create(data.data(),data.size());
            if(!faceOwner) return 3;faceActive=true;++expected;}
        if(brow) {const auto data=Load(argv[3]);
            if(ChrFaceGenBrowCreateV1(1,data.data(),data.size(),&browOwner.handle)) return 3;++expected;}
        if(lash) {const auto data=Load(argv[4]);
            if(ChrFaceGenLashCreateV1(1,data.data(),data.size(),&lashOwner.handle)) return 3;++expected;}
        initialized=true;Print("main","returning-normally");
        return 0; // Intentionally enter CRT teardown; never mask it with ExitProcess.
    } catch(...) {return 4;}
}
