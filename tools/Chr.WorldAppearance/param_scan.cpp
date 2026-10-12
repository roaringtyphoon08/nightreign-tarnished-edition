#include "param_scan.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include <emmintrin.h>
#include <algorithm>
#include <cstring>
#include <mutex>
#include <vector>
#pragma comment(lib,"psapi.lib")

namespace chr::world::scan {
namespace {
std::mutex scanLock;
constexpr size_t kPage=4096;

// Picks, for each pattern, a 4-byte-aligned word that is rare in game memory (not 0, -1, small integers or common floats), preferring words that occur
// only once in the pattern. The rows the runtime looks for are at least 4-byte aligned in memory, so one pass over every aligned word, filtered by a
// 64K-bit table of those anchor words, finds all patterns at once (the old per-pattern byte search made the cost grow with the number of patterns).
size_t AnchorOffset(const uint8_t* bytes,size_t length,bool (*edited)(size_t)) noexcept {
    size_t best=0;int bestScore=-1;
    for(size_t o=0;o+4<=length;o+=4){
        if(edited&&(edited(o)||edited(o+1)||edited(o+2)||edited(o+3)))continue;
        uint32_t w;std::memcpy(&w,bytes+o,4);
        int score=0;
        if(w==0||w==0xFFFFFFFFu||w<0x10000u||w==0x3F800000u||w==0xBF800000u||(w&0xFFFF0000u)==0xFFFF0000u)score=0;
        else{
            score=10;
            int distinct=0;for(int i=0;i<4;++i){const uint8_t c=static_cast<uint8_t>(w>>(i*8));if(c!=0&&c!=0xFF)++distinct;}
            score+=distinct*5;
            for(size_t q=0;q+4<=length;q+=4)if(q!=o&&std::memcmp(bytes+q,&w,4)==0){score-=8;break;}
        }
        if(score>bestScore){bestScore=score;best=o;}
    }
    return best;
}
inline uint32_t Bucket(uint32_t w) noexcept { return (w^(w>>16)^(w>>7))&0xFFFFu; }

// Visits runs of resident pages inside one readable region.
template<class Visitor>
void ForResidentRuns(uintptr_t first,size_t size,Visitor&& visit) noexcept {
    const size_t pages=size/kPage;
    std::vector<PSAPI_WORKING_SET_EX_INFORMATION> info;
    constexpr size_t batch=16384;  // 64 MB per query
    for(size_t start=0;start<pages;start+=batch){
        const size_t count=std::min(batch,pages-start);
        info.assign(count,{});
        for(size_t i=0;i<count;++i)info[i].VirtualAddress=reinterpret_cast<void*>(first+(start+i)*kPage);
        if(!QueryWorkingSetEx(GetCurrentProcess(),info.data(),static_cast<DWORD>(count*sizeof(PSAPI_WORKING_SET_EX_INFORMATION))))continue;
        size_t run=0;bool open=false;
        for(size_t i=0;i<=count;++i){
            const bool resident=i<count&&info[i].VirtualAttributes.Valid;
            if(resident&&!open){open=true;run=i;}
            else if(!resident&&open){open=false;visit(first+(start+run)*kPage,(i-run)*kPage);}
        }
    }
}
}  // namespace

namespace {
// One search over the readable, resident parts of [from, to): `regions` limits it to the regions overlapping that span.
void Search(const Pattern* patterns,int count,Result* results,uintptr_t from,uintptr_t to) noexcept {
    std::vector<size_t> anchors(static_cast<size_t>(count));
    std::vector<uint32_t> words(static_cast<size_t>(count));
    std::vector<uint8_t> table(65536/8,0);
    for(int i=0;i<count;++i){
        const size_t o=AnchorOffset(patterns[i].bytes,patterns[i].length,patterns[i].edited);
        anchors[static_cast<size_t>(i)]=o;
        uint32_t w;std::memcpy(&w,patterns[i].bytes+o,4);words[static_cast<size_t>(i)]=w;
        const uint32_t k=Bucket(w);table[k>>3]=static_cast<uint8_t>(table[k>>3]|(1u<<(k&7)));
    }
    std::vector<__m128i> distinct;
    for(int i=0;i<count;++i){
        bool seen=false;for(int j=0;j<i;++j)seen|=words[static_cast<size_t>(j)]==words[static_cast<size_t>(i)];
        if(!seen)distinct.push_back(_mm_set1_epi32(static_cast<int>(words[static_cast<size_t>(i)])));
    }
    auto address=from;
    MEMORY_BASIC_INFORMATION region{};
    while(address<to&&VirtualQuery(reinterpret_cast<void*>(address),&region,sizeof region)==sizeof region){
        const auto base=reinterpret_cast<uintptr_t>(region.BaseAddress);
        const auto next=base+region.RegionSize;
        const bool readable=region.State==MEM_COMMIT&&(region.Type==MEM_PRIVATE||region.Type==MEM_MAPPED)
            &&(region.Protect&(PAGE_READONLY|PAGE_READWRITE|PAGE_WRITECOPY))&&!(region.Protect&(PAGE_GUARD|PAGE_NOACCESS));
        if(readable){
            ForResidentRuns(base,region.RegionSize,[&](uintptr_t runStart,size_t runSize){
                const auto* first=reinterpret_cast<const uint8_t*>(runStart);
                const auto* last=first+runSize;
                __try {
                    const auto* word=reinterpret_cast<const uint32_t*>(first);
                    const size_t n=runSize/4;
                    // 16 bytes at a time: compare against every distinct anchor word with SSE2 and only look closer at blocks that hold one.
                    for(size_t block=0;block+4<=n;block+=4){
                        const __m128i v=_mm_load_si128(reinterpret_cast<const __m128i*>(word+block));
                        __m128i any=_mm_setzero_si128();
                        for(size_t a=0;a<distinct.size();++a)any=_mm_or_si128(any,_mm_cmpeq_epi32(v,distinct[a]));
                        if(!_mm_movemask_epi8(any))continue;
                      for(size_t i=block;i<block+4;++i){
                        const uint32_t w=word[i];
                        const uint32_t k=Bucket(w);
                        if(!(table[k>>3]&(1u<<(k&7))))continue;
                        for(int p=0;p<count;++p){
                            if(words[static_cast<size_t>(p)]!=w)continue;
                            auto& out=results[p];if(out.count>=kMaxHits)continue;
                            const auto* at=first+i*4;
                            const size_t anchor=anchors[static_cast<size_t>(p)];
                            if(at<first+anchor)continue;
                            const auto* start=at-anchor;
                            if(static_cast<size_t>(last-start)<patterns[p].length)continue;
                            const bool match=patterns[p].accept?patterns[p].accept(start):std::memcmp(start,patterns[p].bytes,patterns[p].length)==0;
                            if(match)out.addresses[out.count++]=reinterpret_cast<uintptr_t>(start);
                        }
                      }
                    }
                }__except(EXCEPTION_EXECUTE_HANDLER){}
            });
        }
        if(next<=address)break;
        address=next;
    }
}
}  // namespace

uint32_t FindAll(const Pattern* patterns,int count,Result* results) noexcept {
    std::lock_guard<std::mutex> guard(scanLock);
    const auto started=GetTickCount64();
    for(int i=0;i<count;++i)results[i]={};
    SYSTEM_INFO info{};GetSystemInfo(&info);
    Search(patterns,count,results,reinterpret_cast<uintptr_t>(info.lpMinimumApplicationAddress),reinterpret_cast<uintptr_t>(info.lpMaximumApplicationAddress));
    return static_cast<uint32_t>(GetTickCount64()-started);
}

uint32_t FindAllNear(const Pattern* patterns,int count,Result* results,const uintptr_t* hints,int hintCount) noexcept {
    std::lock_guard<std::mutex> guard(scanLock);
    const auto started=GetTickCount64();
    for(int i=0;i<count;++i)results[i]={};
    // Each hint stands for its whole reservation (allocation base .. end of the last region with that base); each reservation is searched once.
    std::vector<std::pair<uintptr_t,uintptr_t>> spans;
    for(int h=0;h<hintCount;++h){
        if(!hints[h])continue;
        MEMORY_BASIC_INFORMATION region{};
        if(VirtualQuery(reinterpret_cast<void*>(hints[h]),&region,sizeof region)!=sizeof region||!region.AllocationBase)continue;
        const auto allocation=reinterpret_cast<uintptr_t>(region.AllocationBase);
        bool known=false;for(auto& s:spans)known|=s.first==allocation;
        if(known)continue;
        uintptr_t end=allocation;MEMORY_BASIC_INFORMATION walk{};
        while(VirtualQuery(reinterpret_cast<void*>(end),&walk,sizeof walk)==sizeof walk&&reinterpret_cast<uintptr_t>(walk.AllocationBase)==allocation&&walk.RegionSize)
            end=reinterpret_cast<uintptr_t>(walk.BaseAddress)+walk.RegionSize;
        if(end>allocation)spans.push_back({allocation,end});
    }
    for(auto& s:spans)Search(patterns,count,results,s.first,s.second);
    return static_cast<uint32_t>(GetTickCount64()-started);
}

}  // namespace chr::world::scan
