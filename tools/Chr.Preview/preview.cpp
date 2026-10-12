// Preview-only outfit fallback. No save, equipment, or character-selection writes.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include <cstdint>
#include <cstring>
#include <vector>
#include <string>
#include <limits>
#include <cstdio>
#pragma comment(lib, "bcrypt.lib")

namespace {
using Lookup = int (*)(void*, unsigned char);
Lookup original = nullptr;
constexpr uintptr_t CallRva = 0x9d8f25, LookupRva = 0x1e55c0;
constexpr char ExpectedHash[] = "9545e8732919bb6a63904cb73223641b3c4f9a67869be5722612acca413e8b3a";
HMODULE ownModule = nullptr;

int PreviewOutfit(void* storage, unsigned char hero) {
    const int value = original(storage, hero);
    return hero == 11 && value == -1 ? 51000 : value;
}

void Log(const char* message) {
    wchar_t path[32768];
    if (!GetModuleFileNameW(ownModule, path, 32768)) return;
    std::wstring file(path);
    file += L".log";
    HANDLE output = CreateFileW(file.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ,
        nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (output == INVALID_HANDLE_VALUE) return;
    DWORD written;
    WriteFile(output, message, static_cast<DWORD>(strlen(message)), &written, nullptr);
    WriteFile(output, "\r\n", 2, &written, nullptr);
    CloseHandle(output);
}

bool RecognizedExecutable() {
    wchar_t path[32768];
    if (!GetModuleFileNameW(nullptr, path, 32768)) return false;
    HANDLE input = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (input == INVALID_HANDLE_VALUE) return false;
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool ok = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0;
    if (ok) ok = BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0;
    std::vector<unsigned char> buffer(1024 * 1024);
    DWORD read = 0;
    while (ok) {
        if (!ReadFile(input, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr)) { ok = false; break; }
        if (!read) break;
        ok = BCryptHashData(hash, buffer.data(), read, 0) >= 0;
    }
    unsigned char digest[32]{};
    if (ok) ok = BCryptFinishHash(hash, digest, sizeof(digest), 0) >= 0;
    if (hash) BCryptDestroyHash(hash);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    CloseHandle(input);
    char hex[65]{};
    for (size_t i = 0; i < 32; ++i) sprintf_s(hex + i * 2, 3, "%02x", digest[i]);
    return ok && strcmp(hex, ExpectedHash) == 0;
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
            // Tail jump: no stack adjustment or unwind metadata required here.
            unsigned char code[] = {0x48, 0xb8, 0,0,0,0,0,0,0,0, 0xff, 0xe0};
            memcpy(code + 2, &target, sizeof(target));
            memcpy(relay, code, sizeof(code));
            DWORD previous;
            if (!VirtualProtect(relay, 4096, PAGE_EXECUTE_READ, &previous)) {
                VirtualFree(relay, 0, MEM_RELEASE); return nullptr;
            }
            FlushInstructionCache(GetCurrentProcess(), relay, sizeof(code));
            return relay;
        }
    }
    return nullptr;
}

// Called only during startup before the selector can execute this call site.
bool InstallCall(unsigned char* call, void* expected, void* replacement) {
    int32_t oldOffset;
    memcpy(&oldOffset, call + 1, sizeof(oldOffset));
    if (*call != 0xe8 || call + 5 + oldOffset != expected) return false;
    auto relay = NearbyRelay(reinterpret_cast<uintptr_t>(call), replacement);
    if (!relay) return false;
    int32_t offset;
    if (!RelativeOffset(reinterpret_cast<uintptr_t>(call + 5), reinterpret_cast<uintptr_t>(relay), offset)) {
        VirtualFree(relay, 0, MEM_RELEASE); return false;
    }
    DWORD protection;
    if (!VirtualProtect(call, 5, PAGE_EXECUTE_READWRITE, &protection)) {
        VirtualFree(relay, 0, MEM_RELEASE); return false;
    }
    memcpy(call + 1, &offset, sizeof(offset)); // opcode remains CALL rel32
    FlushInstructionCache(GetCurrentProcess(), call, 5);
    DWORD ignored;
    if (!VirtualProtect(call, 5, protection, &ignored)) Log("Warning: could not restore call-page protection");
    return true; // Relay remains allocated until process exit.
}

