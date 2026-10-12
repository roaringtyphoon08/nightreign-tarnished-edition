// Only the right-hand HUD call. A restored helper ID can differ from its old
// inventory instance; the latter is not authoritative for the active skill.
namespace executorHud {
using Hud = int (*)(void*, uint8_t, uint8_t, void*, int, void*);
using Active = bool (*)(void*);
using WeaponRow = void* (*)(void*, int32_t);
using PackIcon = void* (*)(void*, int32_t);
Hud original = nullptr;
Active active = nullptr;
WeaponRow weaponRow = nullptr;
PackIcon packIcon = nullptr;
volatile LONG corrected = 0;

bool Repair(void* output, uintptr_t data, uintptr_t actor) noexcept {
    if (!output || !data || !actor || viewSkill != 8) return false;
    __try {
        if (*reinterpret_cast<uintptr_t*>(actor + 0x5a0) != data ||
            *reinterpret_cast<uint8_t*>(data + 0xc7) != 11) return false;
        const int32_t helper = *reinterpret_cast<int32_t*>(data + 0x324);
        const int32_t family = helper / 100 * 100;
        if (family != 60700000 && family != 60710000) return false;
        if (!active(reinterpret_cast<void*>(actor))) return false;
        alignas(16) uint8_t rowRef[0x30]{};
        weaponRow(rowRef, helper);
        uintptr_t row = 0;std::memcpy(&row, rowRef + 8, sizeof row);
        if (!row) return false;
        const uint16_t icon = *reinterpret_cast<uint16_t*>(row + 0xbe);
        if (icon != (family == 60700000 ? 10330 : 10331)) return false;
        packIcon(static_cast<uint8_t*>(output) + 8, icon);
        *static_cast<uint8_t*>(output) = 1;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

int Draw(void* output, uint8_t first, uint8_t second, void* item, int state, void* data) noexcept {
    const int result = original(output, first, second, item, state, data);
    __try {
        const uintptr_t manager = *reinterpret_cast<uintptr_t*>(base + kPlayerManager);
        const uintptr_t actor = manager ? *reinterpret_cast<uintptr_t*>(manager + kLocalPlayer) : 0;
        if (Repair(output, reinterpret_cast<uintptr_t>(data), actor) &&
            InterlockedCompareExchange(&corrected, 1, 0) == 0)
            Log("Executor HUD: equipped helper icon applied");
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return result;
}

bool Install() noexcept {
    constexpr uintptr_t site = 0x7cd139;
    const uint8_t call[]{0xe8,0xa2,0x2a,0,0};
    const uint8_t hud[]{0x40,0x55,0x53,0x56,0x57,0x41,0x54,0x41,0x56,0x41,0x57,0x48,0x8b,0xec,0x48,0x83};
    const uint8_t row[]{0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x6c,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x48};
    const uint8_t pack[]{0x44,0x8b,0xca,0x4c,0x8b,0xc1,0x85,0xd2,0x78,0x76,0xb8,0xd3,0x4d,0x62,0x10,0x41};
    const uint8_t mode[]{0x40,0x53,0x48,0x83,0xec,0x20,0x48,0x8b,0x01,0x48,0x8b,0xd9,0xff,0x90,0x78,0x01};
    if (!Matches(site,call,sizeof call) || !Matches(0x7cfbe0,hud,sizeof hud) ||
        !Matches(0xea7fc0,row,sizeof row) || !Matches(0x785e30,pack,sizeof pack) || !Matches(0x3d4c10,mode,sizeof mode)) {
        Log("Executor HUD: unexpected code, not installed");return false;
    }
    auto* stub = AllocateNear(base + site, 4096);
    if (!stub) return false;
    const int64_t distance = reinterpret_cast<int64_t>(stub) - static_cast<int64_t>(base + site + 5);
    if (distance < INT32_MIN || distance > INT32_MAX) return false;
    const uint8_t jump[]{0xff,0x25,0,0,0,0};
    std::memcpy(stub,jump,sizeof jump);
    const uintptr_t target = reinterpret_cast<uintptr_t>(&Draw);
    std::memcpy(stub+6,&target,8);
    DWORD old = 0;
    if (!VirtualProtect(stub,4096,PAGE_EXECUTE_READ,&old)) return false;
    FlushInstructionCache(GetCurrentProcess(),stub,14);
    original = reinterpret_cast<Hud>(base+0x7cfbe0);
    active = reinterpret_cast<Active>(base+0x3d4c10);
    weaponRow = reinterpret_cast<WeaponRow>(base+0xea7fc0);
    packIcon = reinterpret_cast<PackIcon>(base+0x785e30);
    auto* rel = reinterpret_cast<void*>(base+site+1);
    if (!VirtualProtect(rel,4,PAGE_EXECUTE_READWRITE,&old)) return false;
    const int32_t delta = static_cast<int32_t>(distance);
    std::memcpy(rel,&delta,4);
    DWORD ignored = 0;VirtualProtect(rel,4,old,&ignored);
    FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(base+site),5);
    Log("Executor HUD: right-hand icon binding installed");return true;
}
}
