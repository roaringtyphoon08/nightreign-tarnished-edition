// Original mod code. Narrow fallback for locally installed ER creator movies.
// Native cache remains authoritative; no global cache setting is modified.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#pragma comment(lib, "bcrypt.lib")

namespace {
struct Asset { const wchar_t* name; const wchar_t* relative; const char* hash; std::string disk; };
#include "creator_assets.generated.h"
constexpr char ExeHash[] = "9545e8732919bb6a63904cb73223641b3c4f9a67869be5722612acca413e8b3a";
constexpr uintptr_t LookupCall = 0xec46fa, LookupRva = 0xec6520;
constexpr uintptr_t LoadCall = 0xec67c3, LoadRva = 0xebdeb0;
constexpr uintptr_t CacheSlot = 0x2cb4540, CacheRva = 0xeb8ca0, DiskRva = 0x12baa30;
using Lookup = void* (*)(void*, void*, const void*);
using Load = void* (*)(void*, void*, const wchar_t*);
using Open = void* (*)(void*, const char*, int, int);
Lookup originalLookup = nullptr;
Load originalLoad = nullptr;
Open originalCache = nullptr, diskOpen = nullptr;
std::atomic<bool> enabled{false};
HMODULE ownModule = nullptr;
struct Context { const Asset* asset; const char* token; };
thread_local Context context{};
struct Scope {
    Context previous;
    explicit Scope(Context next) : previous(context) { context = next; }
    ~Scope() { context = previous; }
};

// No allocation or file work in these callbacks. Unrecognized nested scopes
// shadow their parent, preventing an unrelated font from borrowing a creator.
const Asset* FindAsset(const wchar_t* name) {
    if (!name) return nullptr;
    __try {
        for (const auto& asset : assets) {
            size_t i = 0;
            for (; i < 96; ++i) {
                wchar_t value = name[i];
                if (value >= L'A' && value <= L'Z') value += L'a' - L'A';
                if (value != asset.name[i]) break;
                if (!value) return &asset;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
    return nullptr;
}
const Asset* DescriptorAsset(const void* descriptor) {
    __try {
        return descriptor ? FindAsset(*reinterpret_cast<const wchar_t* const*>(
            static_cast<const unsigned char*>(descriptor) + 8)) : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
bool CopyToken(const wchar_t* source, char (&output)[512]) {
    if (!source) return false;
    __try {
        for (size_t i = 0; i < sizeof(output); ++i) {
            const wchar_t value = source[i];
            if (value > 127) return false; // observed ME3 resource tokens are ASCII
            output[i] = static_cast<char>(value);
            if (!value) return i != 0;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    return false;
}
bool TokenEquals(const char* path, const char* token) {
    if (!path || !token) return false;
    __try {
        for (size_t i = 0; i < 512; ++i) {
            if (path[i] != token[i]) return false;
            if (!path[i]) return true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    return false;
}
void* LookupHook(void* self, void* output, const void* descriptor) {
    Scope scope({DescriptorAsset(descriptor), nullptr});
    return originalLookup(self, output, descriptor);
}
void* LoadHook(void* self, void* output, const wchar_t* path) {
    char token[512]{};
    Scope scope({context.asset, CopyToken(path, token) ? token : nullptr});
    return originalLoad(self, output, path);
}
void* CacheHook(void* self, const char* path, int flags, int mode) {
    void* result = originalCache(self, path, flags, mode);
    if (result || !enabled.load(std::memory_order_acquire) || !context.asset ||
        !TokenEquals(path, context.token)) return result;
    return diskOpen(self, context.asset->disk.c_str(), flags, mode);
}

void Log(const char* message) {
    wchar_t buffer[32768];
    if (!GetModuleFileNameW(ownModule, buffer, 32768)) return;
    const std::wstring path = std::wstring(buffer) + L".log";
    HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ,
        nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD written;
    WriteFile(file, message, static_cast<DWORD>(strlen(message)), &written, nullptr);
    WriteFile(file, "\r\n", 2, &written, nullptr);
    CloseHandle(file);
}
bool HashMatches(const wchar_t* path, const char* expected) {
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool ok = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0;
    if (ok) ok = BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0;
    std::vector<unsigned char> buffer(1024 * 1024);
    DWORD count;
    while (ok) {
        if (!ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &count, nullptr)) { ok = false; break; }
        if (!count) break;
        ok = BCryptHashData(hash, buffer.data(), count, 0) >= 0;
    }
    unsigned char digest[32]{};
    if (ok) ok = BCryptFinishHash(hash, digest, sizeof(digest), 0) >= 0;
    if (hash) BCryptDestroyHash(hash);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    CloseHandle(file);
    char hex[65]{};
    for (size_t i = 0; i < 32; ++i) sprintf_s(hex + i * 2, 3, "%02x", digest[i]);
    return ok && strcmp(hex, expected) == 0;
}
bool PrepareAssets(const std::wstring& root) {
    for (auto& asset : assets) {
        const std::wstring path = root + L"\\" + asset.relative;
        if (!HashMatches(path.c_str(), asset.hash)) return false;
        const int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
            path.c_str(), -1, nullptr, 0, nullptr, nullptr);
        if (length <= 1) return false;
        asset.disk.resize(static_cast<size_t>(length));
        if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, path.c_str(), -1,
            asset.disk.data(), length, nullptr, nullptr)) return false;
        asset.disk.resize(static_cast<size_t>(length - 1));
    }
    return true;
}
bool RelativeOffset(uintptr_t from, uintptr_t to, int32_t& result) {
    const int64_t delta = static_cast<int64_t>(to) - static_cast<int64_t>(from);
    if (delta < INT32_MIN || delta > INT32_MAX) return false;
    result = static_cast<int32_t>(delta);
    return true;
}
void* NearbyRelay(uintptr_t call, void* target) {
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const uintptr_t granularity = info.dwAllocationGranularity;
    const uintptr_t origin = call & ~(granularity - 1);
    for (uintptr_t distance = granularity; distance < 0x7fff0000; distance += granularity) {
        for (int direction : {1, -1}) {
            if (direction < 0 && distance > origin) continue;
            const uintptr_t address = direction > 0 ? origin + distance : origin - distance;
            int32_t displacement;
            if (!RelativeOffset(call + 5, address, displacement)) continue;
            auto relay = static_cast<unsigned char*>(VirtualAlloc(reinterpret_cast<void*>(address),
                4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
            if (!relay) continue;
            unsigned char code[] = {0x48,0xb8,0,0,0,0,0,0,0,0,0xff,0xe0};
            memcpy(code + 2, &target, sizeof(target));
            memcpy(relay, code, sizeof(code));
            DWORD old;
            if (!VirtualProtect(relay, 4096, PAGE_EXECUTE_READ, &old)) {
                VirtualFree(relay, 0, MEM_RELEASE); return nullptr;
            }
            FlushInstructionCache(GetCurrentProcess(), relay, sizeof(code));
            return relay;
        }
    }
    return nullptr;
}
bool IsCall(const unsigned char* call, const void* expected) {
    int32_t offset;
    memcpy(&offset, call + 1, sizeof(offset));
    return *call == 0xe8 && call + 5 + offset == expected;
}
bool InstallCall(unsigned char* call, void* expected, void* replacement) {
    if (!IsCall(call, expected)) return false;
    void* relay = NearbyRelay(reinterpret_cast<uintptr_t>(call), replacement);
    if (!relay) return false;
    int32_t offset;
    DWORD old;
    if (!RelativeOffset(reinterpret_cast<uintptr_t>(call + 5), reinterpret_cast<uintptr_t>(relay), offset) ||
        !VirtualProtect(call, 5, PAGE_EXECUTE_READWRITE, &old)) {
        VirtualFree(relay, 0, MEM_RELEASE); return false;
    }
    memcpy(call + 1, &offset, sizeof(offset));
    FlushInstructionCache(GetCurrentProcess(), call, 5);
    DWORD ignored;
    if (!VirtualProtect(call, 5, old, &ignored)) Log("Warning: call protection restore failed");
    return true;
}
bool InstallSlot(void** slot, void* expected, void* replacement) {
    if (*slot != expected) return false;
    DWORD old;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) return false;
    const bool changed = InterlockedCompareExchangePointer(slot, replacement, expected) == expected;
    DWORD ignored;
    if (!VirtualProtect(slot, sizeof(void*), old, &ignored)) Log("Warning: vtable protection restore failed");
    return changed;
}
[[maybe_unused]] DWORD WINAPI Initialize(void*) {
    wchar_t path[32768];
    if (!GetModuleFileNameW(nullptr, path, 32768) || !HashMatches(path, ExeHash)) {
        Log("Refused: executable hash mismatch"); return 0;
    }
    if (!GetModuleFileNameW(ownModule, path, 32768)) return 0;
    std::wstring root(path);
    root.resize(root.find_last_of(L"\\/")); // natives
    root.resize(root.find_last_of(L"\\/")); // package
    if (!PrepareAssets(root)) { Log("Refused: creator assets missing or hash mismatch"); return 0; }
    auto base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
    originalLookup = reinterpret_cast<Lookup>(base + LookupRva);
    originalLoad = reinterpret_cast<Load>(base + LoadRva);
    originalCache = reinterpret_cast<Open>(base + CacheRva);
    diskOpen = reinterpret_cast<Open>(base + DiskRva);
    auto slot = reinterpret_cast<void**>(base + CacheSlot);
    if (!IsCall(base + LookupCall, reinterpret_cast<void*>(originalLookup)) ||
        !IsCall(base + LoadCall, reinterpret_cast<void*>(originalLoad)) ||
        *slot != reinterpret_cast<void*>(originalCache)) {
        Log("Refused: runtime call targets or cache vtable differ"); return 0;
    }
    HMODULE pinned;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&CacheHook), &pinned)) { Log("Refused: module pin failed"); return 0; }
    // Loader-time installation only, before player-driven menu construction.
    // A partial installation stays disabled and all wrappers pass through.
    if (!InstallCall(base + LookupCall, reinterpret_cast<void*>(originalLookup), reinterpret_cast<void*>(&LookupHook)) ||
        !InstallCall(base + LoadCall, reinterpret_cast<void*>(originalLoad), reinterpret_cast<void*>(&LoadHook)) ||
        !InstallSlot(slot, reinterpret_cast<void*>(originalCache), reinterpret_cast<void*>(&CacheHook))) {
        Log("Refused: patch installation failed; fallback disabled"); return 0;
    }
    enabled.store(true, std::memory_order_release);
    Log("Installed: verified creator registry, cache miss only, exact scoped resource token; native font/cache paths preserved");
    return 0;
}
} // namespace

#ifndef CHR_CREATOR_LOAD_TEST
BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        ownModule = instance;
        HANDLE worker = CreateThread(nullptr, 0, Initialize, nullptr, 0, nullptr);
        if (worker) CloseHandle(worker);
    }
    return TRUE;
}
#else
namespace {
std::atomic<int> checks{0};
int cacheCalls = 0, diskCalls = 0;
void* cacheResult = nullptr;
void* diskResult = reinterpret_cast<void*>(0x12345678);
void* expectedSelf = reinterpret_cast<void*>(uintptr_t{0x87654321});
const char* lastDisk = nullptr;
int nestedKind = 0;
void Check(bool ok) { const int number = checks.fetch_add(1) + 1; if (!ok) { printf("FAIL check %d\n", number); ExitProcess(1); } }
void* FakeCache(void* self, const char*, int flags, int mode) {
    Check(self == expectedSelf && flags == 33 && mode == 438); ++cacheCalls; return cacheResult;
}
void* FakeDisk(void* self, const char* path, int flags, int mode) {
    Check(self == expectedSelf && flags == 33 && mode == 438); ++diskCalls; lastDisk = path; return diskResult;
}
struct Descriptor { uintptr_t unknown; const wchar_t* name; };
void* FakeLoad(void* self, void* output, const wchar_t*) {
    const int before = diskCalls;
    Check(CacheHook(self, "font.swf", 33, 438) == cacheResult);
    Check(diskCalls == before);
    void* result = CacheHook(self, "\\\\me3??3", 33, 438);
    if (nestedKind) {
        const int kind = nestedKind;
        nestedKind = 0;
        const Context parent = context;
        Descriptor child{0, kind == 1 ? L"01_000_NativeMenu" : assets[1].name};
        const int previous = diskCalls;
        LookupHook(self, output, &child);
        Check(diskCalls == previous + (kind == 2 ? 1 : 0));
        if (kind == 2) Check(lastDisk == assets[1].disk.c_str());
        Check(context.asset == parent.asset && context.token == parent.token);
    }
    *static_cast<void**>(output) = result;
    return output;
}
void* FakeLookup(void* self, void* output, const void*) { return LoadHook(self, output, L"\\\\me3??3"); }
DWORD WINAPI CheckOtherThread(void*) {
    Check(!context.asset && !context.token);
    const int previous = diskCalls;
    Check(CacheHook(expectedSelf, "\\\\me3??3", 33, 438) == nullptr);
    Check(diskCalls == previous);
    Descriptor descriptor{0, assets[1].name};
    void* output = nullptr;
    Check(LookupHook(expectedSelf, &output, &descriptor) == &output && output == diskResult);
    Check(lastDisk == assets[1].disk.c_str());
    Check(!context.asset && !context.token);
    return 0;
}
void* PatchedCaller(void* target, void* replacement) {
    auto code = static_cast<unsigned char*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    Check(code != nullptr);
    unsigned char bytes[] = {0x48,0x83,0xec,0x28,0xe8,0,0,0,0,0x48,0x83,0xc4,0x28,0xc3};
    memcpy(code, bytes, sizeof(bytes));
    void* relay = NearbyRelay(reinterpret_cast<uintptr_t>(code + 4), target);
    Check(relay != nullptr);
    int32_t offset;
    Check(RelativeOffset(reinterpret_cast<uintptr_t>(code + 9), reinterpret_cast<uintptr_t>(relay), offset));
    memcpy(code + 5, &offset, sizeof(offset));
    Check(InstallCall(code + 4, relay, replacement));
    Check(!InstallCall(code + 4, relay, replacement));
    return code;
}
}
int main(int argc, char** argv) {
    for (auto& asset : assets) asset.disk = "C:\\fixture\\" + std::to_string(&asset - assets) + ".gfx";
    originalLookup = FakeLookup; originalLoad = FakeLoad; originalCache = FakeCache; diskOpen = FakeDisk;
    enabled.store(true);
    auto invoke = reinterpret_cast<Lookup>(PatchedCaller(reinterpret_cast<void*>(&FakeLookup), reinterpret_cast<void*>(&LookupHook)));
    // Exercise both real CALL relays, plus the vtable patch and four-argument ABI.
    auto loadInvoke = reinterpret_cast<Load>(PatchedCaller(reinterpret_cast<void*>(&FakeLoad), reinterpret_cast<void*>(&LoadHook)));
    void* slot = reinterpret_cast<void*>(&FakeCache);
    Check(InstallSlot(&slot, reinterpret_cast<void*>(&FakeCache), reinterpret_cast<void*>(&CacheHook)));
    Check(!InstallSlot(&slot, reinterpret_cast<void*>(&FakeCache), reinterpret_cast<void*>(&CacheHook)));
    for (const auto& asset : assets) {
        Descriptor descriptor{0, asset.name};
        void* output = nullptr;
        Check(invoke(expectedSelf, &output, &descriptor) == &output && output == diskResult);
        Check(lastDisk == asset.disk.c_str() && !context.asset && !context.token);
    }
    Descriptor known{0, L"04_000_ChrMake_Top"}, unknown{0, L"04_999_ChrMake_Unsupported"};
    void* output = nullptr;
    const int before = diskCalls;
    invoke(expectedSelf, &output, &unknown);
    Check(output == nullptr && diskCalls == before);
    invoke(expectedSelf, &output, nullptr);
    Check(output == nullptr && diskCalls == before);
    cacheResult = reinterpret_cast<void*>(0xabcdef);
    invoke(expectedSelf, &output, &known);
    Check(output == cacheResult && diskCalls == before);
    cacheResult = nullptr;
    enabled.store(false);
    invoke(expectedSelf, &output, &known);
    Check(output == nullptr && diskCalls == before);
    enabled.store(true);
    nestedKind = 1;
    invoke(expectedSelf, &output, &known);
    Check(output == diskResult && diskCalls == before + 1);
    nestedKind = 2;
    invoke(expectedSelf, &output, &known);
    Check(output == diskResult && diskCalls == before + 3);
    {
        Scope scope({&assets[0], nullptr});
        Check(loadInvoke(expectedSelf, &output, L"wrong-token") == &output && output == nullptr);
        Check(loadInvoke(expectedSelf, &output, L"\\\\me3??3") == &output && output == diskResult);
        Check(!context.token);
        Scope tokenScope({&assets[0], "\\\\me3??3"});
        Check(reinterpret_cast<Open>(slot)(expectedSelf, "\\\\me3??3", 33, 438) == diskResult);
        HANDLE worker = CreateThread(nullptr, 0, CheckOtherThread, nullptr, 0, nullptr);
        Check(worker != nullptr);
        Check(WaitForSingleObject(worker, 5000) == WAIT_OBJECT_0);
        CloseHandle(worker);
        Check(context.asset == &assets[0] && TokenEquals(context.token, "\\\\me3??3"));
        Check(CacheHook(expectedSelf, "\\\\me3??3", 33, 438) == diskResult);
        Check(lastDisk == assets[0].disk.c_str());
    }
    diskResult = nullptr;
    invoke(expectedSelf, &output, &known);
    Check(output == nullptr);
    char token[512]{};
    Check(!CopyToken(nullptr, token));
    Check(!CopyToken(L"\u00e9", token));
    Check(!FindAsset(L"04_000_chrmake_top.gfx"));
    Check(!FindAsset(reinterpret_cast<const wchar_t*>(uintptr_t{1})));
    Check(!DescriptorAsset(reinterpret_cast<const void*>(uintptr_t{1})));
    Check(!TokenEquals("font.swf", "\\\\me3??3"));
    wchar_t tooLong[513];
    for (auto& letter : tooLong) letter = L'x';
    tooLong[512] = 0;
    Check(!CopyToken(tooLong, token));
    int32_t offset;
    Check(!RelativeOffset(0, 0x80000000, offset));
    if (argc == 2) {
        const int size = MultiByteToWideChar(CP_UTF8, 0, argv[1], -1, nullptr, 0);
        std::wstring root(static_cast<size_t>(size), L'\0');
        Check(MultiByteToWideChar(CP_UTF8, 0, argv[1], -1, root.data(), size) == size);
        root.pop_back();
        Check(PrepareAssets(root));
        const char* actualHash = assets[0].hash;
        assets[0].hash = ExeHash;
        Check(!PrepareAssets(root)); // present but unrecognized content refuses the entire registry
        assets[0].hash = actualHash;
        Check(PrepareAssets(root));
        Check(!PrepareAssets(root + L"\\missing-directory"));
    }
    printf("PASS: %d checks; %d native cache calls, %d bounded disk calls; call/vtable ABI, cache hits, nesting, exact tokens, registry and asset guards\n", checks.load(), cacheCalls, diskCalls);
    return 0;
}
#endif
