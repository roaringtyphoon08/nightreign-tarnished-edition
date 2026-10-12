#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <exception>
#include "submission_scope.h"

namespace chr::render {
namespace {
constexpr std::uintptr_t HelperOffset = 0x30;

// Only eligibility access is guarded. The native call and the subsequent
// restoration are deliberately outside SEH: hiding a partial submission fault
// could cause a second draw or disguise an engine lifetime violation.
bool Install(void* descriptor, Patch* retained, Patch**& cell) noexcept {
    const auto address = reinterpret_cast<std::uintptr_t>(descriptor);
    if (!address || address > UINTPTR_MAX - HelperOffset
        || (address + HelperOffset) % alignof(Patch*)) return false;
    auto* candidate = reinterpret_cast<Patch**>(address + HelperOffset);
    __try {
        if (*candidate != nullptr) return false;
        *candidate = retained;
        cell = candidate;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
}

bool SubmitScoped(Submit original, const Submission& args, Patch* retained,
    bool eligible) noexcept {
    if (!original) std::terminate(); // Configuration error, never a dropped draw.
    Patch** cell = nullptr;
    const bool installed = eligible && retained
        && retained->enabled.load(std::memory_order_acquire)
        && Install(args.descriptor, retained, cell);
    original(args.model, args.context, args.resourceInterface, args.opaque4,
        args.descriptor, args.opaque6, args.opaque7, args.opaque8, args.bounds32,
        args.opaque10, args.scalar11);
    if (installed) *cell = nullptr;
    return installed;
}
} // namespace chr::render
