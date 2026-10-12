#pragma once
// Finds exact byte patterns (rows of the game's data tables) in this process's memory, quickly and without committing memory.
//
// Only pages that are already resident in the working set of private/mapped read-write regions are read, so the scan never forces the
// game's large reserved arenas into memory, and each pattern is searched with a Boyer-Moore-Horspool pass. A scan of a game process
// of about 12 GB takes seconds, not minutes.
#include <cstddef>
#include <cstdint>

namespace chr::world::scan {

constexpr int kMaxHits=16;
// A pattern matches where its bytes equal memory exactly, or, when `accept` is given, where accept(candidate) says so: rows the runtime
// patches are found again even when the game has copied an already patched row. `edited` names the byte offsets the runtime may change, so
// the anchor word is picked outside them.
struct Pattern {const uint8_t* bytes;size_t length;bool (*accept)(const uint8_t*)=nullptr;bool (*edited)(size_t)=nullptr;};
struct Result {uintptr_t addresses[kMaxHits];int count;};

// Searches every pattern; scans are serialised across callers. Returns the elapsed milliseconds.
uint32_t FindAll(const Pattern* patterns,int count,Result* results) noexcept;
// The same search limited to the reservations (allocation base and all its regions) that hold the hint addresses: the game puts fresh copies of
// its tables and of the animation script's constants where the previous ones lived, so this finds them in milliseconds instead of seconds.
uint32_t FindAllNear(const Pattern* patterns,int count,Result* results,const uintptr_t* hints,int hintCount) noexcept;

}  // namespace chr::world::scan
