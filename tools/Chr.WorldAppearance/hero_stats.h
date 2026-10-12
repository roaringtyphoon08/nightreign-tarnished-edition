#pragma once
// The custom Tarnished's level-15 stat allocation: the Roundtable menu records requests as event flags; this applies them
// (budget 208 = 8 x 26 by default, 10..99 per attribute) and rewrites the level 1/2/12/15 stat rows the engine reads.
#include <cstddef>
#include <cstdint>

namespace chr::world::stats {

constexpr int kAttributes=8,kCheckpoints=4,kMinimum=10,kMaximum=99,kDefaultValue=26,kBudget=208;

// Growth rule: checkpoint value = chosen level-15 value * Wylder(level) / Wylder(15), rounded, at least 1 and never below the
// previous checkpoint; level 15 is exactly the chosen value. wylder[checkpoint][attribute] are Wylder's native checkpoints.
void ComputeRows(const int (&finalStats)[kAttributes], const int (&wylder)[kCheckpoints][kAttributes],
                 int (&rows)[kCheckpoints][kAttributes]) noexcept;

// Applies one menu request (op 1..8) to the allocation; returns false for an invalid request. Ops: 1/2/3 = +1/+5/+10, 4/5/6 = -1/-5/-10
// on the given attribute, 7 = refund (all to the minimum), 8 = reset (all to the default).
bool ApplyRequest(int (&values)[kAttributes], int op, int attribute) noexcept;
int PointsLeft(const int (&values)[kAttributes]) noexcept;

#ifdef CHR_WORLD_HERO_STATS
// Called every player update while the local hero is the custom Tarnished (game thread).
void Tick(uintptr_t imageBase,uintptr_t playerData=0) noexcept;
// One status line for the runtime log.
void Describe(char* buffer, size_t size) noexcept;
// Forget the located rows and search again (the game may have replaced its tables).
void RequestRescan() noexcept;
void ReloadChoices() noexcept;
#endif

}  // namespace chr::world::stats
