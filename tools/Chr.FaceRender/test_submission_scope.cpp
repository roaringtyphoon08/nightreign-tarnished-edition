#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <cstring>
#include "submission_scope.h"

using namespace chr::render;
namespace {
unsigned checks = 0, calls = 0, binds = 0;
void Check(bool value) { ++checks; if (!value) { std::printf("FAIL %u\n", checks); ExitProcess(1); } }
void* Ptr(std::uintptr_t value) { return reinterpret_cast<void*>(value); }
std::uint32_t Bits(float value) { std::uint32_t result; std::memcpy(&result, &value, 4); return result; }
float Float(std::uint32_t value) { float result; std::memcpy(&result, &value, 4); return result; }
struct alignas(8) NativeDescriptor {
    unsigned char before[0x30]{};
    Patch* helper = nullptr;
    std::uint64_t unrelated = 0;
    unsigned char after[0x98]{};
};
static_assert(offsetof(NativeDescriptor, helper) == 0x30);
Submission expected{};
Patch* expectedHelper = nullptr;
Patch* borrowed = nullptr;
bool inspectDescriptor = true, nested = false;
Submission nestedArgs{};
Patch* nestedPatch = nullptr;
NativeDescriptor* outerDescriptor = nullptr;

void FakeBind(void*, std::uint32_t slot, std::uint32_t count, void* const* buffers,
    const std::uint32_t* strides, const std::uint32_t* offsets) {
    Check(slot == 0 && count == 1 && *buffers == Ptr(0x999));
    Check(*strides == 12 && *offsets == 0); ++binds;
}
void Fill(Patch& patch) {
    patch.bind = FakeBind; patch.count = 1;
    patch.bindings[0] = {Ptr(0x101), Ptr(0x202), 0, 0, Ptr(0x999), 120, 0, 10};
    Check(Enable(patch));
}
Submission Args(void* descriptor, std::uint32_t bits) {
    return {Ptr(0x1111222233334444), Ptr(0x2222333344445555), Ptr(0x3333444455556666),
        0x4444555566667777, descriptor, 0x6666777788889999, 0x777788889999aaaa,
        0x88889999aaaabbbb, 0x9999aaaabbbbcccc, 0xaaaabbbbccccdddd, Float(bits)};
}
__declspec(noinline) void __fastcall Original(void* model, void* context, void* resource,
    std::uintptr_t a4, void* descriptor, std::uintptr_t a6, std::uintptr_t a7,
    std::uintptr_t a8, std::uintptr_t a9, std::uintptr_t a10, float a11) {
    ++calls;
    Check(model == expected.model); Check(context == expected.context);
    Check(resource == expected.resourceInterface); Check(a4 == expected.opaque4);
    Check(descriptor == expected.descriptor); Check(a6 == expected.opaque6);
    Check(a7 == expected.opaque7); Check(a8 == expected.opaque8);
    Check(a9 == expected.bounds32); Check(a10 == expected.opaque10);
    Check(Bits(a11) == Bits(expected.scalar11));
    if (!inspectDescriptor) return;
    auto* native = static_cast<NativeDescriptor*>(descriptor);
    Check(native->helper == expectedHelper);
    borrowed = native->helper; // Simulate the native raw-pointer draw aggregate.
    native->unrelated = 0xabcdef0123456789;
    if (nested) {
        nested = false;
        const auto saved = expected;
        auto* savedHelper = expectedHelper;
        expected = nestedArgs; expectedHelper = nestedPatch;
        Check(SubmitScoped(Original, nestedArgs, nestedPatch, true));
        Check(static_cast<NativeDescriptor*>(nestedArgs.descriptor)->helper == nullptr);
        Check(outerDescriptor->helper == savedHelper);
        expected = saved; expectedHelper = savedHelper;
    }
}
}
int main() {
    Patch patch, second, disabled;
    Fill(patch); Fill(second);
    NativeDescriptor descriptor;
    const std::uint32_t patterns[] = {0, 0x80000000, 0x3f800000, 0x7f800000,
        0xff800000, 0x7fc12345, 0x7fa12345, 1, 0x007fffff};
    for (auto bits : patterns) {
        expected = Args(&descriptor, bits); expectedHelper = &patch;
        const auto oldCalls = calls;
        Check(SubmitScoped(Original, expected, &patch, true));
        Check(calls == oldCalls + 1 && descriptor.helper == nullptr);
        Check(descriptor.unrelated == 0xabcdef0123456789);
        for (auto byte : descriptor.before) Check(byte == 0);
        for (auto byte : descriptor.after) Check(byte == 0);
    }
    // Eligibility false, absent patch, disabled patch and native helper pass through.
    for (unsigned mode = 0; mode < 4; ++mode) {
        descriptor.helper = mode == 3 ? &second : nullptr;
        expectedHelper = descriptor.helper; expected = Args(&descriptor, 0x3f012345);
        auto* supplied = mode == 1 ? nullptr : mode == 2 ? &disabled : &patch;
        const auto oldCalls = calls;
        Check(!SubmitScoped(Original, expected, supplied, mode != 0));
        Check(calls == oldCalls + 1 && descriptor.helper == expectedHelper);
    }
    descriptor.helper = nullptr;
    // Bad descriptor eligibility cannot suppress the original call. The mock
    // intentionally does not dereference these arguments; a real native caller
    // is still responsible for passing its own valid arguments.
    inspectDescriptor = false;
    void* badDescriptors[] = {nullptr, Ptr(1), Ptr(UINTPTR_MAX), Ptr(0x1000)};
    for (void* bad : badDescriptors) {
        expected = Args(bad, 0x3f800000); const auto oldCalls = calls;
        Check(!SubmitScoped(Original, expected, &patch, true));
        Check(calls == oldCalls + 1);
    }
    // Readable but non-writable cell: write rejection still passes through once.
    auto* page = VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Check(page != nullptr);
    DWORD protection;
    Check(VirtualProtect(page, 4096, PAGE_READONLY, &protection) != 0);
    expected = Args(page, 0x80000000); const auto oldCalls = calls;
    Check(!SubmitScoped(Original, expected, &patch, true)); Check(calls == oldCalls + 1);
    Check(*reinterpret_cast<Patch**>(static_cast<unsigned char*>(page) + 0x30) == nullptr);
    Check(VirtualFree(page, 0, MEM_RELEASE) != 0);
    inspectDescriptor = true;

    NativeDescriptor inner;
    expected = Args(&descriptor, 0x40000000); expectedHelper = &patch;
    nestedArgs = Args(&inner, 0x40400000); nestedPatch = &second;
    outerDescriptor = &descriptor; nested = true;
    const auto beforeNested = calls;
    Check(SubmitScoped(Original, expected, &patch, true));
    Check(calls == beforeNested + 2 && descriptor.helper == nullptr && inner.helper == nullptr);
    Check(inner.unrelated == 0xabcdef0123456789);
    // A deferred borrower survives descriptor restoration; no model is consulted.
    Check(borrowed == &second);
    void* cache = Ptr(0xfeed);
    struct Context { void* unused; void** indirect; } context{nullptr, &cache};
    Descriptor stream{0, 0, 0, 0, Ptr(0x202), Ptr(0x101), nullptr};
    Check(borrowed->vtable->position(borrowed, &context, &stream) && binds == 1);
    std::printf("PASS %u scoped-submission checks; %u native submissions\n", checks, calls);
    return 0;
}