// The pinned lookup begins with two complete, non-relative instructions. A
// startup-only entry hook allows a separate selection probe to use the same
// missing-outfit fallback outside the selector image path too.
bool InstallLookup(unsigned char* entry) {
    const unsigned char expected[] = {0x4c,0x8b,0x41,0x08,0x49,0x8b,0xc8};
    if (memcmp(entry, expected, sizeof(expected))) return false;
    auto trampoline = static_cast<unsigned char*>(VirtualAlloc(nullptr, 4096,
        MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (!trampoline) return false;
    memcpy(trampoline, expected, sizeof(expected));
    // JMP [RIP+0] avoids modifying any register after the displaced instructions.
    const unsigned char jump[] = {0xff,0x25,0,0,0,0};
    memcpy(trampoline + 7, jump, sizeof(jump));
    auto continuation = entry + 7;
    memcpy(trampoline + 13, &continuation, sizeof(continuation));
    DWORD old;
    if (!VirtualProtect(trampoline, 4096, PAGE_EXECUTE_READ, &old)) {
        VirtualFree(trampoline, 0, MEM_RELEASE); return false;
    }
    FlushInstructionCache(GetCurrentProcess(), trampoline, 21);
    auto relay = NearbyRelay(reinterpret_cast<uintptr_t>(entry), reinterpret_cast<void*>(&PreviewOutfit));
    if (!relay) { VirtualFree(trampoline, 0, MEM_RELEASE); return false; }
    int32_t offset;
    if (!RelativeOffset(reinterpret_cast<uintptr_t>(entry + 5), reinterpret_cast<uintptr_t>(relay), offset) ||
        !VirtualProtect(entry, 7, PAGE_EXECUTE_READWRITE, &old)) {
        VirtualFree(relay, 0, MEM_RELEASE); VirtualFree(trampoline, 0, MEM_RELEASE); return false;
    }
    original = reinterpret_cast<Lookup>(trampoline);
    unsigned char patch[] = {0xe9,0,0,0,0,0x90,0x90};
    memcpy(patch + 1, &offset, 4);
    memcpy(entry, patch, 7);
    FlushInstructionCache(GetCurrentProcess(), entry, 7);
    DWORD ignored;
    if (!VirtualProtect(entry, 7, old, &ignored)) Log("Warning: lookup page protection restore failed");
    return true;
}

DWORD WINAPI Initialize(void*) {
    if (!RecognizedExecutable()) { Log("Refused: executable hash mismatch"); return 0; }
    auto base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
    // Validate surrounding selector instructions as well as the direct call.
    const unsigned char before[] = {0x0f,0xb6,0xd0,0x48,0x8b,0xcb};
    const unsigned char after[] = {0x89,0x74,0x24,0x30};
    if (memcmp(base + CallRva - sizeof(before), before, sizeof(before)) ||
        memcmp(base + CallRva + 5, after, sizeof(after))) {
        Log("Refused: selector instructions differ"); return 0;
    }
    HMODULE pinned;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&PreviewOutfit), &pinned)) {
        Log("Refused: cannot pin module for process lifetime"); return 0;
    }
    original = reinterpret_cast<Lookup>(base + LookupRva);
#ifdef CHR_SELECTION_PROBE
    if (!InstallLookup(base + LookupRva)) {
        Log("Refused: selection lookup entry differs or patch unavailable"); return 0;
    }
    Log("Installed SELECTION PROBE: hero 11 missing outfit -> 51000 for all lookup callers; no save expansion");
#else
    if (!InstallCall(base + CallRva, reinterpret_cast<void*>(original), reinterpret_cast<void*>(&PreviewOutfit))) {
        Log("Refused: preview call patch unavailable"); return 0;
    }
    Log("Installed: hero 11 missing preview outfit -> 51000; selection/save support NOT implemented");
#endif
    return 0;
}
}

#ifndef CHR_PREVIEW_TEST
BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        ownModule = instance;
        DisableThreadLibraryCalls(instance);
        HANDLE worker = CreateThread(nullptr, 0, Initialize, nullptr, 0, nullptr);
        if (worker) CloseHandle(worker);
    }
    return TRUE;
}
#else
int FakeLookup(void* storage, unsigned char) { return *static_cast<int*>(storage); }
int main() {
    // Execute the real CALL->near relay->C++ replacement path in a separate
    // process, checking the ABI and native/prototype return behavior.
    auto code = static_cast<unsigned char*>(VirtualAlloc(nullptr, 4096,
        MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    if (!code) return 1;
    unsigned char caller[] = {0x48,0x83,0xec,0x28, 0xe8,0,0,0,0, 0x48,0x83,0xc4,0x28,0xc3};
    memcpy(code, caller, sizeof(caller));
    auto fakeRelay = NearbyRelay(reinterpret_cast<uintptr_t>(code + 4), reinterpret_cast<void*>(&FakeLookup));
    if (!fakeRelay) return 2;
    int32_t offset;
    if (!RelativeOffset(reinterpret_cast<uintptr_t>(code + 9), reinterpret_cast<uintptr_t>(fakeRelay), offset)) return 3;
    memcpy(code + 5, &offset, 4);
    original = FakeLookup;
    if (!InstallCall(code + 4, fakeRelay, reinterpret_cast<void*>(&PreviewOutfit))) return 4;
    auto invoke = reinterpret_cast<Lookup>(code);
    for (int value : {-1, 50000, 51000}) {
        for (unsigned char hero = 0; hero < 14; ++hero) {
            const int expected = hero == 11 && value == -1 ? 51000 : value;
            if (invoke(&value, hero) != expected) return 5;
        }
    }
    if (InstallCall(code + 4, fakeRelay, reinterpret_cast<void*>(&PreviewOutfit))) return 6;
    if (RelativeOffset(0, 0x80000000, offset)) return 7;
    auto lookup = static_cast<unsigned char*>(VirtualAlloc(nullptr, 4096,
        MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    if (!lookup) return 8;
    const unsigned char lookupCode[] = {0x4c,0x8b,0x41,0x08,0x49,0x8b,0xc8,0x8b,0x01,0xc3};
    memcpy(lookup, lookupCode, sizeof(lookupCode));
    if (!InstallLookup(lookup)) return 9;
    auto invokeLookup = reinterpret_cast<Lookup>(lookup);
    for (int value : {-1, 50000, 51000}) {
        void* storage[] = {nullptr, &value};
        for (unsigned char hero = 0; hero < 14; ++hero) {
            const int expected = hero == 11 && value == -1 ? 51000 : value;
            if (invokeLookup(storage, hero) != expected) return 10;
        }
    }
    if (InstallLookup(lookup)) return 11;
    puts("PASS: executable call/entry relays, 84 lookup cases, duplicate-patch refusal, rel32 bounds");
    return 0;
}
#endif
