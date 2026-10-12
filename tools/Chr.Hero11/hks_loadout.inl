// Build 212: register a synchronous HKS lookup alongside the native env binding.
// The patched script calls it only after env(371) identified hero 11. No VM heap
// scan or parameter scan is required. Only the first query per role is logged.
namespace {
using HksInteger = int (*)(uintptr_t, int);
using HksPushInteger = void (*)(uintptr_t, int);
using HksRegister = uintptr_t (*)(uintptr_t, const char*, uintptr_t);
HksInteger hksInteger = nullptr;
HksPushInteger hksPushInteger = nullptr;
HksRegister hksRegister = nullptr;
using HksReadFlag = bool (*)(uintptr_t, uint32_t, bool&);
HksReadFlag hksReadFlag = &chr::world::flags::Read;
volatile LONG hksBindings = 0, hksQueries = 0;
volatile LONG hksFirstRole[3]{};

int HksChosenHero(int role) noexcept {
    const int slot = role == 3710 ? 3 : role == 3711 ? 4 : role == 3712 ? 5 : -1;
    if (slot < 0) return 11;
    const uint32_t first = 10008000 + 256 + static_cast<uint32_t>(slot) * 16;
    bool readable = true;
    const bool chosen = hksReadFlag(base, first, readable);
    int hero = 0;
    if (readable && chosen) {
        for (int bit = 0; bit < 10; ++bit) {
            bool ok = true;
            if (hksReadFlag(base, first + 1 + bit, ok)) hero |= 1 << bit;
            readable = readable && ok;
        }
    }
    if (!readable) hero = role == 3710 ? viewSkill : role == 3711 ? viewUltimate : viewPassive;
    // None: skill/ultimate match no native branch; passive uses neutral Wylder.
    return hero >= 1 && hero <= 10 ? hero : role == 3712 ? 1 : 11;
}
int HksLoadout(uintptr_t state) noexcept {
    const int role = hksInteger(state, 1);
    const int answer = HksChosenHero(role);
    hksPushInteger(state, answer);
    const LONG n = InterlockedIncrement(&hksQueries);
    if (role >= 3710 && role <= 3712 && InterlockedCompareExchange(&hksFirstRole[role - 3710], 1, 0) == 0) {
        char text[128];
        sprintf_s(text, "HKS saved loadout: first query %ld role=%d answer=%d tick=%llu", n, role, answer, GetTickCount64());
        Log(text);
    }
    return 1;
}
uintptr_t RegisterEnvAndLoadout(uintptr_t state, const char* name, uintptr_t function) {
    const uintptr_t result = hksRegister(state, name, function);
    hksRegister(state, "chrTarnishedLoadout", reinterpret_cast<uintptr_t>(&HksLoadout));
    InterlockedIncrement(&hksBindings);
    return result;
}
bool InstallHksLoadout() noexcept {
    // env registration: rcx = VM, rdx = "env", r8 = native callback 1624170.
    // Lua integer conversion/push are the same functions used by native env.
    constexpr uint8_t registration[] = {0x4c,0x8d,0x05,0xc3,0xfa,0xff,0xff,0x48,0x8b,0xd9,0x48,0x8d,0x15,0x71,0xad,0x80,0x01,0xe8,0x34,0x81,0xfc,0xff};
    constexpr uint8_t toInteger[] = {0xe9,0x4b,0x91,0xff,0xff};
    constexpr uint8_t pushInteger[] = {0x48,0x8b,0x41,0x48,0x66,0x0f,0x6e,0xc2,0x0f,0x5b,0xc0};
    if (!Matches(0x16246a6, registration, sizeof registration) ||
        !Matches(0x167ddc0, toInteger, sizeof toInteger) || !Matches(0x167dc40, pushInteger, sizeof pushInteger)) {
        Log("HKS loadout: native binding bytes differ; not installed"); return false;
    }
    hksInteger = reinterpret_cast<HksInteger>(base + 0x167ddc0);
    hksPushInteger = reinterpret_cast<HksPushInteger>(base + 0x167dc40);
    hksRegister = reinterpret_cast<HksRegister>(base + 0x15ec7f0);
    const uintptr_t site = base + 0x16246b7;
    auto* code = AllocateNear(site, 4096);
    if (!code) return false;
    code[0] = 0x48; code[1] = 0xb8;
    const uintptr_t wrapper = reinterpret_cast<uintptr_t>(&RegisterEnvAndLoadout);
    std::memcpy(code + 2, &wrapper, 8); code[10] = 0xff; code[11] = 0xe0;
    DWORD old = 0;
    if (!VirtualProtect(code, 4096, PAGE_EXECUTE_READ, &old)) return false;
    FlushInstructionCache(GetCurrentProcess(), code, 12);
    const int64_t delta = reinterpret_cast<int64_t>(code) - static_cast<int64_t>(site + 5);
    if (delta < INT32_MIN || delta > INT32_MAX) return false;
    if (!VirtualProtect(reinterpret_cast<void*>(site + 1), 4, PAGE_EXECUTE_READWRITE, &old)) return false;
    const int32_t rel = static_cast<int32_t>(delta);
    std::memcpy(reinterpret_cast<void*>(site + 1), &rel, 4);
    DWORD ignored = 0; VirtualProtect(reinterpret_cast<void*>(site + 1), 4, old, &ignored);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(site), 5);
    Log("HKS loadout: synchronous saved-choice binding installed");
    return true;
}
}
