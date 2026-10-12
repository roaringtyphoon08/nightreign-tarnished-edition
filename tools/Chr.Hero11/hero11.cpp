// Engine patches that let the custom Tarnished (hero type 11) exist as a hero of its own.
//
// Loaded early by me3 (load_early + initializer ChrHero11Initialize), before the game builds its player data. Every patch verifies the exact
// bytes it expects first; an unexpected executable leaves the game untouched and logs why.
//
// 1. Relic vessels. The relic manager (player data +0x6f8) keeps a std::map<hero type byte, HeroRelicData> that its constructor (rva 0x1df360)
//    fills with nodes for heroes 1..10 only (ten unrolled calls of the map emplace at rva 0x1dd720), then distributes every AntiqueStandParam
//    vessel to the nodes (heroType 11 rows = universal vessels, added to every node). Relic Rites for a hero without a node shows an empty
//    vessel list and the game stops (empty std::function at rva 0x81d7c5). The constructor's call that starts the vessel distribution
//    (rva 0x1df5a0, call 0xe6cb70 = vessel row count) is redirected through a stub that first adds a node for the Tarnished, so the
//    distribution that follows gives it the universal vessels. Its starting vessel (the default-vessel switch at 0xe6cee0 knows heroes 1..10
//    only) is set to the first universal vessel.
// 2. Relic save block. The relic save writer (rva 0x1e14a0) serializes every node of that map into a fixed 0x2c00-byte block (header: version 3,
//    hero count = map size, loadouts per hero, universal loadouts, 100 presets of 0x50 bytes). Ten heroes fill it almost exactly; an extra
//    node truncates the presets and the reader then runs past the block (builds 142/143 crashed at the title screen, where the game writes
//    and reads the block back in memory). While the writer runs, the Tarnished's node (the largest key, so the rightmost node) is unlinked
//    from the tree and put back exactly afterwards, so the block keeps the vanilla layout. The Tarnished's relic choices are kept elsewhere.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <initializer_list>
#include "../Chr.WorldAppearance/player_storage.h"
#include "../Chr.WorldAppearance/sidecar_io.h"
#include "../Chr.WorldAppearance/event_flags.h"
#include "../Chr.WorldAppearance/hero_stats.h"

