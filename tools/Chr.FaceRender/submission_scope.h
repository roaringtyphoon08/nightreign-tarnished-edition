// Original scoped draw-submission contract. No engine addresses or hooks.
#pragma once
#include "position_patch.h"

namespace chr::render {
// Exact Windows x64 call boundary: ten pointer-sized arguments followed by
// one float32 stack argument. Do not replace this with a variadic function.
using Submit = void (__fastcall *)(void* model, void* context, void* resourceInterface,
    std::uintptr_t opaque4, void* descriptor, std::uintptr_t opaque6,
    std::uintptr_t opaque7, std::uintptr_t opaque8, std::uintptr_t bounds32,
    std::uintptr_t opaque10, float scalar11);
struct Submission {
    void* model;
    void* context;
    void* resourceInterface;
    std::uintptr_t opaque4;
    void* descriptor;
    std::uintptr_t opaque6, opaque7, opaque8, bounds32, opaque10;
    float scalar11;
};

// Preconditions: original is nonnull; arguments belong to a currently executing
// native submission. retained, if nonnull, is a valid process-lifetime Patch.
// The caller proves owner/resource identities, native override eligibility,
// ready GPU buffers, and synchronized immutable registration before eligible=true.
// Calls original exactly once, even when injection is rejected. Returns whether
// injection occurred, NOT native draw success. Only descriptor+0x30 is restored;
// all unrelated native writes survive. Native faults/exceptions are not swallowed.
bool SubmitScoped(Submit original, const Submission& args, Patch* retained,
    bool eligible) noexcept;
} // namespace chr::render
