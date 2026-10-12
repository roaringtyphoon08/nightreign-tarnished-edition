#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <initializer_list>
#include <limits>
#include "position_patch.h"

using namespace chr::render;
namespace {
unsigned checks = 0, calls = 0;
void Check(bool ok) { ++checks; if (!ok) { std::printf("FAIL %u\n", checks); ExitProcess(1); } }
struct Cache { void* buffer = nullptr; std::uint32_t stride = 0, offset = 0; };
void FakeBind(void* target, std::uint32_t slot, std::uint32_t count,
              void* const* buffers, const std::uint32_t* strides, const std::uint32_t* offsets) {
    Check(slot == 0 && count == 1);
    auto& cache = *static_cast<Cache*>(target);
    cache = {*buffers, *strides, *offsets};
    ++calls;
}
void* Ptr(std::uintptr_t value) { return reinterpret_cast<void*>(value); }
void Fill(Patch& patch, void* buffer) {
    patch.bind = FakeBind;
    patch.count = 2;
    patch.bindings[0] = {Ptr(0x10), Ptr(0x20), 256, 0, buffer, 8192, 0, 128};
    patch.bindings[1] = {Ptr(0x30), Ptr(0x40), 4096, 0, buffer, 8192, 1536, 200};
}
}
int main() {
    Cache cache;
    void* cachePointer = &cache;
    struct Context { void* unknown; void** indirect; } context{nullptr, &cachePointer};
    Patch a, b;
    Fill(a, Ptr(0x100)); Fill(b, Ptr(0x200));
    Check(ValidatePlan(a) && ValidatePlan(b));
    Descriptor desc{0, 256, 0, 0, Ptr(0x20), Ptr(0x10), Ptr(0x999)};
    Check(!a.vtable->position(&a, &context, &desc) && calls == 0);
    Check(Enable(a) && Enable(b));
    Check(a.vtable->position(&a, &context, &desc) && cache.buffer == Ptr(0x100)
        && cache.stride == 12 && cache.offset == 0);
    Check(b.vtable->position(&b, &context, &desc) && cache.buffer == Ptr(0x200));
    // Identical shared-source pointer values resolve to different owned buffers.
    desc = {0, 4096, 0, 0, Ptr(0x40), Ptr(0x30), nullptr};
    Check(a.vtable->position(&a, &context, &desc) && cache.offset == 1536);
    const unsigned accepted = calls;
    for (unsigned field = 0; field < 6; ++field) {
        auto wrong = desc;
        switch (field) {
        case 0: wrong.streamIndex = 1; break;
        case 1: ++wrong.byteOffset; break;
        case 2: ++wrong.instanceIndex; break;
        case 3: ++wrong.reserved; break;
        case 4: wrong.streamRecord = Ptr(0x41); break;
        case 5: wrong.mesh = Ptr(0x31); break;
        }
        Check(!a.vtable->position(&a, &context, &wrong) && calls == accepted);
    }
    Check(!a.vtable->other(&a, &context, Ptr(1)));
    Check(!a.vtable->query(&a));
    Check(!a.vtable->position(&a, nullptr, &desc));
    Check(!a.vtable->position(&a, Ptr(1), &desc));
    Check(!a.vtable->position(&a, &context, nullptr));
    Check(!a.vtable->position(&a, &context, static_cast<Descriptor*>(Ptr(1))));
    context.indirect = nullptr;
    Check(!a.vtable->position(&a, &context, &desc));
    context.indirect = &cachePointer;
    cachePointer = nullptr;
    Check(!a.vtable->position(&a, &context, &desc));
    cachePointer = &cache;
    Check(a.vtable->destroy(&a, 1) == &a);
    Check(!a.vtable->position(&a, &context, &desc) && calls == accepted);
    Check(b.vtable->position(&b, &context, &desc));
    // Thumbnail-only helpers survive borrowed native destroy requests. Stored
    // source identities are deliberately invalid addresses: equality only.
    Patch thumbnail(PatchRetention::ProcessRetainedThumbnail);
    Fill(thumbnail, Ptr(0x300));
    Check(ValidatePlan(thumbnail) && !thumbnail.enabled.load());
    Check(thumbnail.vtable->destroy(&thumbnail, 1) == &thumbnail && !thumbnail.enabled.load());
    Check(Enable(thumbnail));
    for (auto flags : {0u, 1u, std::numeric_limits<unsigned>::max()}) {
        Check(thumbnail.vtable->destroy(&thumbnail, flags) == &thumbnail && thumbnail.enabled.load());
        Check(thumbnail.vtable->position(&thumbnail, &context, &desc)
            && cache.buffer == Ptr(0x300) && cache.offset == 1536);
    }
    thumbnail.enabled.store(false);
    Check(thumbnail.vtable->destroy(&thumbnail, 0) == &thumbnail && !thumbnail.enabled.load());
    Check(!thumbnail.vtable->position(&thumbnail, &context, &desc));
    Patch invalid(static_cast<PatchRetention>(99));
    Fill(invalid, Ptr(0x400));
    Check(!ValidatePlan(invalid) && !Enable(invalid));
    const Vtable unknown{};
    invalid.vtable = &unknown;
    Check(!ValidatePlan(invalid) && !Enable(invalid));
    // Fail closed before publication for malformed immutable plans.
    for (unsigned field = 0; field < 12; ++field) {
        Patch bad;
        Fill(bad, Ptr(0x100));
        switch (field) {
        case 0: bad.count = 0; break;
        case 1: bad.count = MaxMeshes + 1; break;
        case 2: bad.bind = nullptr; break;
        case 3: bad.bindings[0].mesh = nullptr; break;
        case 4: bad.bindings[0].streamRecord = nullptr; break;
        case 5: bad.bindings[0].buffer = nullptr; break;
        case 6: bad.bindings[0].vertexCount = 0; break;
        case 7: bad.bindings[0].vertexCount = std::numeric_limits<std::uint32_t>::max(); break;
        case 8: bad.bindings[0].targetByteOffset = 0xfffffffc; break;
        case 9: bad.bindings[0].targetByteOffset = 1; break;
        case 10: bad.bindings[1].mesh = bad.bindings[0].mesh; break;
        case 11: bad.bindings[1].streamRecord = bad.bindings[0].streamRecord; break;
        }
        Check(!ValidatePlan(bad));
        Check(!Enable(bad) && !bad.enabled.load());
    }
    std::printf("PASS: %u checks; explicit callback ABI, per-patch isolation, native fallback, bounds and disable\n", checks);
}
