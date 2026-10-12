// Original cold-start capacity containment. No reconstructed game implementation.
// A synchronous ME3 initializer retargets one existing CALL, preserving native
// prologues/unwind records. The native factory constructs all four queues from
// an immutable retained copy. No live capacity or backing storage is changed.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winternl.h>
#include <bcrypt.h>
#include <intrin.h>
#include <atomic>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "budget_policy.h"
#pragma comment(lib,"bcrypt.lib")

namespace {
namespace rb=chr::render_budget;
using Factory=unsigned char (*)(const void*);
constexpr uintptr_t CallRva=0xc57779,OriginalTargetRva=0x1c1d4f0;
constexpr uintptr_t GlobalRva=0x4697d08,OwnerBytes=0x1188;
constexpr char ExpectedExe[]="9545e8732919bb6a63904cb73223641b3c4f9a67869be5722612acca413e8b3a";
HMODULE ownModule=nullptr;
uintptr_t imageBase=0;
Factory originalFactory=nullptr;
alignas(16) std::array<unsigned char,rb::ConfigSize> retainedConfig{};
rb::OneShotPolicy policy;
std::atomic<unsigned> initialized{0};
wchar_t logPath[32768]{};

void Log(const char* message) noexcept {
    if(!logPath[0])return;
    HANDLE file=CreateFileW(logPath,FILE_APPEND_DATA,FILE_SHARE_READ,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE)return;
    DWORD written=0;
    WriteFile(file,message,static_cast<DWORD>(strlen(message)),&written,nullptr);
    WriteFile(file,"\r\n",2,&written,nullptr);
    CloseHandle(file);
}
bool Readable(uintptr_t address,size_t size) noexcept {
    uintptr_t end{};
    if(!rb::SpanEnd(address,size,end))return false;
    while(address<end){
        MEMORY_BASIC_INFORMATION info{};
        if(!VirtualQuery(reinterpret_cast<void*>(address),&info,sizeof(info)) || info.State!=MEM_COMMIT ||
            (info.Protect&(PAGE_NOACCESS|PAGE_GUARD)))return false;
        const DWORD access=info.Protect&0xff;
        if(access!=PAGE_READONLY && access!=PAGE_READWRITE && access!=PAGE_WRITECOPY &&
            access!=PAGE_EXECUTE_READ && access!=PAGE_EXECUTE_READWRITE && access!=PAGE_EXECUTE_WRITECOPY)return false;
        const auto start=reinterpret_cast<uintptr_t>(info.BaseAddress);
        uintptr_t next{};
        if(!rb::SpanEnd(start,info.RegionSize,next)||address<start||next<=address)return false;
        address=next<end?next:end;
    }
    return true;
}
template<class T> bool Read(uintptr_t address,T& out) noexcept {
    if(!Readable(address,sizeof(T)))return false;
    memcpy(&out,reinterpret_cast<const void*>(address),sizeof(T));return true;
}
bool DigestMatches(const unsigned char* digest,const char* expected) noexcept {
    constexpr char hex[]="0123456789abcdef";
    if(strlen(expected)!=64)return false;
    for(size_t i=0;i<32;i++)if(expected[i*2]!=hex[digest[i]>>4] || expected[i*2+1]!=hex[digest[i]&15])return false;
    return true;
}
bool HashMemory(const void* bytes,size_t size,const char* expected) noexcept {
    if(size>MAXDWORD)return false;
    BCRYPT_ALG_HANDLE algorithm=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;
    bool ok=BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0;
    if(ok)ok=BCryptCreateHash(algorithm,&hash,nullptr,0,nullptr,0,0)>=0;
    if(ok)ok=BCryptHashData(hash,const_cast<PUCHAR>(static_cast<const unsigned char*>(bytes)),static_cast<ULONG>(size),0)>=0;
    unsigned char digest[32]{};
    if(ok)ok=BCryptFinishHash(hash,digest,sizeof(digest),0)>=0;
    if(hash)BCryptDestroyHash(hash);if(algorithm)BCryptCloseAlgorithmProvider(algorithm,0);
    return ok && DigestMatches(digest,expected);
}
bool RecognizedExecutable() noexcept {
    wchar_t filename[32768]{};const DWORD length=GetModuleFileNameW(nullptr,filename,32768);
    if(!length||length>=32768)return false;
    HANDLE file=CreateFileW(filename,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE)return false;
    BCRYPT_ALG_HANDLE algorithm=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;
    auto* buffer=static_cast<unsigned char*>(VirtualAlloc(nullptr,1024*1024,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    bool ok=buffer && BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0;
    if(ok)ok=BCryptCreateHash(algorithm,&hash,nullptr,0,nullptr,0,0)>=0;
    while(ok){DWORD count=0;if(!ReadFile(file,buffer,1024*1024,&count,nullptr)){ok=false;break;}
        if(!count)break;ok=BCryptHashData(hash,buffer,count,0)>=0;}
    unsigned char digest[32]{};if(ok)ok=BCryptFinishHash(hash,digest,sizeof(digest),0)>=0;
    if(hash)BCryptDestroyHash(hash);if(algorithm)BCryptCloseAlgorithmProvider(algorithm,0);
    if(buffer)VirtualFree(buffer,0,MEM_RELEASE);CloseHandle(file);
    return ok && DigestMatches(digest,ExpectedExe);
}
struct CodeGuard {uintptr_t rva;size_t bytes;const char* sha256;};
// Full executed extents are hash-pinned without distributing original code.
// All listed spans were independently checked to have no PE base relocations.
constexpr CodeGuard guardSpecs[]{
    {0xc57775,4,"67a62ced07c8bb9351768d10a5a74edf8b92dadd31fa3cbda74706876b641c9b"},
    {CallRva,5,"850403868cdb80ddce83aeea334d3472b5227b0b237916670ed96a0359a09468"},
    {0xc5777e,14,"6fb1de25fc83327591326f4ffa25c9a2e6c88a10594622f165ca768d7567c907"},
    {OriginalTargetRva,5,"18e1c1b74e2b6f375139f1433cb47ebf939c6efbd1ef00cb1bfcd7dc732e775f"},
    {0x1b84d10,105,"7462f0cbcb1524102178352b3ae75b863b25e4a8be840d428d2984d2970b180f"},
    {0x1b86da0,5,"bb22da10c2583b1b8c2fe5fd5064ad198e0d5082fb115c7c36a10bcbe188a8df"},
    {0x1b86ec4,120,"1141b3e08274aed2b97e77bca5f4d3682f26f37c2a2676115a4752fda1cda67f"},
    {0x1b88331,19,"ae2218486aba74100a89977fd0d2a8581042c2f87bf64c5ca6e470f27b1de530"},
};
struct GuardSet {
    unsigned char captured[std::size(guardSpecs)][120]{};
    uintptr_t base=0;
    bool prepare(uintptr_t address) noexcept {
        base=address;
        for(size_t i=0;i<std::size(guardSpecs);i++){
            const auto& g=guardSpecs[i];
            if(!Readable(base+g.rva,g.bytes)||!HashMemory(reinterpret_cast<void*>(base+g.rva),g.bytes,g.sha256))return false;
            memcpy(captured[i],reinterpret_cast<void*>(base+g.rva),g.bytes);
        }
        return true;
    }
    // Frozen caller only, using prefaulted POD. No CNG, allocation or logging.
    bool unchanged() const noexcept {
        for(size_t i=0;i<std::size(guardSpecs);i++)
            if(memcmp(captured[i],reinterpret_cast<void*>(base+guardSpecs[i].rva),guardSpecs[i].bytes))return false;
        return true;
    }
};
bool IsCall(const unsigned char* call,const void* target) noexcept {
    int32_t displacement{};memcpy(&displacement,call+1,4);
    return call[0]==0xe8 && reinterpret_cast<uintptr_t>(call)+5+static_cast<int64_t>(displacement)==reinterpret_cast<uintptr_t>(target);
}
bool RelativeOffset(uintptr_t from,uintptr_t to,int32_t& result) noexcept {
    const int64_t delta=static_cast<int64_t>(to)-static_cast<int64_t>(from);
    if(delta<INT32_MIN || delta>INT32_MAX)return false;
    result=static_cast<int32_t>(delta);return true;
}
void* NearbyRelay(uintptr_t call,void* target) noexcept {
    SYSTEM_INFO info{};GetSystemInfo(&info);const uintptr_t granularity=info.dwAllocationGranularity;
    const uintptr_t origin=call&~(granularity-1);
    for(uintptr_t distance=granularity;distance<0x7fff0000;distance+=granularity)for(int direction:{1,-1}){
        if(direction<0 && distance>origin)continue;
        if(direction>0 && distance>UINTPTR_MAX-origin)continue;
        const uintptr_t address=direction>0?origin+distance:origin-distance;int32_t offset{};
        if(!RelativeOffset(call+5,address,offset))continue;
        auto* relay=static_cast<unsigned char*>(VirtualAlloc(reinterpret_cast<void*>(address),4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
        if(!relay)continue;
        // Leaf JMP [RIP+0] changes no register, flags, stack or unwind state.
        unsigned char code[]{0xff,0x25,0,0,0,0,0,0,0,0,0,0,0,0};
        memcpy(code+6,&target,8);memcpy(relay,code,sizeof(code));DWORD old=0;
        if(!VirtualProtect(relay,4096,PAGE_EXECUTE_READ,&old)||!FlushInstructionCache(GetCurrentProcess(),relay,sizeof(code))){
            VirtualFree(relay,0,MEM_RELEASE);return nullptr;}
        return relay; // Retained through process exit, even on install refusal.
    }
    return nullptr;
}
struct PreparedCall {
    unsigned char* call{};void* expected{};int32_t displacement{},originalDisplacement{};
    DWORD protection{};bool writable=false,patched=false;
};

// BEGIN tested original repository thread-freeze adaptation.
constexpr size_t ThreadLimit = 256;
struct ThreadList { DWORD ids[ThreadLimit]{}; size_t count = 0; };

[[noreturn]] void NativeFatal(void*) {
    // Exceptional unrecoverable OS failure only. Never log, write a save or
    // return into heap/loader work while a live thread may remain suspended.
    TerminateProcess(GetCurrentProcess(), 0xe0000260u);
    for (;;) Sleep(INFINITE); // Termination is asynchronous; never continue.
}
struct FreezeOps {
    void* user;
    bool (*inventory)(void*, ThreadList&);
    HANDLE (*open)(void*, DWORD);
    DWORD (*suspend)(void*, HANDLE);
    bool (*instruction)(void*, HANDLE, uintptr_t&);
    DWORD (*resume)(void*, HANDLE);
    void (*close)(void*, HANDLE);
    bool (*write)(void*);
    void (*fatal)(void*); // Production never returns; injectable only for tests.
};
enum class FreezeReason : uint32_t {
    None, Inventory1, Empty, InitialCount, Open, Suspend, Context,
    InstructionOverlap, Inventory2, Count, Ids, Write, Resume
};
struct FreezeReport {
    FreezeReason reason=FreezeReason::None;
    uint32_t firstCount=0,secondCount=0,opened=0,suspended=0,resumed=0;
    uint32_t failingIndex=UINT32_MAX,threadId=0;uintptr_t instruction=0;
};
const char* FreezeReasonName(FreezeReason reason) noexcept {
    switch(reason) {
#define CHR_FREEZE_NAME(x) case FreezeReason::x:return #x
        CHR_FREEZE_NAME(None);CHR_FREEZE_NAME(Inventory1);CHR_FREEZE_NAME(Empty);CHR_FREEZE_NAME(InitialCount);
        CHR_FREEZE_NAME(Open);CHR_FREEZE_NAME(Suspend);CHR_FREEZE_NAME(Context);CHR_FREEZE_NAME(InstructionOverlap);
        CHR_FREEZE_NAME(Inventory2);CHR_FREEZE_NAME(Count);CHR_FREEZE_NAME(Ids);CHR_FREEZE_NAME(Write);CHR_FREEZE_NAME(Resume);
#undef CHR_FREEZE_NAME
    }
    return "Unknown";
}
// No allocation/logging/loader calls while any thread is suspended. All handles
// are opened beforehand; report updates are local POD only. Caller may log the
// copied report only after this function returns and all threads have thawed.
bool FreezeAndWrite(const FreezeOps& ops, uintptr_t firstCall, uintptr_t secondCall,
    size_t firstBytes = 5, size_t secondBytes = 5, FreezeReport* output=nullptr) noexcept {
    ThreadList first{}, second{}; HANDLE handles[ThreadLimit]{};FreezeReport report{};
    size_t opened = 0, suspended = 0; bool success = false;
    const bool inventoried=ops.inventory(ops.user,first);report.firstCount=static_cast<uint32_t>(first.count);
    if(!inventoried || first.count>ThreadLimit) {
        report.reason=!inventoried?FreezeReason::Inventory1:FreezeReason::InitialCount;
        if(output) *output=report;return false;
    }
    for (; opened < first.count; ++opened) {
        handles[opened] = ops.open(ops.user, first.ids[opened]);
        if (!handles[opened]) {
            report.reason=FreezeReason::Open;report.failingIndex=static_cast<uint32_t>(opened);report.threadId=first.ids[opened];break;
        }
    }
    report.opened=static_cast<uint32_t>(opened);
    if (opened == first.count) {
        bool contextsValid = true;
        for (; suspended < opened;) {
            const auto index=suspended;
            if (ops.suspend(ops.user, handles[index]) == DWORD(-1)) {
                report.reason=FreezeReason::Suspend;report.failingIndex=static_cast<uint32_t>(index);report.threadId=first.ids[index];break;
            }
            ++suspended;
            uintptr_t ip = 0;
            const bool context=ops.instruction(ops.user,handles[index],ip);
            if(!context || (ip>=firstCall && ip-firstCall<firstBytes) || (ip>=secondCall && ip-secondCall<secondBytes)) {
                report.reason=context?FreezeReason::InstructionOverlap:FreezeReason::Context;
                report.failingIndex=static_cast<uint32_t>(index);report.threadId=first.ids[index];report.instruction=ip;
                contextsValid=false;break;
            }
        }
        if (suspended == opened && contextsValid) {
            const bool secondOk=ops.inventory(ops.user,second);report.secondCount=static_cast<uint32_t>(second.count);
            if(!secondOk) report.reason=FreezeReason::Inventory2;
            else if(second.count!=first.count) report.reason=FreezeReason::Count;
            else {
                bool same=true;
                for(size_t i=0;i<first.count;++i) if(first.ids[i]!=second.ids[i]) {
                    same=false;report.reason=FreezeReason::Ids;report.failingIndex=static_cast<uint32_t>(i);report.threadId=first.ids[i];break;
                }
                if(same) { success=ops.write(ops.user);if(!success) report.reason=FreezeReason::Write; }
            }
        }
    }
    report.suspended=static_cast<uint32_t>(suspended);
    // Exactly one resume for each successful suspend, preserving prior counts.
    while (suspended) {
        --suspended;
        const auto result = ops.resume(ops.user, handles[suspended]);
        if (result == DWORD(-1) || result == 0) {
            report.reason=FreezeReason::Resume;report.failingIndex=static_cast<uint32_t>(suspended);report.threadId=first.ids[suspended];
            ops.fatal(ops.user);
            // Production fatal cannot return. Only a mock can inspect this POD.
            if(output) *output=report;return false;
        }
        ++report.resumed;
    }
    for (size_t i = 0; i < opened; ++i) ops.close(ops.user, handles[i]);
    if(output) *output=report;
    return success;
}
struct FreezeRetryCallbacks {
    void* user=nullptr;
    void (*pause)(void*,uint32_t)=nullptr;
    void (*retryNotice)(void*,uint32_t,const FreezeReport&)=nullptr;
};
// Startup only. Each retry obtains a completely new inventory and handle set.
// Count/Ids are detected before write is called, so retry never follows a write
// or guard failure. Callbacks execute only after the previous full thaw/close.
bool FreezeStartupRetry(const FreezeOps& ops,uintptr_t firstCall,uintptr_t secondCall,
    size_t firstBytes,size_t secondBytes,FreezeReport& report,uint32_t& attempts,
    const FreezeRetryCallbacks& callbacks,uint32_t maximumAttempts=1) noexcept {
    report={};attempts=0;
    if(!maximumAttempts || maximumAttempts>4 || (maximumAttempts>1 && !callbacks.pause)) return false;
    while(attempts<maximumAttempts) {
        ++attempts;
        if(FreezeAndWrite(ops,firstCall,secondCall,firstBytes,secondBytes,&report)) return true;
        if((report.reason!=FreezeReason::Count && report.reason!=FreezeReason::Ids) || attempts==maximumAttempts) return false;
        if(callbacks.retryNotice) callbacks.retryNotice(callbacks.user,attempts,report);
        callbacks.pause(callbacks.user,10);
    }
    return false;
}
void LogFreezeFailure(const char* operation,const FreezeReport& report) {
    // Startup worker only, AFTER FreezeAndWrite has returned; never while frozen.
    char message[320];sprintf_s(message,
        "Freeze refusal %s: reason=%s first=%u second=%u opened=%u suspended=%u resumed=%u index=%u tid=%u ip=0x%llx",
        operation,FreezeReasonName(report.reason),report.firstCount,report.secondCount,report.opened,report.suspended,
        report.resumed,report.failingIndex,report.threadId,static_cast<unsigned long long>(report.instruction));Log(message);
}

using QuerySystem = NTSTATUS (NTAPI*)(SYSTEM_INFORMATION_CLASS, PVOID, ULONG, PULONG);
struct FreezeContext {
    QuerySystem query; void* buffer; ULONG bufferBytes; DWORD processId, threadId;
    HANDLE process; PreparedCall call;
    const GuardSet* guards; bool requireFresh=true;
    BOOL (WINAPI* flush)(HANDLE, LPCVOID, SIZE_T) = FlushInstructionCache;
    BOOL (WINAPI* protect)(LPVOID,SIZE_T,DWORD,PDWORD)=VirtualProtect;
    void (*fatal)(void*) = NativeFatal;
};
static_assert(sizeof(SYSTEM_PROCESS_INFORMATION) == 0x100);
static_assert(sizeof(SYSTEM_THREAD_INFORMATION) == 0x50);
bool NativeInventory(void* opaque, ThreadList& result) {
    auto& context = *static_cast<FreezeContext*>(opaque); ULONG length = 0;
    if (context.query(SystemProcessInformation, context.buffer, context.bufferBytes, &length) < 0
        || length > context.bufferBytes || length < sizeof(SYSTEM_PROCESS_INFORMATION)) return false;
    const auto data = static_cast<unsigned char*>(context.buffer);
    for (size_t offset = 0; offset + sizeof(SYSTEM_PROCESS_INFORMATION) <= length;) {
        const auto row = reinterpret_cast<const SYSTEM_PROCESS_INFORMATION*>(data + offset);
        const size_t extent = row->NextEntryOffset ? row->NextEntryOffset : length - offset;
        if (extent < sizeof(*row) || extent > length - offset || extent % alignof(SYSTEM_PROCESS_INFORMATION)) return false;
        if (reinterpret_cast<uintptr_t>(row->UniqueProcessId) == context.processId) {
            if (!row->NumberOfThreads || row->NumberOfThreads > ThreadLimit + 1
                || sizeof(*row) + size_t(row->NumberOfThreads) * sizeof(SYSTEM_THREAD_INFORMATION) > extent) return false;
            const auto threads = reinterpret_cast<const SYSTEM_THREAD_INFORMATION*>(row + 1);
            bool selfFound = false; result.count = 0;
            for (ULONG i = 0; i < row->NumberOfThreads; ++i) {
                const auto tid = reinterpret_cast<uintptr_t>(threads[i].ClientId.UniqueThread);
                if (!tid || tid > MAXDWORD || reinterpret_cast<uintptr_t>(threads[i].ClientId.UniqueProcess) != context.processId) return false;
                if (tid == context.threadId) { if (selfFound) return false; selfFound = true; continue; }
                if (result.count == ThreadLimit) return false;
                result.ids[result.count++] = static_cast<DWORD>(tid);
            }
            // Small bounded insertion sort; no library allocation or callbacks.
            for (size_t i = 1; i < result.count; ++i) {
                const auto id = result.ids[i]; size_t j = i;
                while (j && result.ids[j - 1] > id) { result.ids[j] = result.ids[j - 1]; --j; }
                result.ids[j] = id;
            }
            for (size_t i = 1; i < result.count; ++i) if (result.ids[i] == result.ids[i - 1]) return false;
            return selfFound;
        }
        if (!row->NextEntryOffset) break;
        offset += row->NextEntryOffset;
    }
    return false;
}
HANDLE NativeOpen(void* opaque, DWORD id) {
    const auto& c = *static_cast<FreezeContext*>(opaque);
    HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, id);
    if (thread && (GetProcessIdOfThread(thread) != c.processId || GetThreadId(thread) != id)) { CloseHandle(thread); return nullptr; }
    return thread;
}
DWORD NativeSuspend(void*, HANDLE thread) { return SuspendThread(thread); }
bool NativeInstruction(void*, HANDLE thread, uintptr_t& ip) {
    CONTEXT context{}; context.ContextFlags = CONTEXT_CONTROL;
    if (!GetThreadContext(thread, &context)) return false;
    ip = context.Rip; return true;
}
DWORD ResumeWithPolicy(void* opaque, HANDLE thread, DWORD (*resume)(void*, HANDLE), DWORD (*wait)(void*, HANDLE)) noexcept {
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        const auto result = resume(opaque, thread);
        if (result != DWORD(-1)) return result ? result : DWORD(-1);
        if (wait(opaque, thread) == WAIT_OBJECT_0) return 1; // Exited thread, no suspended execution remains.
    }
    return DWORD(-1); // Fatal at caller, without closing handles/logging.
}
DWORD RawResume(void*, HANDLE thread) { return ResumeThread(thread); }
DWORD WaitExited(void*, HANDLE thread) { return WaitForSingleObject(thread, 0); }
DWORD NativeResume(void* opaque, HANDLE thread) { return ResumeWithPolicy(opaque, thread, RawResume, WaitExited); }
void NativeClose(void*, HANDLE thread) { CloseHandle(thread); }
// END tested original repository thread-freeze adaptation.

bool OwnerSnapshot(uintptr_t owner,rb::QueueSnapshot (&queues)[4]) noexcept {
    if(!Readable(owner,OwnerBytes))return false;
    uint32_t budget=0;if(!Read(owner+0x46c,budget)||budget!=rb::ExpandedBudget)return false;
    constexpr uintptr_t offsets[]{0x858,0x860,0x890,0x898};
    for(size_t i=0;i<4;i++){
        auto& q=queues[i];if(!Read(owner+offsets[i],q.identity)||!Readable(q.identity,0x110))return false;
        q.headerReadable=true;
        if(!Read(q.identity+8,q.begin)||!Read(q.identity+0x10,q.usedEnd)||!Read(q.identity+0x18,q.reservedEnd)||
            !Read(q.identity+0x28,q.staging)||!Read(q.identity+0x30,q.count)||!Read(q.identity+0x34,q.capacity))return false;
        q.vectorReadable=Readable(q.begin,rb::QueueStorageBytes);q.stagingReadable=Readable(q.staging,rb::QueueStorageBytes);
        q.vectorReadableBytes=q.vectorReadable?rb::QueueStorageBytes:0;
        q.stagingReadableBytes=q.stagingReadable?rb::QueueStorageBytes:0;
    }
    return true;
}
bool VerifyPublishedQueues(uintptr_t globalAddress) noexcept {
    uintptr_t owner=0,after=0;if(!Read(globalAddress,owner)||!owner)return false;
    rb::QueueSnapshot first[4]{},second[4]{};
    if(!OwnerSnapshot(owner,first)||!OwnerSnapshot(owner,second)||!Read(globalAddress,after)||after!=owner)return false;
    if(rb::ValidateQueues(first,4)!=rb::QueueStatus::Ready||rb::ValidateQueues(second,4)!=rb::QueueStatus::Ready)return false;
    for(size_t i=0;i<4;i++)if(first[i].identity!=second[i].identity||first[i].begin!=second[i].begin||
        first[i].reservedEnd!=second[i].reservedEnd||first[i].staging!=second[i].staging||first[i].capacity!=second[i].capacity)return false;
    // Live count/used end may advance independently; stable allocation identity
    // and both valid bounds are required, not an invented equality of counts.
    return true;
}
struct CallEnvironment {
    void* user=nullptr;
    bool (*eligible)(void*,const void*)=nullptr;
    unsigned char (*forward)(void*,const void*)=nullptr;
    bool (*post)(void*)=nullptr;
    void (*notice)(void*,const char*)=nullptr;
};
// The actual runtime wrapper and tests share this forwarding implementation.
// Engine exceptions and AL status propagate unchanged; no catch/retry is used.
unsigned char ForwardBudgetCall(rb::OneShotPolicy& state,void* retained,const void* source,const CallEnvironment& env) {
    if(!env.eligible(env.user,source)){
        env.notice(env.user,"Refused application: caller, fresh owner or config span failed; forwarding original once");
        return env.forward(env.user,source);
    }
    bool substituted=false;
    const auto result=state.Dispatch(source,rb::ConfigSize,retained,rb::ConfigSize,[&](const void* passed){
        substituted=passed==retained;
        return env.forward(env.user,passed);
    });
    if(!substituted){env.notice(env.user,"Refused application: config copy or one-shot ownership; original forwarded once");return result;}
    if(!result){env.notice(env.user,"Refused application: native factory reported failure; original AL preserved");return result;}
    if(!env.post(env.user)){
        env.notice(env.user,"Refused postcondition: native allocations not verified; no Applied claim, original AL preserved");return result;
    }
    env.notice(env.user,"Applied: native owner budget512 and all four queues have independent 8192-byte vector/staging spans; native AL preserved");
    return result;
}
struct NativeCallContext {uintptr_t caller;};
bool NativeEligible(void* opaque,const void* source) noexcept {
    const auto& context=*static_cast<NativeCallContext*>(opaque);uintptr_t owner=0;
    return context.caller==imageBase+CallRva+5 && Read(imageBase+GlobalRva,owner) && !owner &&
        Readable(reinterpret_cast<uintptr_t>(source),rb::ConfigSize);
}
unsigned char NativeForward(void*,const void* source){return originalFactory(source);}
bool NativePost(void*) noexcept{return VerifyPublishedQueues(imageBase+GlobalRva);}
void NativeNotice(void*,const char* message) noexcept{Log(message);}
unsigned char BudgetCall(const void* config) {
    NativeCallContext context{reinterpret_cast<uintptr_t>(_ReturnAddress())};
    const CallEnvironment environment{&context,NativeEligible,NativeForward,NativePost,NativeNotice};
    return ForwardBudgetCall(policy,retainedConfig.data(),config,environment);
}

bool RestoreCallProtection(FreezeContext& context) noexcept {
    auto& call=context.call;if(!call.writable)return true;
    DWORD old=0;
    if(!context.protect(call.call,5,call.protection,&old))return false;
    call.writable=false;return true;
}
bool NativeWrite(void* opaque) noexcept {
    auto& context=*static_cast<FreezeContext*>(opaque);auto& call=context.call;
    if(!call.writable || !IsCall(call.call,call.expected))return false;
    if(context.requireFresh){
        // Pages and snapshots were qualified/prefaulted before suspension.
        uintptr_t currentOwner=0;
        memcpy(&currentOwner,reinterpret_cast<void*>(context.guards->base+GlobalRva),8);
        if(currentOwner || !context.guards->unchanged())return false;
    }
    memcpy(call.call+1,&call.displacement,4);
    const bool flushed=context.flush(context.process,call.call,5)!=FALSE;
    if(flushed && RestoreCallProtection(context)){call.patched=true;return true;}
    // A protection failure may leave the page writable or read-only. Reacquire
    // write access before restoring ONLY our captured operand, while frozen.
    if(!call.writable){
        DWORD ignored=0;
        if(!context.protect(call.call,5,PAGE_EXECUTE_READWRITE,&ignored)){context.fatal(&context);return false;}
        call.writable=true;
    }
    memcpy(call.call+1,&call.originalDisplacement,4);
    if(!context.flush(context.process,call.call,5)||!RestoreCallProtection(context)){
        context.fatal(&context);return false; // Production never thaws unsafe code.
    }
    return false;
}
void PauseRetry(void*,uint32_t milliseconds) noexcept{Sleep(milliseconds);}
bool Install(const GuardSet& guards) noexcept {
    FreezeContext context{};
    context.guards=&guards;context.processId=GetCurrentProcessId();context.threadId=GetCurrentThreadId();context.process=GetCurrentProcess();
    const auto ntdll=GetModuleHandleW(L"ntdll.dll");const auto proc=ntdll?GetProcAddress(ntdll,"NtQuerySystemInformation"):nullptr;
    if(!proc)return false;
    static_assert(sizeof(proc)==sizeof(context.query));memcpy(&context.query,&proc,sizeof(proc));
    context.bufferBytes=8*1024*1024;
    context.buffer=VirtualAlloc(nullptr,context.bufferBytes,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    if(!context.buffer)return false;
    memset(context.buffer,0,context.bufferBytes);
    auto& call=context.call;call.call=reinterpret_cast<unsigned char*>(imageBase+CallRva);
    call.expected=reinterpret_cast<void*>(originalFactory);
    bool prepared=IsCall(call.call,call.expected);
    if(prepared)memcpy(&call.originalDisplacement,call.call+1,4);
    const auto relay=prepared?NearbyRelay(imageBase+CallRva,reinterpret_cast<void*>(&BudgetCall)):nullptr;
    prepared=relay && RelativeOffset(imageBase+CallRva+5,reinterpret_cast<uintptr_t>(relay),call.displacement);
    if(prepared){prepared=VirtualProtect(call.call,5,PAGE_EXECUTE_READWRITE,&call.protection)!=FALSE;call.writable=prepared;}
    const FreezeOps ops{&context,NativeInventory,NativeOpen,NativeSuspend,NativeInstruction,NativeResume,NativeClose,NativeWrite,NativeFatal};
    FreezeReport report{};uint32_t attempts=0;
    // Also refuse a peer currently in the straight-line original factory.
    // Stable inventories handle ME3's fallback race; no early-phase assertion
    // alone is treated as permission to write executing instruction bytes.
    const bool patched=prepared && FreezeStartupRetry(ops,imageBase+CallRva,imageBase+0x1b84d10,5,105,
        report,attempts,{nullptr,PauseRetry,nullptr},4);
    if(!patched && prepared)LogFreezeFailure("budget CALL",report);
    if(!RestoreCallProtection(context)){
        Log("Fatal: original CALL page protection could not be restored");NativeFatal(&context);
    }
    VirtualFree(context.buffer,0,MEM_RELEASE);
    return patched && call.patched;
}
bool Initialize() noexcept {
    unsigned expected=0;
    if(!initialized.compare_exchange_strong(expected,1)){
        Log("Refused initializer: one-shot startup attempt already consumed");return false;
    }
    const DWORD length=GetModuleFileNameW(ownModule,logPath,32768);
    if(!length || length+5>=32768){logPath[0]=0;return false;}
    memcpy(logPath+length,L".log",5*sizeof(wchar_t));
    Log("Starting synchronous ME3 budget initializer; false logs refusal and does not halt ME3");
    if(!RecognizedExecutable()){Log("Refused: executable SHA256 differs");return false;}
    imageBase=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    GuardSet guards{};uintptr_t owner=0;
    if(!imageBase || !Readable(imageBase+GlobalRva,8) || !guards.prepare(imageBase)){
        Log("Refused: exact live caller/thunk/factory/initializer/copy/budget code pins failed");return false;
    }
    if(!Read(imageBase+GlobalRva,owner)||owner){Log("Refused: renderer global already initialized; no live capacity change");return false;}
    HMODULE pinned=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&BudgetCall),&pinned)||pinned!=ownModule){Log("Refused: module lifetime pin failed");return false;}
    originalFactory=reinterpret_cast<Factory>(imageBase+OriginalTargetRva);
    if(!Install(guards)){Log("Refused: frozen CALL transaction failed; no application claimed");return false;}
    Log("Installed: startup CALL C57779 redirected; budget192->512 only on first eligible native factory invocation; not yet Applied");
    return true;
}
} // namespace

