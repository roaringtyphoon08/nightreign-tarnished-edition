// Original immutable upload contract. No game addresses, hooks or GPU calls.
#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace chr::render {
constexpr std::size_t MaxUploadBuffers = 64;
constexpr std::size_t MaxUploadBytes = 8 * 1024 * 1024;

struct BufferDescriptor {
    std::uint32_t byteCount;
    std::uint8_t mode, reserved5;
    std::uint16_t bindFlags;
    std::uint32_t cpuFlags, miscFlags, elementBytes, reserved20;
};
static_assert(sizeof(void*) == 8, "Native buffer ABI requires x64");
static_assert(sizeof(BufferDescriptor) == 24);
static_assert(offsetof(BufferDescriptor, byteCount) == 0);
static_assert(offsetof(BufferDescriptor, mode) == 4);
static_assert(offsetof(BufferDescriptor, reserved5) == 5);
static_assert(offsetof(BufferDescriptor, bindFlags) == 6);
static_assert(offsetof(BufferDescriptor, cpuFlags) == 8);
static_assert(offsetof(BufferDescriptor, miscFlags) == 12);
static_assert(offsetof(BufferDescriptor, elementBytes) == 16);
static_assert(offsetof(BufferDescriptor, reserved20) == 20);
struct InitialData {
    const void* bytes;
    std::uint64_t reserved;
};
static_assert(sizeof(InitialData) == 16);
static_assert(offsetof(InitialData, bytes) == 0);
static_assert(offsetof(InitialData, reserved) == 8);

// Windows x64 uses its unified calling convention. Native status byte 0 is
// success. The four optional allocation/context arguments must all be null.
using BufferFactory = std::uint8_t (*)(void* deviceLike, void** output,
    const BufferDescriptor*, const InitialData*, void*, void*, void*, void*);
struct UploadRequest { const void* bytes; std::size_t byteCount; };
enum class UploadState : std::uint8_t {
    Empty, Preparing, Pending, Executing, Ready, Failed, Rejected
};
enum class UploadResult : std::uint8_t { NotPending, Failed, Published };

class ImmutableUploadBatch {
public:
    ImmutableUploadBatch() = default;
    ImmutableUploadBatch(const ImmutableUploadBatch&) = delete;
    ImmutableUploadBatch& operator=(const ImmutableUploadBatch&) = delete;

    // Call outside engine callbacks. Copies CPU bytes before marking Pending.
    // requests[0..count) and each nonempty source range must be readable and
    // stable for this call. Invalid nonnull pointers cannot be validated here.
    // A rejected or attempted batch is terminal; use a separate batch to plan
    // a different diagnostic, never automatically retry engine failures.
    bool prepare(const UploadRequest* requests, std::size_t count) noexcept;

    // CALLER CONTRACT: only invoke from the future verified, allowlisted native
    // factory caller after its original call succeeds, on that same thread.
    // The factory pointer and device/context lifetime must be validated by that
    // integration layer. This method does not establish readiness/thread safety.
    // No allocation or filesystem work occurs here. Native upload may block.
    UploadResult executePendingBatch(void* deviceLike, BufferFactory factory);

    UploadState state() const noexcept { return state_.load(std::memory_order_acquire); }
    // Acquire publication before reading immutable outputs. Failed/partial
    // results are never exposed as published buffers.
    void* publishedBuffer(std::size_t index) const noexcept;
    // Diagnostic access only after Ready/Failed; never release these pointers.
    void* retainedBuffer(std::size_t index) const noexcept;
    std::size_t attemptedCount() const noexcept;
    std::size_t preparedCount() const noexcept;

    // This class never releases native wrappers, including partial failures.
    // The integration must keep the bounded diagnostic batch/native ownership
    // until process exit. Neither a GPU retirement boundary nor a reset API is
    // supplied. Factory exceptions/access violations are not recoverable here.
private:
    std::atomic<UploadState> state_{UploadState::Empty};
    std::array<std::vector<std::uint8_t>, MaxUploadBuffers> bytes_;
    std::array<void*, MaxUploadBuffers> retained_{};
    std::size_t count_ = 0, attempted_ = 0;
};
} // namespace chr::render
