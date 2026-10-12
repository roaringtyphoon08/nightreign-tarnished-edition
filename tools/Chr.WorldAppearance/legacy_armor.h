#pragma once
#include <cstddef>
#include <cstdint>

namespace chr::world::native {
struct Callbacks {
    void (*BeforeUpdate)(void*) noexcept = nullptr;
    void (*AfterUpdate)(void*) noexcept = nullptr;
    void (*EditorOpen)() noexcept = nullptr;
    void (*EditorClose)(uint32_t) noexcept = nullptr;
    void (*Retire)(void*) noexcept = nullptr;
    // Only called after a successful native parent affine getter from the
    // verified child-mapping callsite. Output is native caller-owned storage.
    void (*AfterFacialGet)(void*,void*,uint32_t) noexcept = nullptr;
};
// Synchronous startup-only service supplied by the existing verified installer.
// Prepare thread handles/inventory before suspension, repeat stable inventory and
// instruction-span checks, invoke writeFrozen once only while peers are paused,
// and resume/close every peer before returning. A false result must not retry Write.
using FrozenInstaller = bool (*)(void* plan, bool (*writeFrozen)(void*) noexcept,
    uintptr_t textAddress, size_t textBytes) noexcept;
bool Install(uintptr_t imageBase, Callbacks callbacks, FrozenInstaller installer) noexcept;
// Optional saved-armor source for the custom hero: fills head/body/arms/legs equipment rows (-1 = none) and returns
// true when any slot is chosen. Called from the player update on the game thread; must be lock-free and non-blocking.
using ArmorProvider = bool (*)(int32_t (&)[4]) noexcept;
void SetArmorProvider(ArmorProvider provider) noexcept;
// Overlays slots chosen through the Roundtable "Tarnished armor" menu onto rows; true when any slot is menu-controlled.
bool MenuArmor(std::int32_t(&rows)[4]) noexcept;
// True while the garb menu has asked for all custom armor to be removed (before its preview or the editor opens).
bool MenuArmorSuppressed() noexcept;
bool Ready() noexcept;
bool EditorActive() noexcept;
// Only succeeds within this module's qualified BeforeUpdate callback, outside
// an active editor, with current global data exactly equal to local actor data.
// Native7ED6A0 takes a NUL-terminated UTF16 pointer, not an SSO object. Its native
// downstream setter accepts at most16 UTF16 units; longer names are refused.
// Input bytes are copied/validated before calling any native setter. Native
// exceptions propagate; true means setters returned, not geometry/persistence.
bool ApplyAppearance(void* actor, uint32_t bodyType, const uint8_t* face,
    const char16_t* name, uint32_t nameUnits);
struct Status {
    uint32_t installed{}, refusal{}, editors{}, legacySlotsCleared{};
    uint64_t updates{}, applications{};
};
Status ReadStatus() noexcept;
// One status line about the engine hero id the runtime writes into the Tarnished's player data.
void DescribeEngineHero(char* buffer, size_t size) noexcept;
void DescribeArmorSlots(char* buffer, size_t size) noexcept;
}
