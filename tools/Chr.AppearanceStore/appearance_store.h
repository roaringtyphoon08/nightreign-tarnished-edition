#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>

namespace chr::appearance {
inline constexpr std::size_t FaceBytes=288, MaximumStoreBytes=1024*1024;
inline constexpr std::int64_t MaximumRevision=INT64_MAX;
struct Error:std::runtime_error { using std::runtime_error::runtime_error; };
struct Binding {
    // Exact canonical spelling from Python SaveBinding.create; runtime caller
    // must establish account/native-slot identity. No SL2 access in this module.
    std::string savePath,account;
    std::optional<std::string> nativeSlot;
};
struct Catalog {
    std::map<std::string,std::set<std::string>> options;
    std::set<std::int64_t> commonWeapons;
    std::map<std::int64_t,std::string> armorSlots;
};
struct Snapshot { std::string json,integrity; std::int64_t revision{}; };
struct Draft {
    std::string transactionId,bindingHash,baseIntegrity,recordJson;
    std::int64_t expectedRevision{};
};
struct Prepared { Draft draft;std::string recordHash; };
struct ApplyAcknowledgement {
    std::string transactionId,recordHash,bindingHash,applicationGeneration;
    std::int64_t expectedRevision{};
    bool applied{};
};
// Python json.dumps(sort_keys=True,separators=(',',':'),ensure_ascii=True)
// compatible serialization for v2 supported types, and UTF8 SHA256 utility.
std::string CanonicalJson(const std::string& json);
std::string Sha256(const std::string& bytes);

class Store final {
public:
    Store(std::filesystem::path sidecar,Catalog catalog,Binding binding);
    Store(const Store&)=delete;Store& operator=(const Store&)=delete;
    // All methods are worker-only, blocking filesystem/mutex operations. Never
    // call from frame callbacks. Outputs own their strings/bytes; no engine ptrs.
    Snapshot Read();
    Draft Begin(const std::string& characterJson,const std::array<std::uint8_t,FaceBytes>& face,
                char bodyType,std::int64_t expectedRevision);
    Prepared Prepare(const Draft& draft);
    void Cancel(const Draft& draft);
    Snapshot CommitAfterApply(const Prepared&,const ApplyAcknowledgement&);
    std::filesystem::path LastBackup();
private:
    Snapshot ReadUnlocked();
    void RequireDraft(const Draft&) const;
    std::filesystem::path path_,lastBackup_;
    Catalog catalog_;
    std::string bindingJson_;
    std::mutex mutex_;
    std::optional<Draft> draft_;
    std::optional<Prepared> prepared_;
};
// ApplyAcknowledgement is a caller assertion, NOT engine evidence. The native
// adapter must verify successful actual Roundtable application and matching
// owner/editor generation before issuing it. Staged assets/preview are not
// successful application. Caller restores actor state on cancel/failed commit.
}
