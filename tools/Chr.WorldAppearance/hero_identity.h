#pragma once
// Identity of the custom Tarnished inside the engine's player data. Its own hero id is 11 (no native hero uses it) and its preset is 51000.
// To get Nightreign's hero-specific engine behavior (the Claw Shot's aiming and pulling, each hero's cosmetic attachments and interface, the
// passive abilities, the animation script's env(371)) the runtime writes the chosen hero's id (kEngine, 1..10) into the player's data
// (data+0xC7) while the Tarnished is in the world, and puts 11 back whenever it is not. The preset id stays 51000, which is what actually
// identifies the Tarnished, so every identity check accepts hero 11 or any native hero id together with that preset.
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace chr::world::hero {
inline constexpr uint8_t kCustom = 11;
// The hero id the engine sees while the Tarnished is in the world (the hero whose character skill is chosen at the Roundtable).
// false keeps the Tarnished at its own id 11 everywhere: since build 147 chr_hero11.dll answers the engine's hero checks per caller
// instead (its hero view), using the heroes passed to ChrHero11SetHeroes.
inline constexpr bool kEngageDynamic = false;
inline std::atomic<uint8_t> gEngine{2};
// The Roundtable hub (map 10_00_00_00): the engine builds the expedition character from the hero id when the player departs from here, so the
// Tarnished keeps its own id 11 in the hub and only carries the chosen hero's id in the field (expeditions, training).
inline constexpr uint32_t kHubMap = 0x0A000000u;
inline constexpr size_t kActorMapOffset = 0x38;
inline std::atomic<bool> gInHub{true};
inline void SetInHub(bool hub) noexcept { gInHub.store(hub, std::memory_order_relaxed); }
inline bool InHub() noexcept { return gInHub.load(std::memory_order_relaxed); }
inline uint8_t Engine() noexcept { return kEngageDynamic && !InHub() ? gEngine.load(std::memory_order_relaxed) : kCustom; }
inline void SetEngine(int hero) noexcept { if (hero >= 1 && hero <= 10) gEngine.store(static_cast<uint8_t>(hero), std::memory_order_relaxed); }
inline constexpr int32_t kPreset = 51000;
inline constexpr size_t kDataOffset = 0xc7;
inline constexpr bool IsCustom(uint32_t hero, int64_t preset) noexcept { return ((hero >= 1 && hero <= 11)) && preset == kPreset; }
}  // namespace chr::world::hero