#ifndef CHR_RENDER_BUDGET_TEST
extern "C" __declspec(dllexport) bool ChrBudgetInitialize(void){return Initialize();}
BOOL WINAPI DllMain(HINSTANCE instance,DWORD reason,LPVOID){
    if(reason==DLL_PROCESS_ATTACH){ownModule=instance;DisableThreadLibraryCalls(instance);}
    return TRUE; // No worker, patch, allocation, logging or native call here.
}
#else
namespace {
unsigned checks=0,failures=0;
void Check(bool value){++checks;if(!value){++failures;std::printf("FAIL check %u\n",checks);}}
struct MockCall {
    bool eligible=true,post=true,reenter=false;
    unsigned calls=0,posts=0,notices=0;
    unsigned char status=1;
    const void* received[3]{};
    rb::OneShotPolicy* state=nullptr;void* retained=nullptr;const void* nested=nullptr;
    static bool Eligible(void* p,const void*){return static_cast<MockCall*>(p)->eligible;}
    static unsigned char Forward(void* p,const void* data){
        auto& m=*static_cast<MockCall*>(p);if(m.calls<3)m.received[m.calls]=data;++m.calls;
        if(m.reenter){m.reenter=false;ForwardBudgetCall(*m.state,m.retained,m.nested,m.env());}
        return m.status;
    }
    static bool Post(void* p){auto& m=*static_cast<MockCall*>(p);++m.posts;return m.post;}
    static void Notice(void* p,const char*){++static_cast<MockCall*>(p)->notices;}
    CallEnvironment env(){return {this,Eligible,Forward,Post,Notice};}
};
void TestForwarding(){
    for(unsigned value:{0u,1u,7u,255u})for(bool eligible:{false,true})for(bool post:{false,true}){
        alignas(16) unsigned char source[rb::ConfigSize]{},retained[rb::ConfigSize]{};
        rb::OneShotPolicy state;MockCall m;m.status=static_cast<unsigned char>(value);m.eligible=eligible;m.post=post;
        const auto result=ForwardBudgetCall(state,retained,source,m.env());
        Check(result==value);Check(m.calls==1);Check(m.received[0]==(eligible?retained:source));
        Check(m.posts==unsigned(eligible && value));Check(m.notices==1);
        if(eligible){Check(rb::IsExactBudgetCopy(source,retained));
            Check(ForwardBudgetCall(state,retained,source,m.env())==value);Check(m.calls==2);Check(m.received[1]==source);}
    }
    // Interior pointers and unsupported budgets go to the original same input.
    for(unsigned invalid:{1u,2u}){
        alignas(16) unsigned char source[rb::ConfigSize]{},retained[rb::ConfigSize]{};
        if(invalid==1){uintptr_t ptr=reinterpret_cast<uintptr_t>(source)+7;memcpy(source+3,&ptr,8);}
        else{uint32_t b=511;memcpy(source+rb::BudgetOffset,&b,4);}
        rb::OneShotPolicy state;MockCall m;m.status=123;
        Check(ForwardBudgetCall(state,retained,source,m.env())==123);Check(m.calls==1&&m.received[0]==source&&!m.posts);
    }
    alignas(16) unsigned char source[rb::ConfigSize]{},retained[rb::ConfigSize]{},nested[rb::ConfigSize]{};
    rb::OneShotPolicy state;MockCall m;m.reenter=true;m.state=&state;m.retained=retained;m.nested=nested;
    Check(ForwardBudgetCall(state,retained,source,m.env())==1);Check(m.calls==2);
    Check(m.received[0]==retained && m.received[1]==nested);Check(m.posts==1);
}
struct MockFreeze {
    unsigned inventory=0,opened=0,suspended=0,resumed=0,closed=0,writes=0,fatals=0,pauses=0;
    unsigned peers=3;unsigned mode=0;
    static bool Inventory(void* p,ThreadList& t){auto& m=*static_cast<MockFreeze*>(p);++m.inventory;t.count=m.peers;
        for(size_t i=0;i<t.count;i++)t.ids[i]=static_cast<DWORD>(10+i);
        if(m.mode==1)return false;if(m.mode==6 && m.inventory==2)++t.count;
        if(m.mode==7 && m.inventory==2)t.ids[0]=22;return true;}
    static HANDLE Open(void* p,DWORD id){auto& m=*static_cast<MockFreeze*>(p);++m.opened;
        return m.mode==2&&id==11?nullptr:reinterpret_cast<HANDLE>(uintptr_t(id));}
    static DWORD Suspend(void* p,HANDLE h){auto& m=*static_cast<MockFreeze*>(p);
        if(m.mode==3&&reinterpret_cast<uintptr_t>(h)==11)return DWORD(-1);++m.suspended;return 0;}
    static bool Instruction(void* p,HANDLE,uintptr_t& ip){auto& m=*static_cast<MockFreeze*>(p);ip=m.mode==5?0x1002:0x4000;return m.mode!=4;}
    static DWORD Resume(void* p,HANDLE){auto& m=*static_cast<MockFreeze*>(p);++m.resumed;return m.mode==9?DWORD(-1):1;}
    static void Close(void* p,HANDLE){++static_cast<MockFreeze*>(p)->closed;}
    static bool Write(void* p){auto& m=*static_cast<MockFreeze*>(p);++m.writes;return m.mode!=8;}
    static void Fatal(void* p){++static_cast<MockFreeze*>(p)->fatals;}
    static void Pause(void* p,uint32_t){++static_cast<MockFreeze*>(p)->pauses;}
    FreezeOps ops(){return {this,Inventory,Open,Suspend,Instruction,Resume,Close,Write,Fatal};}
};
void TestFreeze(){
    for(unsigned mode=0;mode<=9;mode++){
        MockFreeze mock;mock.mode=mode;FreezeReport r{};
        const bool ok=FreezeAndWrite(mock.ops(),0x1000,0x2000,5,5,&r);
        Check(ok==(mode==0));Check(mock.writes==unsigned(mode==0||mode==8||mode==9));
        if(mode!=9){Check(mock.resumed==mock.suspended);Check(mock.closed==mock.opened-unsigned(mode==2));}
        else Check(mock.fatals==1);
    }
    MockFreeze noPeer;noPeer.peers=0;Check(FreezeAndWrite(noPeer.ops(),0x1000,0x2000));
    Check(noPeer.inventory==2 && noPeer.writes==1 && !noPeer.suspended);
    for(unsigned mode:{6u,7u}){
        MockFreeze m;m.mode=mode;FreezeReport report{};uint32_t attempts=0;
        Check(FreezeStartupRetry(m.ops(),0x1000,0x2000,5,5,report,attempts,{&m,MockFreeze::Pause,nullptr},4));
        Check(attempts==2 && m.pauses==1 && m.writes==1 && m.resumed==m.suspended);
    }
}
unsigned flushes=0,protects=0;unsigned failFlush=0,failProtect=0;unsigned transactionFatal=0;
BOOL WINAPI MockFlush(HANDLE,LPCVOID,SIZE_T){++flushes;return flushes!=failFlush;}
BOOL WINAPI MockProtect(LPVOID,SIZE_T,DWORD,PDWORD old){++protects;*old=PAGE_EXECUTE_READWRITE;return protects!=failProtect;}
void TransactionFatal(void*){++transactionFatal;}
void TestTransaction(){
    unsigned char code[]{0xe8,0x11,0,0,0};
    for(unsigned mode=0;mode<4;mode++){
        code[1]=0x11;flushes=protects=transactionFatal=0;failFlush=mode==1?1:mode==3?2:0;failProtect=mode==2?1:0;
        FreezeContext c{};c.requireFresh=false;c.flush=MockFlush;c.protect=MockProtect;c.fatal=TransactionFatal;
        c.call={code,code+5+0x11,0x22,0x11,PAGE_EXECUTE_READ,true,false};
        if(mode==3){failFlush=1;failProtect=1;} // flush rollback succeeds, protection retry fails -> fatal.
        const bool ok=NativeWrite(&c);
        Check(ok==(mode==0));Check(code[1]==(mode==0?0x22:0x11));Check(c.call.patched==ok);
        Check(transactionFatal==unsigned(mode==3));
    }
    code[1]=0x11;FreezeContext c{};c.requireFresh=false;c.call={code,code+5+0x12,0x22,0x11,PAGE_EXECUTE_READ,true,false};
    Check(!NativeWrite(&c));Check(code[1]==0x11);
}
unsigned nativeCalls=0;unsigned char nativeStatus=1;const void* nativeArgument=nullptr;
uintptr_t fakePublishAddress=0,fakePublishOwner=0;
unsigned char FakeNative(const void* p){
    ++nativeCalls;nativeArgument=p;
    if(fakePublishAddress)memcpy(reinterpret_cast<void*>(fakePublishAddress),&fakePublishOwner,8);
    return nativeStatus;
}
void TestActualWrapper(uintptr_t validOwner){
    // Sparse synthetic image: no game image/process is inspected or executed.
    constexpr size_t bytes=GlobalRva+4096;
    auto* image=static_cast<unsigned char*>(VirtualAlloc(nullptr,bytes,MEM_RESERVE,PAGE_NOACCESS));
    Check(image!=nullptr);if(!image)return;
    auto* callPage=image+(CallRva&~uintptr_t(4095));
    auto* globalPage=image+(GlobalRva&~uintptr_t(4095));
    Check(VirtualAlloc(callPage,4096,MEM_COMMIT,PAGE_READWRITE)!=nullptr);
    Check(VirtualAlloc(globalPage,4096,MEM_COMMIT,PAGE_READWRITE)!=nullptr);
    unsigned char caller[]{0x48,0x83,0xec,0x28,0xe8,0,0,0,0,0x48,0x83,0xc4,0x28,0xc3};
    auto* invoke=image+CallRva-4;memcpy(invoke,caller,sizeof(caller));
    auto* relay=NearbyRelay(reinterpret_cast<uintptr_t>(image+CallRva),reinterpret_cast<void*>(&BudgetCall));
    Check(relay!=nullptr);if(!relay)return;
    int32_t offset=0;Check(RelativeOffset(reinterpret_cast<uintptr_t>(image+CallRva+5),reinterpret_cast<uintptr_t>(relay),offset));
    memcpy(image+CallRva+1,&offset,4);DWORD old=0;
    Check(VirtualProtect(callPage,4096,PAGE_EXECUTE_READ,&old)!=FALSE);
    Check(FlushInstructionCache(GetCurrentProcess(),invoke,sizeof(caller))!=FALSE);
    imageBase=reinterpret_cast<uintptr_t>(image);originalFactory=FakeNative;
    alignas(16) unsigned char source[rb::ConfigSize]{};
    // Direct C++ call has the wrong return address: exact pointer and AL pass.
    nativeStatus=255;unsigned before=nativeCalls;
    Check(BudgetCall(source)==255);Check(nativeCalls==before+1);Check(nativeArgument==source);
    Check(policy.State()==rb::Phase::Fresh);
    // Existing CALL->leaf relay reaches the real eligible wrapper. Fake native
    // publishes the already validated native-layout synthetic queue owner.
    fakePublishAddress=imageBase+GlobalRva;fakePublishOwner=validOwner;
    const auto fn=reinterpret_cast<Factory>(invoke);before=nativeCalls;
    Check(fn(source)==255);Check(nativeCalls==before+1);Check(nativeArgument==retainedConfig.data());
    Check(rb::IsExactBudgetCopy(source,retainedConfig.data()));Check(policy.State()==rb::Phase::Complete);
    before=nativeCalls;Check(fn(source)==255);Check(nativeCalls==before+1);Check(nativeArgument==source);
    fakePublishAddress=0;fakePublishOwner=0;imageBase=0;originalFactory=nullptr;
    VirtualFree(image,0,MEM_RELEASE);
}
void TestRelayAndPost(){
    auto* arena=static_cast<unsigned char*>(VirtualAlloc(nullptr,4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));Check(arena!=nullptr);if(!arena)return;
    unsigned char caller[]{0x48,0x83,0xec,0x28,0xe8,0,0,0,0,0x48,0x83,0xc4,0x28,0xc3};
    memcpy(arena,caller,sizeof(caller));auto* relay=NearbyRelay(reinterpret_cast<uintptr_t>(arena+4),reinterpret_cast<void*>(&FakeNative));
    Check(relay!=nullptr);if(!relay)return;
    int32_t d=0;Check(RelativeOffset(reinterpret_cast<uintptr_t>(arena+9),reinterpret_cast<uintptr_t>(relay),d));memcpy(arena+5,&d,4);
    DWORD old=0;Check(VirtualProtect(arena,4096,PAGE_EXECUTE_READ,&old)!=FALSE);Check(FlushInstructionCache(GetCurrentProcess(),arena,sizeof(caller))!=FALSE);
    auto fn=reinterpret_cast<Factory>(arena);unsigned char input=9;
    for(unsigned char status:{static_cast<unsigned char>(0),static_cast<unsigned char>(1),static_cast<unsigned char>(255)}){
        nativeStatus=status;const unsigned before=nativeCalls;Check(fn(&input)==status);Check(nativeCalls==before+1);Check(nativeArgument==&input);}
    Check(!RelativeOffset(0,0x80000000u,d));Check(RelativeOffset(0x80000000u,0,d)&&d==INT32_MIN);
    Check(!VerifyPublishedQueues(0));uintptr_t global=0;Check(!VerifyPublishedQueues(reinterpret_cast<uintptr_t>(&global)));
    auto* owner=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x2000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));Check(owner!=nullptr);if(!owner)return;
    global=reinterpret_cast<uintptr_t>(owner);uint32_t budget=512;memcpy(owner+0x46c,&budget,4);
    constexpr uintptr_t offsets[]{0x858,0x860,0x890,0x898};
    std::array<unsigned char*,4> headers{},buffers{};
    for(size_t i=0;i<4;i++){
        headers[i]=static_cast<unsigned char*>(VirtualAlloc(nullptr,4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
        buffers[i]=static_cast<unsigned char*>(VirtualAlloc(nullptr,16384,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
        Check(headers[i]&&buffers[i]);if(!headers[i]||!buffers[i])return;
        uintptr_t q=reinterpret_cast<uintptr_t>(headers[i]);memcpy(owner+offsets[i],&q,8);
        uintptr_t begin=reinterpret_cast<uintptr_t>(buffers[i]),end=begin+8192;memcpy(headers[i]+8,&begin,8);memcpy(headers[i]+0x10,&begin,8);
        memcpy(headers[i]+0x18,&end,8);memcpy(headers[i]+0x28,&end,8);memcpy(headers[i]+0x34,&budget,4);
    }
    Check(VerifyPublishedQueues(reinterpret_cast<uintptr_t>(&global)));
    TestActualWrapper(global);
    uint32_t invalid=192;memcpy(headers[2]+0x34,&invalid,4);Check(!VerifyPublishedQueues(reinterpret_cast<uintptr_t>(&global)));
    memcpy(headers[2]+0x34,&budget,4);invalid=513;memcpy(headers[3]+0x30,&invalid,4);Check(!VerifyPublishedQueues(reinterpret_cast<uintptr_t>(&global)));
    invalid=0;memcpy(headers[3]+0x30,&invalid,4);uintptr_t alias=reinterpret_cast<uintptr_t>(headers[0]);memcpy(owner+offsets[3],&alias,8);
    Check(!VerifyPublishedQueues(reinterpret_cast<uintptr_t>(&global)));
    for(size_t i=0;i<4;i++){VirtualFree(headers[i],0,MEM_RELEASE);VirtualFree(buffers[i],0,MEM_RELEASE);}VirtualFree(owner,0,MEM_RELEASE);VirtualFree(arena,0,MEM_RELEASE);
}
} // namespace
int main(){
    // Reference otherwise production-only static functions without initializing
    // or inspecting any game process. CNG hashes only this literal input.
    (void)&Initialize;(void)&Log;(void)&BudgetCall;
    Check(HashMemory("abc",3,"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    Check(!HashMemory("abd",3,"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    TestForwarding();TestFreeze();TestTransaction();TestRelayAndPost();
    std::printf("Render budget runtime: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
#endif
