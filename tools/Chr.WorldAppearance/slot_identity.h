#pragma once
// Which save slot ("Load game" entry) is loaded, as a number the mod gives each slot itself (build 189).
//
// Nightreign keeps several characters in one save file; the game's event flags are per slot, but the mod's own files (the Tarnished's
// appearance, ...) were one per profile, so every slot shared them. Each slot gets a random 16-bit id the first time the Tarnished
// updates in it, stored in its own event flags (menu flag block: base + 400..415 id bits, base + 416 "assigned"), so the id survives
// renames, restarts and slot reordering. Read on the game thread while the Tarnished is in the world; 0 = not known yet.
#include <atomic>
#include <cstdint>
#include "event_flags.h"
#pragma comment(lib,"bcrypt.lib")
#include <bcrypt.h>

namespace chr::world::slot {

inline constexpr uint32_t kFlagBase = 10008000 + 400;  // 16 id bits, then the assigned flag
inline constexpr uint32_t kAssignedFlag = kFlagBase + 16;
inline std::atomic<uint32_t> gCurrent{0};
inline std::atomic<uint32_t> gAssigned{0};

// Reads (or, for a slot that has none yet, creates) the loaded slot's id. Game thread.
inline uint32_t Observe(uintptr_t imageBase) noexcept {
    bool ok = true;
    const bool assigned = flags::Read(imageBase, kAssignedFlag, ok);
    if (!ok) return 0;
    uint32_t id = 0;
    if (assigned) {
        for (uint32_t b = 0; b < 16; ++b) {
            bool good = true;
            if (flags::Read(imageBase, kFlagBase + b, good)) id |= 1u << b;
            if (!good) return 0;
        }
    }
    if (!assigned || id == 0) {
        uint16_t random = 0;
        while (random == 0)
            if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&random), sizeof random, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) random = static_cast<uint16_t>(GetTickCount64() | 1);
        id = random;
        for (uint32_t b = 0; b < 16; ++b)
            if (!flags::Write(imageBase, kFlagBase + b, ((id >> b) & 1) != 0)) return 0;
        if (!flags::Write(imageBase, kAssignedFlag, true)) return 0;
        gAssigned.fetch_add(1);
    }
    gCurrent.store(id);
    return id;
}

// The last observed slot id (any thread); 0 = none observed yet.
inline uint32_t Current() noexcept { return gCurrent.load(); }

}  // namespace chr::world::slot
