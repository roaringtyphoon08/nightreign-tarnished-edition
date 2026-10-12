#pragma once
// The custom Tarnished's starting mainhand/offhand weapons: the Roundtable loadout menu records the choice as event flags; this
// rewrites the first right/left weapon ids of the Tarnished preset row (CharaInitParam 51000) in memory, so the next expedition
// starts with them.
#include <cstddef>
#include <cstdint>

namespace chr::world::starter {

#ifdef CHR_WORLD_STARTER_WEAPONS
#ifdef CHR_FACE_RENDER_RUNTIME_TEST
bool TestFreshLoadoutAuthority() noexcept;
#endif
// Called every player update while the local hero is the custom Tarnished (game thread).
void Tick(uintptr_t imageBase) noexcept;
// One status line for the runtime log.
void Describe(char* buffer, size_t size) noexcept;
void DescribeMap(char* buffer, size_t size) noexcept;
// Relic permission / relic effect diagnostics (own line: the main status line is full).
void DescribeRelics(char* buffer, size_t size) noexcept;
// Forget the located rows and search again (the game may have replaced its tables).
void RequestRescan() noexcept;
// While the Tarnished runs with the engine hero id 1 the engine looks its stats up through Wylder's HeroParam row; this points that row at the
// Tarnished's stat block (engaged) or puts Wylder's own back (not engaged). Safe to call from any thread.
void SetEngaged(bool engaged) noexcept;
// The effect-carrier row to equip in the arms slot: one static row per hero (6101201..6101210) carrying that hero's cosmetic tag; the chosen skill
// hero's row, so the engine applies the cosmetic through its normal equip path.
int32_t ArmsCarrierRow() noexcept;
// Writes the chosen skill/ultimate/extra helper items into the live character (equipment block and player data), so gadgets follow a loadout
// change without a character rebuild. Game thread, while the local hero is the custom Tarnished.
void SyncHelperItems(uintptr_t equipment, uintptr_t data) noexcept;
// Re-runs the game's skill gauge initialisation (cooldown, usage count from HeroParam) for the PlayerIns after the chosen skill changed.
void RefreshSkillGauge(uintptr_t actor) noexcept;
// Whether the local player is the custom Tarnished (set on every observed player update; kept through loading screens). The relic permission
// replacement grants the armament relics only then.
void SetTarnishedActive(bool active) noexcept;
// Opens the Deep of Night entry of the expedition menu in offline mode (once; any hero).
void EnsureOfflineModes(uintptr_t imageBase) noexcept;
// Starts the table search at game startup (build 206), so the Tarnished's preset is patched before the game first builds him.
void StartEarly(uintptr_t imageBase) noexcept;
// Diagnostic: notes the relic SpEffects in force and the hand weapon ids for the status line (game thread, every 60th call).
void ObserveRelics(uintptr_t actor, uintptr_t equipment) noexcept;
#endif

}  // namespace chr::world::starter
