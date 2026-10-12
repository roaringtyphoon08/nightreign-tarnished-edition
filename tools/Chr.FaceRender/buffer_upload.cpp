#include "buffer_upload.h"
#include <cstring>

namespace chr::render {
bool ImmutableUploadBatch::prepare(const UploadRequest* requests, std::size_t count) noexcept {
    auto expected = UploadState::Empty;
    if (!state_.compare_exchange_strong(expected, UploadState::Preparing,
            std::memory_order_acq_rel)) return false;
    if (!requests || !count || count > MaxUploadBuffers) {
        state_.store(UploadState::Rejected, std::memory_order_release);
        return false;
    }
    std::size_t total = 0;
    for (std::size_t i = 0; i < count; ++i) {
        if (!requests[i].bytes || !requests[i].byteCount ||
            requests[i].byteCount > MaxUploadBytes - total) {
            state_.store(UploadState::Rejected, std::memory_order_release);
            return false;
        }
        total += requests[i].byteCount;
    }
    try {
        for (std::size_t i = 0; i < count; ++i) {
            bytes_[i].resize(requests[i].byteCount);
            std::memcpy(bytes_[i].data(), requests[i].bytes, requests[i].byteCount);
        }
    } catch (...) {
        // No native calls have happened. The bounded partial CPU copy remains
        // owned by this rejected batch and is freed normally by its destructor.
        state_.store(UploadState::Rejected, std::memory_order_release);
        return false;
    }
    count_ = count;
    state_.store(UploadState::Pending, std::memory_order_release);
    return true;
}

UploadResult ImmutableUploadBatch::executePendingBatch(void* deviceLike, BufferFactory factory) {
    auto expected = UploadState::Pending;
    if (!state_.compare_exchange_strong(expected, UploadState::Executing,
            std::memory_order_acq_rel)) return UploadResult::NotPending;
    if (!factory) {
        state_.store(UploadState::Failed, std::memory_order_release);
        return UploadResult::Failed;
    }
    for (std::size_t i = 0; i < count_; ++i) {
        BufferDescriptor descriptor{};
        descriptor.byteCount = static_cast<std::uint32_t>(bytes_[i].size());
        descriptor.mode = 1;
        descriptor.bindFlags = 1;
        InitialData data{bytes_[i].data(), 0};
        void* output = nullptr;
        ++attempted_;
        const auto status = factory(deviceLike, &output, &descriptor, &data,
            nullptr, nullptr, nullptr, nullptr);
        // Even an unexpected nonnull output on failure retains ownership. Never
        // discard it, release it on this unverified thread, or publish it.
        retained_[i] = output;
        if (status != 0 || !output) {
            state_.store(UploadState::Failed, std::memory_order_release);
            return UploadResult::Failed;
        }
    }
    state_.store(UploadState::Ready, std::memory_order_release);
    return UploadResult::Published;
}

void* ImmutableUploadBatch::publishedBuffer(std::size_t index) const noexcept {
    return state() == UploadState::Ready && index < count_ ? retained_[index] : nullptr;
}
void* ImmutableUploadBatch::retainedBuffer(std::size_t index) const noexcept {
    const auto current = state();
    return (current == UploadState::Ready || current == UploadState::Failed) &&
        index < attempted_ ? retained_[index] : nullptr;
}
std::size_t ImmutableUploadBatch::attemptedCount() const noexcept {
    const auto current = state();
    return current == UploadState::Ready || current == UploadState::Failed ? attempted_ : 0;
}
std::size_t ImmutableUploadBatch::preparedCount() const noexcept {
    const auto current = state();
    return current == UploadState::Pending || current == UploadState::Executing ||
        current == UploadState::Ready || current == UploadState::Failed ? count_ : 0;
}
} // namespace chr::render