namespace {
HMODULE ownModule = nullptr;
uintptr_t base = 0;

void Log(const char* message) noexcept {
    wchar_t path[32768];
    if (!GetModuleFileNameW(ownModule, path, 32768)) return;
    std::wstring file(path);
    file += L".log";
    HANDLE output = CreateFileW(file.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (output == INVALID_HANDLE_VALUE) return;
    DWORD written;
    char stamp[32];
    const int n = sprintf_s(stamp, "[%llu] ", static_cast<unsigned long long>(GetTickCount64()));
    std::string line(stamp, n > 0 ? static_cast<size_t>(n) : 0);
    line += message;
    line += "\r\n";
    WriteFile(output, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
    CloseHandle(output);
}

bool Matches(uintptr_t rva, const uint8_t* bytes, size_t length) noexcept {
    __try { return std::memcmp(reinterpret_cast<const void*>(base + rva), bytes, length) == 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// ---- relic vessels -----------------------------------------------------------------------------------------------------------------
constexpr uintptr_t kRelicCtor = 0x1df360, kCtorCall = 0x1df5a0, kVesselCount = 0xe6cb70, kEmplace = 0x1dd720, kTagLea = 0x1df3a5;
constexpr uint8_t kCtorBytes[] = {0x48, 0x89, 0x5c, 0x24, 0x20, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57};
constexpr uint8_t kEmplaceBytes[] = {0x48, 0x89, 0x5c, 0x24, 0x10, 0x4c, 0x89, 0x44, 0x24, 0x18, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57};
constexpr uint8_t kTarnishedHeroes[] = {11};
constexpr int32_t kFirstUniversalVessel = 19000;
using Emplace = void* (*)(void* map, void* result, const void* tag, void* keyTuple, void* argumentTuple);
uintptr_t emplaceTag = 0;
volatile LONG relicNodes = 0, relicCalls = 0;

// Called by the stub with the relic manager (the constructor keeps it in r12). Adds the Tarnished's node(s) the same way the constructor
// adds heroes 1..10.
extern "C" void AddTarnishedRelicNodes(uintptr_t manager) noexcept {
    InterlockedIncrement(&relicCalls);
    __try {
        const auto emplace = reinterpret_cast<Emplace>(base + kEmplace);
        for (uint8_t hero : kTarnishedHeroes) {
            uint8_t key = hero;
            void* keyRef = &key;          // tuple<const uint8_t&>
            void* argRef = &key;
            void* result[2]{};            // pair<iterator, bool>
            emplace(reinterpret_cast<void*>(manager + 0x18), result, reinterpret_cast<const void*>(emplaceTag), &keyRef, &argRef);
            auto* node = static_cast<uint8_t*>(result[0]);
            if (node && node[0x20] == hero) {
                int32_t vessel;
                std::memcpy(&vessel, node + 0x2c, 4);
                if (vessel == -1) std::memcpy(node + 0x2c, &kFirstUniversalVessel, 4);
                InterlockedIncrement(&relicNodes);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

// A small block within +/-2 GB of the call site (the call keeps its rel32 form).
uint8_t* AllocateNear(uintptr_t target, size_t size) noexcept {
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const uintptr_t granularity = info.dwAllocationGranularity;
    const uintptr_t origin = target & ~(granularity - 1);
    for (uintptr_t distance = granularity; distance < 0x70000000; distance += granularity)
        for (int direction : {1, -1}) {
            if (direction < 0 && distance > origin) continue;
            const uintptr_t address = direction > 0 ? origin + distance : origin - distance;
            if (auto* block = static_cast<uint8_t*>(VirtualAlloc(reinterpret_cast<void*>(address), size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE))) return block;
        }
    return nullptr;
}

bool InstallRelicNodes() noexcept {
    const uint8_t call[1] = {0xe8};
    int32_t rel = 0;
    if (!Matches(kRelicCtor, kCtorBytes, sizeof kCtorBytes) || !Matches(kEmplace, kEmplaceBytes, sizeof kEmplaceBytes) || !Matches(kCtorCall, call, 1)) {
        Log("Relic nodes: unexpected code, not installed");
        return false;
    }
    std::memcpy(&rel, reinterpret_cast<const void*>(base + kCtorCall + 1), 4);
    if (base + kCtorCall + 5 + rel != base + kVesselCount) { Log("Relic nodes: call target differs, not installed"); return false; }
    const uint8_t lea[3] = {0x4c, 0x8d, 0x05};
    if (!Matches(kTagLea, lea, 3)) { Log("Relic nodes: tag reference differs, not installed"); return false; }
    int32_t tagRel = 0;
    std::memcpy(&tagRel, reinterpret_cast<const void*>(base + kTagLea + 3), 4);
    emplaceTag = base + kTagLea + 7 + tagRel;

    // Stub: keep the constructor's stack alignment, pass r12 (the manager) to AddTarnishedRelicNodes, then continue to the original callee as if
    // called directly (it returns the vessel count to the constructor).
    uint8_t* stub = AllocateNear(base + kCtorCall, 4096);
    if (!stub) { Log("Relic nodes: no memory near the call site"); return false; }
    size_t n = 0;
    auto put = [&](std::initializer_list<uint8_t> bytes) { for (auto b : bytes) stub[n++] = b; };
    auto put64 = [&](uint64_t v) { std::memcpy(stub + n, &v, 8); n += 8; };
    put({0x48, 0x83, 0xEC, 0x28});                                      // sub rsp, 0x28
    put({0x4C, 0x89, 0xE1});                                            // mov rcx, r12
    put({0x48, 0xB8}); put64(reinterpret_cast<uint64_t>(&AddTarnishedRelicNodes));
    put({0xFF, 0xD0});                                                  // call rax
    put({0x48, 0x83, 0xC4, 0x28});                                      // add rsp, 0x28
    put({0x48, 0xB8}); put64(base + kVesselCount);                     // mov rax, original
    put({0xFF, 0xE0});                                                  // jmp rax
    DWORD old = 0;
    if (!VirtualProtect(stub, 4096, PAGE_EXECUTE_READ, &old)) { Log("Relic nodes: stub protection failed"); return false; }
    FlushInstructionCache(GetCurrentProcess(), stub, n);
    const int64_t delta = reinterpret_cast<int64_t>(stub) - static_cast<int64_t>(base + kCtorCall + 5);
    if (delta < INT32_MIN || delta > INT32_MAX) { Log("Relic nodes: stub out of reach"); return false; }
    const int32_t newRel = static_cast<int32_t>(delta);
    auto* site = reinterpret_cast<uint8_t*>(base + kCtorCall + 1);
    if (!VirtualProtect(site, 4, PAGE_EXECUTE_READWRITE, &old)) { Log("Relic nodes: call site protection failed"); return false; }
    std::memcpy(site, &newRel, 4);
    DWORD ignored = 0;
    VirtualProtect(site, 4, old, &ignored);
    FlushInstructionCache(GetCurrentProcess(), site, 4);
    Log("Relic nodes: installed (the relic manager will add a node for hero 11)");
    return true;
}

// ---- relic save block ----------------------------------------------------------------------------------------------------------------
// MSVC std::map node: left +0, parent +8, right +0x10, color +0x18, isnil +0x19, key +0x20. The map head pointer is at manager+0x20 (head:
// left = leftmost, parent = root, right = rightmost) and its size at manager+0x28.
constexpr uintptr_t kWriter = 0x1e14a0;
constexpr uint8_t kWriterBytes[] = {0x48, 0x89, 0x6c, 0x24, 0x20, 0x56, 0x48, 0x83, 0xec, 0x70};
using Writer = bool (*)(uintptr_t manager, void* stream);
Writer writerContinue = nullptr;
volatile LONG writes = 0, detached = 0, writeFailures = 0;

struct Unlinked {
    uintptr_t node = 0, parent = 0, left = 0, head = 0, rightmost = 0;
    uint64_t size = 0;
};
uintptr_t& Link(uintptr_t node, size_t offset) noexcept { return *reinterpret_cast<uintptr_t*>(node + offset); }
bool Nil(uintptr_t node) noexcept { return *reinterpret_cast<const uint8_t*>(node + 0x19) != 0; }

// Unlinks the rightmost node when it belongs to the Tarnished. The tree is left valid for reading in order (all the writer does); colors
// are not touched because the node goes back exactly where it was.
bool Unlink(uintptr_t manager, Unlinked& saved) noexcept {
    __try {
        const uintptr_t head = Link(manager, 0x20);
        const uintptr_t node = Link(head, 0x10);
        if (!node || node == head || Nil(node)) return false;
        bool ours = false;
        for (uint8_t hero : kTarnishedHeroes) ours |= *reinterpret_cast<const uint8_t*>(node + 0x20) == hero;
        if (!ours) return false;
        const uintptr_t parent = Link(node, 8), left = Link(node, 0);
        if (parent == head || !Nil(Link(node, 0x10)) || Link(parent, 0x10) != node) return false;
        saved = {node, parent, left, head, node, *reinterpret_cast<uint64_t*>(manager + 0x28)};
        uintptr_t newRightmost = parent;
        if (!Nil(left)) {
            newRightmost = left;
            while (!Nil(Link(newRightmost, 0x10))) newRightmost = Link(newRightmost, 0x10);
            Link(left, 8) = parent;
        }
        Link(parent, 0x10) = left;  // left is the head (nil) when the node has no children
        Link(head, 0x10) = newRightmost;
        *reinterpret_cast<uint64_t*>(manager + 0x28) = saved.size - 1;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void Relink(uintptr_t manager, const Unlinked& saved) noexcept {
    __try {
        if (!Nil(saved.left)) Link(saved.left, 8) = saved.node;
        Link(saved.parent, 0x10) = saved.node;
        Link(saved.head, 0x10) = saved.rightmost;
        *reinterpret_cast<uint64_t*>(manager + 0x28) = saved.size;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

// ---- the Tarnished's relics, kept beside the save ------------------------------------------------------------------------------------
// The game save leaves the Tarnished's node out (above), so its relic data is written to a small text file whenever the game writes the
// relic block, in the same raw form the game saves: the node's bytes +0x29 and current vessel (+0x2c), and for every vessel in its inner
// map (head pointer at node+0x38; inner node key = vessel id at +0x20, then six relic values at +0x24) the vessel id and the six values.
// After the game reads the relic block (reader rva 0x1e0d50, called at 0x1dfc50) the file is applied to the node, with each relic value
// passed through the same handle remap the reader uses (rva 0x69f820 on the global at rva 0x3c131c8).
const wchar_t* RelicFile() noexcept {return chr::storage::Data().relics.c_str();}
constexpr uintptr_t kReaderCall = 0x1dfc50, kReader = 0x1e0d50, kRemap = 0x69f820, kRemapGlobal = 0x3c131c8;
constexpr int kMaxVessels = 128;
struct VesselLoadout { int32_t vessel; uint32_t relics[6]; };
struct TarnishedRelics { uint8_t flags; int32_t current; int count; VesselLoadout loadouts[kMaxVessels]; };
using Reader = bool (*)(uintptr_t manager, void* stream, uint32_t version);
using Remap = uint32_t* (*)(uintptr_t table, uint32_t* out, const uint32_t* in);
volatile LONG relicFileWrites = 0, relicFileReads = 0, relicRestored = 0, relicRestoreMissing = 0;
SRWLOCK fileLock = SRWLOCK_INIT;
volatile bool loadedOnce = false;

uintptr_t FindHeroNode(uintptr_t manager, uint8_t hero) noexcept {
    const uintptr_t head = Link(manager, 0x20);
    uintptr_t node = Link(head, 8);  // root
    while (!Nil(node)) {
        const uint8_t key = *reinterpret_cast<const uint8_t*>(node + 0x20);
        if (key == hero) return node;
        node = Link(node, hero < key ? 0 : 0x10);
    }
    return 0;
}

// In-order successor in an MSVC tree.
uintptr_t Next(uintptr_t node) noexcept {
    uintptr_t right = Link(node, 0x10);
    if (!Nil(right)) {
        while (!Nil(Link(right, 0))) right = Link(right, 0);
        return right;
    }
    uintptr_t parent = Link(node, 8);
    while (!Nil(parent) && node == Link(parent, 0x10)) { node = parent; parent = Link(parent, 8); }
    return parent;
}

bool Capture(uintptr_t manager, TarnishedRelics& out) noexcept {
    __try {
        const uintptr_t node = FindHeroNode(manager, kTarnishedHeroes[0]);
        if (!node) return false;
        out.flags = *reinterpret_cast<const uint8_t*>(node + 0x29);
        std::memcpy(&out.current, reinterpret_cast<const void*>(node + 0x2c), 4);
        out.count = 0;
        const uintptr_t head = Link(node, 0x38);
        for (uintptr_t inner = Link(head, 0); inner != head && !Nil(inner) && out.count < kMaxVessels; inner = Next(inner)) {
            auto& loadout = out.loadouts[out.count++];
            std::memcpy(&loadout.vessel, reinterpret_cast<const void*>(inner + 0x20), 4);
            std::memcpy(loadout.relics, reinterpret_cast<const void*>(inner + 0x24), 24);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void WriteRelicFile(const TarnishedRelics& relics) noexcept {
    std::string text = "tarnished-relics 1\n";
    char line[160];
    sprintf_s(line, "current %d %u\n", relics.current, static_cast<unsigned>(relics.flags));
    text += line;
    for (int i = 0; i < relics.count; ++i) {
        const auto& l = relics.loadouts[i];
        sprintf_s(line, "vessel %d %u %u %u %u %u %u\n", l.vessel, l.relics[0], l.relics[1], l.relics[2], l.relics[3], l.relics[4], l.relics[5]);
        text += line;
    }
    AcquireSRWLockExclusive(&fileLock);
    if(chr::sidecar::Write(RelicFile(),text,16384))InterlockedIncrement(&relicFileWrites);
    ReleaseSRWLockExclusive(&fileLock);
}

bool ReadRelicFile(TarnishedRelics& relics) noexcept {
    AcquireSRWLockShared(&fileLock);
    std::string text;
    const bool readOk=chr::sidecar::Read(RelicFile(),text,16384);
    ReleaseSRWLockShared(&fileLock);
    if(!readOk)return false;
    if (text.rfind("tarnished-relics 1\n", 0) != 0) return false;
    relics = {};
    relics.current = -1;
    size_t position = 0;
    while (position < text.size()) {
        size_t end = text.find('\n', position);
        if (end == std::string::npos) end = text.size();
        const std::string line = text.substr(position, end - position);
        position = end + 1;
        int current = 0;
        unsigned flags = 0;
        VesselLoadout l{};
        if (sscanf_s(line.c_str(), "current %d %u", &current, &flags) == 2) { relics.current = current; relics.flags = static_cast<uint8_t>(flags); }
        else if (relics.count < kMaxVessels && sscanf_s(line.c_str(), "vessel %d %u %u %u %u %u %u", &l.vessel, &l.relics[0], &l.relics[1],
                                                         &l.relics[2], &l.relics[3], &l.relics[4], &l.relics[5]) == 7)
            relics.loadouts[relics.count++] = l;
    }
    return true;
}

TarnishedRelics pending;  // used by the reader hook only (one load at a time)

void Restore(uintptr_t manager) noexcept {
    if (!ReadRelicFile(pending)) return;
    InterlockedIncrement(&relicFileReads);
    __try {
        const uintptr_t node = FindHeroNode(manager, kTarnishedHeroes[0]);
        const uintptr_t table = *reinterpret_cast<const uintptr_t*>(base + kRemapGlobal);
        if (!node || !table) return;
        const auto remap = reinterpret_cast<Remap>(base + kRemap);
        const uintptr_t head = Link(node, 0x38);
        for (int i = 0; i < pending.count; ++i) {
            const auto& saved = pending.loadouts[i];
            uintptr_t inner = Link(head, 8);  // root of the inner map (int keys)
            while (!Nil(inner)) {
                int32_t key;
                std::memcpy(&key, reinterpret_cast<const void*>(inner + 0x20), 4);
                if (key == saved.vessel) break;
                inner = Link(inner, saved.vessel < key ? 0 : 0x10);
            }
            if (Nil(inner)) { InterlockedIncrement(&relicRestoreMissing); continue; }
            uint32_t values[6];
            for (int s = 0; s < 6; ++s) {
                uint32_t out = 0;
                values[s] = *remap(table, &out, &saved.relics[s]);
            }
            std::memcpy(reinterpret_cast<void*>(inner + 0x24), values, 24);
            InterlockedIncrement(&relicRestored);
        }
        if (pending.current != -1) std::memcpy(reinterpret_cast<void*>(node + 0x2c), &pending.current, 4);
        *reinterpret_cast<uint8_t*>(node + 0x29) = pending.flags;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

extern "C" bool RelicSaveReader(uintptr_t manager, void* stream, uint32_t version) {
    const bool ok = reinterpret_cast<Reader>(base + kReader)(manager, stream, version);
    if (ok) {
        Restore(manager);
        loadedOnce = true;
    }
    return ok;
}

TarnishedRelics capture;  // used by the writer hook only (the game writes one block at a time)

extern "C" bool RelicSaveWriter(uintptr_t manager, void* stream) {
    InterlockedIncrement(&writes);
    const bool captured = Capture(manager, capture);
    Unlinked saved;
    const bool unlinked = Unlink(manager, saved);
    if (unlinked) InterlockedIncrement(&detached);
    const bool ok = writerContinue(manager, stream);
    if (unlinked) Relink(manager, saved);
    if (!ok) InterlockedIncrement(&writeFailures);
    // Only after the save has been read once: a write before that would replace the file with the empty starting state.
    if (ok && captured && loadedOnce) WriteRelicFile(capture);
    return ok;
}

bool InstallSaveWriter() noexcept {
    if (!Matches(kWriter, kWriterBytes, sizeof kWriterBytes)) { Log("Relic save: unexpected code, not installed"); return false; }
    // Continuation: the first instruction (mov [rsp+0x20], rbp; 5 bytes, position independent), then back to the writer.
    uint8_t* code = AllocateNear(base + kWriter, 4096);
    if (!code) { Log("Relic save: no memory near the writer"); return false; }
    size_t n = 0;
    auto put = [&](std::initializer_list<uint8_t> bytes) { for (auto b : bytes) code[n++] = b; };
    auto put64 = [&](uint64_t v) { std::memcpy(code + n, &v, 8); n += 8; };
    // Continuation at +0.
    put({0x48, 0x89, 0x6c, 0x24, 0x20});                                // mov [rsp+0x20], rbp
    put({0x48, 0xB8}); put64(base + kWriter + 5);                       // mov rax, writer+5
    put({0xFF, 0xE0});                                                  // jmp rax
    // Entry at +32: jump to the C++ wrapper (arguments untouched).
    const size_t entry = 32;
    n = entry;
    put({0x48, 0xB8}); put64(reinterpret_cast<uint64_t>(&RelicSaveWriter));
    put({0xFF, 0xE0});
    DWORD old = 0;
    if (!VirtualProtect(code, 4096, PAGE_EXECUTE_READ, &old)) { Log("Relic save: stub protection failed"); return false; }
    FlushInstructionCache(GetCurrentProcess(), code, n);
    writerContinue = reinterpret_cast<Writer>(code);
    const int64_t delta = reinterpret_cast<int64_t>(code + entry) - static_cast<int64_t>(base + kWriter + 5);
    if (delta < INT32_MIN || delta > INT32_MAX) { Log("Relic save: stub out of reach"); return false; }
    uint8_t patch[5] = {0xE9};
    const int32_t rel = static_cast<int32_t>(delta);
    std::memcpy(patch + 1, &rel, 4);
    auto* site = reinterpret_cast<uint8_t*>(base + kWriter);
    if (!VirtualProtect(site, 5, PAGE_EXECUTE_READWRITE, &old)) { Log("Relic save: writer protection failed"); return false; }
    std::memcpy(site, patch, 5);
    DWORD ignored = 0;
    VirtualProtect(site, 5, old, &ignored);
    FlushInstructionCache(GetCurrentProcess(), site, 5);
    Log("Relic save: installed (the Tarnished's node is left out of the relic save block)");
    return true;
}

// The reader's only call (rva 0x1dfc50, call 0x1e0d50) goes through RelicSaveReader, which calls the reader and then restores the
// Tarnished's relics from the file.
bool InstallSaveReader() noexcept {
    const uint8_t call[1] = {0xe8};
    if (!Matches(kReaderCall, call, 1)) { Log("Relic file: unexpected code at the reader call, not installed"); return false; }
    int32_t rel = 0;
    std::memcpy(&rel, reinterpret_cast<const void*>(base + kReaderCall + 1), 4);
    if (base + kReaderCall + 5 + rel != base + kReader) { Log("Relic file: reader call target differs, not installed"); return false; }
    uint8_t* code = AllocateNear(base + kReaderCall, 4096);
    if (!code) { Log("Relic file: no memory near the reader call"); return false; }
    size_t n = 0;
    auto put = [&](std::initializer_list<uint8_t> bytes) { for (auto b : bytes) code[n++] = b; };
    auto put64 = [&](uint64_t v) { std::memcpy(code + n, &v, 8); n += 8; };
    put({0x48, 0xB8}); put64(reinterpret_cast<uint64_t>(&RelicSaveReader));  // mov rax, wrapper
    put({0xFF, 0xE0});                                                         // jmp rax (the call's return address stays on the stack)
    DWORD old = 0;
    if (!VirtualProtect(code, 4096, PAGE_EXECUTE_READ, &old)) { Log("Relic file: stub protection failed"); return false; }
    FlushInstructionCache(GetCurrentProcess(), code, n);
    const int64_t delta = reinterpret_cast<int64_t>(code) - static_cast<int64_t>(base + kReaderCall + 5);
    if (delta < INT32_MIN || delta > INT32_MAX) { Log("Relic file: stub out of reach"); return false; }
    const int32_t newRel = static_cast<int32_t>(delta);
    auto* site = reinterpret_cast<uint8_t*>(base + kReaderCall + 1);
    if (!VirtualProtect(site, 4, PAGE_EXECUTE_READWRITE, &old)) { Log("Relic file: call site protection failed"); return false; }
    std::memcpy(site, &newRel, 4);
    DWORD ignored = 0;
    VirtualProtect(site, 4, old, &ignored);
    FlushInstructionCache(GetCurrentProcess(), site, 4);
    Log("Relic file: installed (the Tarnished's relics are restored after the save is read)");
    return true;
}

// ---- hero view -------------------------------------------------------------------------------------------------------------------
// The engine asks for a player's hero type through the virtual PlayerIns::GetHeroType (PlayerIns vtable rva 0x2c307f8, slot 0x178 -> rva
// 0x66c320). The Tarnished keeps hero type 11 in its data at all times; the getter answers per caller instead. Callers that test for one
// specific hero ("is this Wylder?") get that hero when the Tarnished uses that hero's skill or ultimate, so the hero-bound engine features
// (Claw Shot, Sixth Sense, Scholar, Recluse, Executor, Revenant, Undertaker and Guardian mechanics) follow the Tarnished's choices. Every
// other caller (spawn preset, menus, per-hero data lookups) sees 11. Other players always get their real value.
// The sites (return addresses) and the hero each one tests come from the build 146 trace plus a static search for `call [reg+0x178]`
// followed by `cmp <reg8>, 1..10`. Each site belongs to one or more parts of that hero's kit (S skill, U ultimate, P passive) and answers
// with the hero only when the Tarnished carries that hero's part. Roles come from reading the code after each check against the passive
// descriptions (CL_MenuText 416000+): e.g. Recluse's residue component is her passive Elemental Defense (kept with her skill too, which
// needs residues), Scholar's goods-id switches are Bagcraft, Executor's per-frame state check is Tenacity, Wylder's spawn flag is Sixth
// Sense, Revenant's IsRevenant helper is Necromancy (the ultimate-gives-passive bug of build 147). Uncertain sites keep more than one role.
// chr_hero11.roles.txt next to the DLL can override a site: one line per site, "<site hex> <letters>", e.g. "66d5dd P".
constexpr uintptr_t kPlayerVtable = 0x2c307f8, kGetterSlot = 0x178, kGetter = 0x66c320, kPlayerManager = 0x3c0f0a8, kLocalPlayer = 0x174e8;
enum : uint8_t { kSkill = 1, kUltimate = 2, kPassive = 4 };
struct HeroCheck { uint32_t site; uint8_t hero; uint8_t roles; };
HeroCheck kHeroChecks[] = {
    {0x44326e, 1, kPassive}, {0x443369, 1, kPassive}, {0x446a36, 1, kSkill}, {0x7c9040, 1, kSkill},                // Wylder
    {0x676f69, 2, kPassive},                                                                                      // Guardian
    // 0x66d5dd (IsRevenant helper): Necromancy and also Summon Spirit (family summons, their health bars, no cooldown; build 157 broke it
    // with passive only). Not the ultimate (build 147: her ultimate granted Necromancy).
    {0x66d5dd, 6, kSkill | kPassive}, {0x7dbb4b, 6, kSkill},
    // (Hero weapon variant checks 0x668c42 / 0x821d7c / 0x3d1ead stay at 11: the Tarnished gets no hero weapon versions, user's choice.
    // Build 162 tried them for the Revenant's cooldown; the real cause was the skill gauge cached at character build, see runtime.) {0x41575e, 6, kSkill | kPassive}, {0x41596d, 6, kSkill | kPassive},  // Revenant
    {0x6766d4, 7, kSkill | kPassive}, {0x7c90b0, 7, kSkill | kPassive}, {0x7cb784, 7, kSkill | kPassive},          // Recluse
    {0x7d9389, 7, kSkill | kPassive},
    // 0x3d4c22 (IsExecutor && state 609, per frame): skill too since build 151 (as passive only, build 149 lost the Cursed Sword).
    {0x3d4c22, 8, kSkill | kPassive}, {0x66d80d, 8, kSkill | kUltimate | kPassive}, {0xb5dd84, 8, kSkill | kUltimate},  // Executor
    {0x3845ae, 9, kSkill | kPassive}, {0x384672, 9, kSkill | kPassive}, {0x384b1f, 9, kSkill | kPassive},         // Scholar
    {0x3f0bae, 9, kSkill | kPassive}, {0x415779, 9, kPassive}, {0x415988, 9, kPassive}, {0x45adb2, 9, kSkill | kPassive},
    {0x490fd4, 9, kPassive}, {0x4b78b2, 9, kSkill | kPassive}, {0x4b9c29, 9, kSkill | kPassive}, {0x4c1aef, 9, kSkill | kPassive},
    {0x673c9c, 9, kSkill | kPassive}, {0x7c7c90, 9, kSkill}, {0x7d77b3, 9, kSkill},
    // Undertaker: the gauge component (+0x1b8) also drives Trance's draining gauge (build 159: with another hero's ultimate, Trance went
    // straight to cooldown on use), so skill as well.
    {0x3d3c52, 10, kSkill | kUltimate | kPassive}, {0x3d3c92, 10, kSkill | kUltimate | kPassive}, {0x7ce07f, 10, kSkill | kUltimate | kPassive},
    // Generic sites (hero 0) use the hero itself rather than testing for one; they get the chosen hero of their single role.
    // 0x4fec03: per player in the session, a by-hero param row (lookup 0xe6e750) gives a resource id (+0x3c) that is queued for loading
    // when the expedition loads; hero 11 has no row, so the Tarnished's kit resources (suspected: skill sounds) were never loaded.
    {0x4fec03, 0, kSkill},
};
constexpr uint8_t kTarnished = 11;
using Getter = uint8_t (*)(void* player);
Getter getterOriginal = nullptr;
volatile LONG viewSkill = 0, viewUltimate = 0, viewPassive = 0, viewAnswers = 0;
volatile LONG siteAsked[sizeof kHeroChecks / sizeof kHeroChecks[0]]{}, siteAnswered[sizeof kHeroChecks / sizeof kHeroChecks[0]]{};

// Diagnostic: callers asking for the local Tarnished's hero type that are not in kHeroChecks (address, count, first tick), logged every 30 s.
struct OtherCaller { volatile LONG site; volatile LONG count; ULONGLONG firstTick; };
OtherCaller otherCallers[96];
void NoteOtherCaller(uint32_t site) noexcept {
    for (OtherCaller& c : otherCallers) {
        if (c.site == static_cast<LONG>(site)) { InterlockedIncrement(&c.count); return; }
        if (c.site == 0 && InterlockedCompareExchange(&c.site, static_cast<LONG>(site), 0) == 0) {
            c.firstTick = GetTickCount64();
            InterlockedIncrement(&c.count);
            return;
        }
        if (c.site == static_cast<LONG>(site)) { InterlockedIncrement(&c.count); return; }
    }
}

extern "C" uint8_t HeroViewGetter(void* player, uintptr_t returnAddress) {
    const uint8_t value = getterOriginal(player);
    if (value != kTarnished) return value;
    __try {
        const uintptr_t manager = *reinterpret_cast<const uintptr_t*>(base + kPlayerManager);
        if (!manager || *reinterpret_cast<void* const*>(manager + kLocalPlayer) != player) return value;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return value; }
    const uint32_t site = static_cast<uint32_t>(returnAddress - base);
    for (size_t i = 0; i < sizeof kHeroChecks / sizeof kHeroChecks[0]; ++i) {
        const HeroCheck& check = kHeroChecks[i];
        if (check.site != site) continue;
        InterlockedIncrement(&siteAsked[i]);
        if (check.hero == 0) {
            const LONG chosen = check.roles & kSkill ? viewSkill : check.roles & kUltimate ? viewUltimate : viewPassive;
            if (chosen < 1 || chosen > 10) return value;
            InterlockedIncrement(&viewAnswers);
            InterlockedIncrement(&siteAnswered[i]);
            return static_cast<uint8_t>(chosen);
        }
        if (((check.roles & kSkill) && check.hero == viewSkill) || ((check.roles & kUltimate) && check.hero == viewUltimate) ||
            ((check.roles & kPassive) && check.hero == viewPassive)) {
            InterlockedIncrement(&viewAnswers);
            InterlockedIncrement(&siteAnswered[i]);
            return check.hero;
        }
        return value;
    }
    if (returnAddress >= base && returnAddress < base + 0x10000000) NoteOtherCaller(site);
    return value;
}

bool InstallHeroView() noexcept {
    auto* entry = reinterpret_cast<uintptr_t*>(base + kPlayerVtable + kGetterSlot);
    const uint8_t getterBytes[] = {0x48, 0x8b, 0x81, 0xa0, 0x05, 0x00, 0x00, 0x48, 0x85, 0xc0, 0x74, 0x08, 0x0f, 0xb6, 0x80, 0xc7, 0x00, 0x00, 0x00, 0xc3};
    if (*entry != base + kGetter || !Matches(kGetter, getterBytes, sizeof getterBytes)) { Log("Hero view: unexpected getter, not installed"); return false; }
    auto* code = static_cast<uint8_t*>(VirtualAlloc(nullptr, 64, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (!code) return false;
    size_t n = 0;
    auto put = [&](std::initializer_list<uint8_t> bytes) { for (auto b : bytes) code[n++] = b; };
    auto put64 = [&](uint64_t v) { std::memcpy(code + n, &v, 8); n += 8; };
    put({0x48, 0x8B, 0x14, 0x24});                                                // mov rdx, [rsp] (the caller's return address)
    put({0x48, 0xB8}); put64(reinterpret_cast<uint64_t>(&HeroViewGetter));       // mov rax, HeroViewGetter
    put({0xFF, 0xE0});                                                            // jmp rax
    DWORD old = 0;
    if (!VirtualProtect(code, 64, PAGE_EXECUTE_READ, &old)) return false;
    FlushInstructionCache(GetCurrentProcess(), code, n);
    getterOriginal = reinterpret_cast<Getter>(base + kGetter);
    if (!VirtualProtect(entry, 8, PAGE_READWRITE, &old)) return false;
    *entry = reinterpret_cast<uintptr_t>(code);
    DWORD ignored = 0;
    VirtualProtect(entry, 8, old, &ignored);
    Log("Hero view: installed (hero checks follow the Tarnished's skill and ultimate)");
    return true;
}

// ---- direct hero-byte checks ------------------------------------------------------------------------------------------------------
// A few places read the player data's hero byte (+0xc7) directly instead of asking the getter: `cmp byte ptr [reg+0xc7], hero` (7 bytes, or 8
// with a REX prefix). Each is patched to jump to a stub that, when the byte holds 11 (the Tarnished), compares the site's own answer byte
// (siteAnswer[i]: the tested hero when the Tarnished carries that part of the hero's kit, else 11) instead; flags are then exactly as the
// original compare would set them. Bagcraft's doubled item capacity (four `isScholar` flags passed to the max-count function 0x6a3310) and
// several HUD indicators are decided here.
struct DirectCheck { uint32_t site; uint8_t length; uint8_t roles; };
constexpr DirectCheck kDirectChecks[] = {
    {0x1f50d8, 7, kPassive}, {0x1f5b08, 7, kPassive}, {0x1f5b78, 7, kPassive}, {0x1f696e, 7, kPassive},  // Scholar: item capacity (Bagcraft)
    {0x7ca4cf, 8, kSkill | kPassive},                                                                     // Scholar: per-frame HUD element
    {0x7e964d, 7, kPassive}, {0x7e9690, 7, kPassive}, {0x8f3f69, 7, kPassive}, {0x8f5249, 7, kPassive},  // Scholar: item menus
    {0x7ce3a7, 8, kSkill | kPassive},                                                                     // Raider: HUD flag for effect 704011
    {0x7ce5a1, 8, kSkill | kUltimate | kPassive},                                                         // Undertaker: HUD flag for effect 709300
    {0x9d1a77, 8, kSkill | kUltimate | kPassive},                                                         // Executor: interface text 1189201
};
constexpr size_t kDirectCount = sizeof kDirectChecks / sizeof kDirectChecks[0];
volatile uint8_t siteAnswer[kDirectCount];
uint8_t directHero[kDirectCount];
volatile LONG directInstalled = 0;

void UpdateDirectAnswers() noexcept {
    for (size_t i = 0; i < kDirectCount; ++i) {
        const uint8_t hero = directHero[i];
        const uint8_t roles = kDirectChecks[i].roles;
        const bool carried = hero && (((roles & kSkill) && hero == viewSkill) || ((roles & kUltimate) && hero == viewUltimate) ||
                                      ((roles & kPassive) && hero == viewPassive));
        siteAnswer[i] = carried ? hero : kTarnished;
    }
}

bool InstallDirectCheck(size_t i) noexcept {
    const DirectCheck& check = kDirectChecks[i];
    auto* site = reinterpret_cast<uint8_t*>(base + check.site);
    uint8_t original[8];
    std::memcpy(original, site, check.length);
    const size_t opcode = check.length == 8 ? 1 : 0;
    // cmp byte ptr [reg+0xc7], imm8: [REX] 80 /7 disp32 imm8 with mod=10 (0xb8..0xbf), disp 0xc7, imm 1..10.
    if (original[opcode] != 0x80 || (original[opcode + 1] & 0xf8) != 0xb8 || original[opcode + 2] != 0xc7 || original[opcode + 3] || original[opcode + 4] ||
        original[opcode + 5] || original[check.length - 1] < 1 || original[check.length - 1] > 10 || (opcode && (original[0] & 0xf0) != 0x40))
        return false;
    directHero[i] = original[check.length - 1];
    uint8_t* code = AllocateNear(base + check.site, 4096);
    if (!code) return false;
    size_t n = 0;
    auto put = [&](std::initializer_list<uint8_t> bytes) { for (auto b : bytes) code[n++] = b; };
    auto put64 = [&](uint64_t v) { std::memcpy(code + n, &v, 8); n += 8; };
    const uintptr_t back = base + check.site + check.length;
    // cmp byte ptr [reg+0xc7], 11 ; jne original
    std::memcpy(code + n, original, check.length); code[n + check.length - 1] = kTarnished; n += check.length;
    put({0x75, 0x00}); const size_t jneAt = n - 1;
    // push rax ; mov rax, &siteAnswer[i] ; cmp byte ptr [rax], hero ; pop rax ; jmp back
    put({0x50}); put({0x48, 0xB8}); put64(reinterpret_cast<uint64_t>(&siteAnswer[i]));
    put({0x80, 0x38, directHero[i]}); put({0x58});
    put({0xFF, 0x25, 0, 0, 0, 0}); put64(back);
    code[jneAt] = static_cast<uint8_t>(n - jneAt - 1);
    // original: the untouched compare ; jmp back
    std::memcpy(code + n, original, check.length); n += check.length;
    put({0xFF, 0x25, 0, 0, 0, 0}); put64(back);
    DWORD old = 0;
    if (!VirtualProtect(code, 4096, PAGE_EXECUTE_READ, &old)) return false;
    FlushInstructionCache(GetCurrentProcess(), code, n);
    const int64_t delta = reinterpret_cast<int64_t>(code) - static_cast<int64_t>(base + check.site + 5);
    if (delta < INT32_MIN || delta > INT32_MAX) return false;
    uint8_t patch[8] = {0xE9, 0, 0, 0, 0, 0x90, 0x90, 0x90};
    const int32_t rel = static_cast<int32_t>(delta);
    std::memcpy(patch + 1, &rel, 4);
    if (!VirtualProtect(site, check.length, PAGE_EXECUTE_READWRITE, &old)) return false;
    std::memcpy(site, patch, check.length);
    DWORD ignored = 0;
    VirtualProtect(site, check.length, old, &ignored);
    FlushInstructionCache(GetCurrentProcess(), site, check.length);
    return true;
}

void InstallDirectChecks() noexcept {
    for (size_t i = 0; i < kDirectCount; ++i) siteAnswer[i] = kTarnished;
    int installed = 0;
    std::string missing;
    for (size_t i = 0; i < kDirectCount; ++i) {
        if (InstallDirectCheck(i)) ++installed;
        else { char item[16]; sprintf_s(item, " %x", kDirectChecks[i].site); missing += item; }
    }
    UpdateDirectAnswers();
    directInstalled = installed;
    char text[256];
    sprintf_s(text, "Direct hero checks: %d of %d patched%s%s", installed, static_cast<int>(kDirectCount), missing.empty() ? "" : "; unexpected code at", missing.c_str());
    Log(text);
}

DWORD WINAPI Report(void*) {
    LONG lastCalls = -1, lastWrites = -1, lastSkill = -1, lastUltimate = -1, lastPassive = -1;
    for (;;) {
        Sleep(5000);
        if (viewSkill != lastSkill || viewUltimate != lastUltimate || viewPassive != lastPassive) {
            lastSkill = viewSkill;
            lastUltimate = viewUltimate;
            lastPassive = viewPassive;
            char text[160];
            sprintf_s(text, "Hero view: skill hero=%ld ultimate hero=%ld passive hero=%ld answers so far=%ld", lastSkill, lastUltimate, lastPassive,
                      viewAnswers);
            Log(text);
        }
        // Every 30 s: which hero checks the Tarnished's code paths reached (asked) and how often the view answered with a hero.
        static unsigned ticks = 0;
        if (++ticks % 6 == 0) {
            std::string line = "Hero view sites (site:hero asked/answered):";
            for (size_t i = 0; i < sizeof kHeroChecks / sizeof kHeroChecks[0]; ++i) {
                if (!siteAsked[i]) continue;
                char item[64];
                sprintf_s(item, " %x:%u %ld/%ld", kHeroChecks[i].site, kHeroChecks[i].hero, siteAsked[i], siteAnswered[i]);
                line += item;
            }
            Log(line.c_str());
            std::string others = "Hero view other callers (site count firstTick):";
            for (const OtherCaller& c : otherCallers) {
                if (!c.site) continue;
                char item[64];
                sprintf_s(item, " %lx %ld %llu", static_cast<unsigned long>(c.site), c.count, static_cast<unsigned long long>(c.firstTick));
                others += item;
            }
            Log(others.c_str());
        }
        if (relicCalls != lastCalls || writes + relicFileReads * 1000 != lastWrites) {
            lastCalls = relicCalls;
            lastWrites = writes + relicFileReads * 1000;
            char text[320];
            sprintf_s(text,
                      "Relic manager constructions=%ld tarnishedNodes=%ld saveWrites=%ld nodeLeftOut=%ld writeFailures=%ld fileWrites=%ld "
                      "fileReads=%ld loadoutsRestored=%ld loadoutsMissing=%ld",
                      relicCalls, relicNodes, writes, detached, writeFailures, relicFileWrites, relicFileReads, relicRestored,
                      relicRestoreMissing);
            Log(text);
        }
    }
}
}  // namespace

namespace {
// ---- the loadout, kept beside the save -------------------------------------------------------------------------------------------
// The menu stores the loadout as event flags, which become readable only after the save is loaded, while the character is first built from
// the preset row before that. The runtime therefore asks for the last known loadout (ChrHero11SavedLoadout) to patch the preset early.
const wchar_t* LoadoutFile() noexcept {return chr::storage::Data().loadout.c_str();}
volatile LONG savedSkill = 0, savedUltimate = 0, savedPassive = 0, savedRead = 0, savedValid = 0;
void ReadSavedLoadout() noexcept {
    if (InterlockedExchange(&savedRead, 1)) return;
    std::string text;if(!chr::sidecar::Read(LoadoutFile(),text,256))return;
    int skill = 0, ultimate = 0, passive = 0;
    if (sscanf_s(text.c_str(), "tarnished-loadout 1 skill %d ultimate %d passive %d", &skill, &ultimate, &passive) == 3&&skill>=0&&skill<=10&&ultimate>=0&&ultimate<=10&&passive>=0&&passive<=10) {
        savedSkill = skill;
        savedUltimate = ultimate;
        savedPassive = passive;
        savedValid = 1;
    }
}
bool WriteSavedLoadout(int skill, int ultimate, int passive) noexcept {
    char text[128]{};sprintf_s(text,"tarnished-loadout 1 skill %d ultimate %d passive %d\n",skill,ultimate,passive);
    return chr::sidecar::Write(LoadoutFile(),text,256);
}
}  // namespace

// Called by the Tarnished runtime (chr_face_render.dll) whenever the loadout's skill, ultimate or passive hero changes (only once the menu's
// flags have been read, so the values are the player's real choice; 0 = none, build 187).
extern "C" __declspec(dllexport) void ChrHero11SetLoadout(int skill, int ultimate, int passive) {
    InterlockedExchange(&viewSkill, skill >= 1 && skill <= 10 ? skill : 0);
    InterlockedExchange(&viewUltimate, ultimate >= 1 && ultimate <= 10 ? ultimate : 0);
    InterlockedExchange(&viewPassive, passive >= 1 && passive <= 10 ? passive : 0);
    UpdateDirectAnswers();
    ReadSavedLoadout();
    if ((!savedValid||skill != savedSkill || ultimate != savedUltimate || passive != savedPassive)&&WriteSavedLoadout(skill,ultimate,passive)) {
        savedSkill = skill;
        savedUltimate = ultimate;
        savedPassive = passive;
        savedValid = 1;
    }
}
// The last loadout seen in an earlier session; false when there is none.
extern "C" __declspec(dllexport) bool ChrHero11SavedLoadout(int* skill, int* ultimate, int* passive) {
    ReadSavedLoadout();
    // 0 = none (build 187); anything outside 0..10 means no usable file.
    if (!savedValid || savedSkill < 0 || savedSkill > 10 || savedUltimate < 0 || savedUltimate > 10 || savedPassive < 0 || savedPassive > 10) return false;
    *skill = savedSkill;
    *ultimate = savedUltimate;
    *passive = savedPassive;
    return true;
}
// Older runtimes (builds 147/148): the passive follows the skill.
extern "C" __declspec(dllexport) void ChrHero11SetHeroes(int skill, int ultimate) { ChrHero11SetLoadout(skill, ultimate, skill); }

namespace {
// Reads chr_hero11.roles.txt (optional) next to the DLL: "<site hex> <letters S/U/P>" per line overrides that site's roles.
void LoadRoleOverrides() noexcept {
    wchar_t path[32768];
    if (!GetModuleFileNameW(ownModule, path, 32768)) return;
    std::wstring file(path);
    const size_t slash = file.find_last_of(L"\\/");
    file = file.substr(0, slash + 1) + L"chr_hero11.roles.txt";
    FILE* input = nullptr;
    if (_wfopen_s(&input, file.c_str(), L"r") || !input) return;
    char line[128];
    int applied = 0;
    while (fgets(line, sizeof line, input)) {
        unsigned site = 0;
        char letters[16]{};
        if (sscanf_s(line, "%x %15s", &site, letters, static_cast<unsigned>(sizeof letters)) != 2) continue;
        uint8_t roles = 0;
        for (const char* c = letters; *c; ++c) roles |= *c == 'S' || *c == 's' ? kSkill : *c == 'U' || *c == 'u' ? kUltimate : *c == 'P' || *c == 'p' ? kPassive : 0;
        for (HeroCheck& check : kHeroChecks)
            if (check.site == site) { check.roles = roles; ++applied; }
    }
    fclose(input);
    char text[96];
    sprintf_s(text, "Hero view: %d role overrides from chr_hero11.roles.txt", applied);
    Log(text);
}
}  // namespace

#include "hks_loadout.inl"
#include "startup_params.inl"
#include "executor_hud.inl"

extern "C" __declspec(dllexport) void ChrHero11RefreshStats(uintptr_t data) { startup::RefreshStats(data); }

extern "C" __declspec(dllexport) bool ChrHero11Initialize(void) {
    base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    Log("Hero 11 patches starting");
    if(!chr::storage::Initialize()){Log("Player storage unavailable or ambiguous; select a valid account in the launcher");return false;}
    ReadSavedLoadout();
    if (savedValid && savedSkill >= 0 && savedSkill <= 10 && savedUltimate >= 0 && savedUltimate <= 10 && savedPassive >= 0 && savedPassive <= 10) {
        viewSkill = savedSkill; viewUltimate = savedUltimate; viewPassive = savedPassive;
    }
    if (!InstallHksLoadout()) return false;
    if (!startup::Install()) return false;
    // The node is only safe once the save writer leaves it out.
    if (InstallSaveWriter()) {
        InstallSaveReader();
        InstallRelicNodes();
    }
    else Log("Relic nodes: skipped (the relic save block cannot take an extra hero)");
    LoadRoleOverrides();
    InstallHeroView();
    InstallDirectChecks();
    executorHud::Install();
    if (HANDLE worker = CreateThread(nullptr, 0, Report, nullptr, 0, nullptr)) CloseHandle(worker);
    return true;
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { ownModule = instance; DisableThreadLibraryCalls(instance); }
    return TRUE;
}
