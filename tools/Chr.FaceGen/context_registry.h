#pragma once
#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace chr::facegen {
template<class Dataset> struct ContextRegistry {
    std::mutex mutex;
    std::unordered_map<std::uint64_t,std::shared_ptr<const Dataset>> contexts;
    std::uint64_t nextHandle=1;
};

// Late client destructors may call Destroy after other translation units have
// begun CRT teardown. Keep the registry and its mutex alive to process exit,
// rather than relying on cross-TU static destruction order. Explicit Destroy
// still releases an entry; entered evaluations retain their shared dataset.
// The module must remain loaded while callers exist. The bounded registry's
// remaining storage is reclaimed by the OS at exit, not reused by callbacks.
template<class Dataset> ContextRegistry<Dataset>& PersistentRegistry() {
    static auto* const state=new ContextRegistry<Dataset>();
    return *state;
}
} // namespace chr::facegen
