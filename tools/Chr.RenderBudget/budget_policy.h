#pragma once
// Original portable policy only. No engine addresses, reads, allocations or hooks.
// Integration must qualify the single native callsite and the readable/writable
// spans before entering, and retain the aligned copy through process exit.
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <utility>

namespace chr::render_budget {
inline constexpr std::size_t ConfigSize=0x498;
inline constexpr std::size_t BudgetOffset=0x26C;
inline constexpr std::uint32_t BaselineBudget=192;
inline constexpr std::uint32_t ExpandedBudget=512;
inline constexpr std::size_t RequiredAlignment=16;
inline constexpr std::size_t QueueCount=4;
inline constexpr std::size_t QueueEntryBytes=16;
inline constexpr std::size_t QueueStorageBytes=ExpandedBudget*QueueEntryBytes;

enum class CopyStatus { Ready, Null, Short, Misaligned, AddressOverflow, Overlap, UnsupportedBudget, InteriorReference };
inline bool SpanEnd(std::uintptr_t begin,std::size_t bytes,std::uintptr_t& end) noexcept {
    if(!begin || !bytes || bytes>std::numeric_limits<std::uintptr_t>::max()-begin)return false;
    end=begin+bytes;return true;
}
inline std::uint32_t ReadBudget(const void* source) noexcept {
    // Explicit little endian, independent of the compiler host byte order.
    const auto* p=static_cast<const unsigned char*>(source)+BudgetOffset;
    return std::uint32_t(p[0])|(std::uint32_t(p[1])<<8)|(std::uint32_t(p[2])<<16)|(std::uint32_t(p[3])<<24);
}
inline CopyStatus PrepareConfig(const void* source,std::size_t sourceBytes,void* retained,std::size_t retainedBytes) noexcept {
    if(!source || !retained)return CopyStatus::Null;
    if(sourceBytes<ConfigSize || retainedBytes<ConfigSize)return CopyStatus::Short;
    const auto s=reinterpret_cast<std::uintptr_t>(source),d=reinterpret_cast<std::uintptr_t>(retained);
    if(d%RequiredAlignment)return CopyStatus::Misaligned;
    std::uintptr_t se{},de{};
    if(!SpanEnd(s,ConfigSize,se)||!SpanEnd(d,ConfigSize,de))return CopyStatus::AddressOverflow;
    if(s<de && d<se)return CopyStatus::Overlap;
    const auto budget=ReadBudget(source);
    if(budget!=0 && budget!=BaselineBudget)return CopyStatus::UnsupportedBudget;
    const auto* input=static_cast<const unsigned char*>(source);
    // Conservative absolute self-reference rejection. Inspect EVERY byte offset,
    // including packed/unaligned pointer storage, without dereferencing any word.
    // This can reject coincidental integers. It cannot prove absence of encoded
    // relative pointers, or equivalence of arbitrary native config identities.
    for(std::size_t i=0;i+8<=ConfigSize;i++){
        std::uint64_t value=0;
        for(unsigned j=0;j<8;j++)value|=std::uint64_t(input[i+j])<<(8*j);
        if(value>=s && value<se)return CopyStatus::InteriorReference;
    }
    std::memcpy(retained,source,ConfigSize);
    auto* output=static_cast<unsigned char*>(retained)+BudgetOffset;
    for(unsigned j=0;j<4;j++)output[j]=static_cast<unsigned char>(ExpandedBudget>>(8*j));
    return CopyStatus::Ready;
}
inline bool IsExactBudgetCopy(const void* source,const void* retained) noexcept {
    if(!source||!retained || ReadBudget(retained)!=ExpandedBudget)return false;
    const auto* s=static_cast<const unsigned char*>(source);const auto* d=static_cast<const unsigned char*>(retained);
    for(std::size_t i=0;i<ConfigSize;i++)if((i<BudgetOffset||i>=BudgetOffset+4)&&s[i]!=d[i])return false;
    return true;
}

// Caller must acquire a stable native snapshot and perform platform-specific
// committed/readable region checks. These booleans are evidence inputs, not a
// replacement for those checks. No pointed-to record contents are interpreted.
struct QueueSnapshot {
    std::uintptr_t identity{},begin{},usedEnd{},reservedEnd{},staging{};
    std::uint32_t count{},capacity{};
    bool headerReadable{},vectorReadable{},stagingReadable{};
    std::size_t vectorReadableBytes{},stagingReadableBytes{};
};
enum class QueueStatus { Ready, Null, Unreadable, Capacity, Count, AddressOverflow, VectorExtent, UsedExtent, Alias };
inline QueueStatus ValidateQueues(const QueueSnapshot* queues,std::size_t count) noexcept {
    if(!queues || count!=QueueCount)return QueueStatus::Null;
    std::uintptr_t allocations[QueueCount*2]{},ends[QueueCount*2]{};
    for(std::size_t i=0;i<QueueCount;i++){
        const auto& q=queues[i];
        if(!q.identity||!q.begin||!q.staging)return QueueStatus::Null;
        if(!q.headerReadable||!q.vectorReadable||!q.stagingReadable||
            q.vectorReadableBytes<QueueStorageBytes||q.stagingReadableBytes<QueueStorageBytes)return QueueStatus::Unreadable;
        if(q.capacity!=ExpandedBudget)return QueueStatus::Capacity;
        if(q.count>q.capacity)return QueueStatus::Count;
        allocations[i*2]=q.begin;allocations[i*2+1]=q.staging;
        if(!SpanEnd(q.begin,QueueStorageBytes,ends[i*2])||!SpanEnd(q.staging,QueueStorageBytes,ends[i*2+1]))return QueueStatus::AddressOverflow;
        if(q.reservedEnd!=ends[i*2])return QueueStatus::VectorExtent;
        // The native vector's used end is separate from the staging count.
        // Do not invent equality between them or require an empty live queue.
        if(q.usedEnd<q.begin||q.usedEnd>q.reservedEnd||(q.usedEnd-q.begin)%QueueEntryBytes)return QueueStatus::UsedExtent;
        for(std::size_t j=0;j<i;j++)if(q.identity==queues[j].identity)return QueueStatus::Alias;
    }
    for(std::size_t i=0;i<QueueCount*2;i++)for(std::size_t j=0;j<i;j++)
        if(allocations[i]<ends[j]&&allocations[j]<ends[i])return QueueStatus::Alias;
    return QueueStatus::Ready;
}

enum class Phase : unsigned { Fresh, Preparing, Forwarding, Complete };
class OneShotPolicy final {
public:
    OneShotPolicy() noexcept=default;
    OneShotPolicy(const OneShotPolicy&)=delete;
    OneShotPolicy& operator=(const OneShotPolicy&)=delete;
    Phase State() const noexcept{return phase_.load(std::memory_order_acquire);}
    CopyStatus LastCopyStatus() const noexcept{return status_.load(std::memory_order_acquire);}
    // Every invocation forwards exactly once. Only the first may substitute its
    // retained copy. Reentry/duplicates forward THEIR original source unchanged.
    // A refused copy consumes the attempt. No retry, resetting, allocation, or
    // exceptions are introduced; the callable's behavior remains its own duty.
    template<class Forward>
    auto Dispatch(const void* source,std::size_t sourceBytes,void* retained,std::size_t retainedBytes,Forward&& forward)
        noexcept(noexcept(std::forward<Forward>(forward)(source))) -> decltype(std::forward<Forward>(forward)(source)) {
        Phase expected=Phase::Fresh;
        if(!phase_.compare_exchange_strong(expected,Phase::Preparing,std::memory_order_acq_rel))
            return std::forward<Forward>(forward)(source);
        const auto result=PrepareConfig(source,sourceBytes,retained,retainedBytes);
        status_.store(result,std::memory_order_release);
        phase_.store(Phase::Forwarding,std::memory_order_release);
        struct Completion {std::atomic<Phase>& phase;~Completion(){phase.store(Phase::Complete,std::memory_order_release);}} done{phase_};
        return std::forward<Forward>(forward)(result==CopyStatus::Ready?retained:source);
    }
private:
    std::atomic<Phase> phase_{Phase::Fresh};
    std::atomic<CopyStatus> status_{CopyStatus::Null};
};
} // namespace chr::render_budget
