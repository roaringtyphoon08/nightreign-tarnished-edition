#include "buffer_upload.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

using namespace chr::render;
namespace {
int checks = 0;
void Check(bool value, const char* expression) {
    ++checks;
    if (!value) { std::fprintf(stderr, "FAIL: %s\n", expression); std::exit(1); }
}
#define CHECK(x) Check((x), #x)
struct Mock {
    ImmutableUploadBatch* batch = nullptr;
    std::vector<std::vector<std::uint8_t>> expected;
    std::size_t calls = 0;
    std::size_t failure = MaxUploadBuffers, nullOutput = MaxUploadBuffers;
    bool tryReentry = false;
    int device = 0, wrappers[MaxUploadBuffers]{};
} mock;

std::uint8_t Factory(void* device, void** output, const BufferDescriptor* descriptor,
        const InitialData* data, void* a5, void* a6, void* a7, void* a8) {
    const auto index = mock.calls++;
    CHECK(index < mock.expected.size());
    CHECK(device == &mock.device);
    CHECK(output != nullptr && *output == nullptr);
    CHECK(a5 == nullptr && a6 == nullptr && a7 == nullptr && a8 == nullptr);
    std::uint8_t expectedDescriptor[24]{};
    const auto size = static_cast<std::uint32_t>(mock.expected[index].size());
    std::memcpy(expectedDescriptor, &size, sizeof(size));
    expectedDescriptor[4] = 1;
    expectedDescriptor[6] = 1;
    CHECK(std::memcmp(descriptor, expectedDescriptor, sizeof(expectedDescriptor)) == 0);
    CHECK(data != nullptr && data->reserved == 0);
    CHECK(std::memcmp(data->bytes, mock.expected[index].data(), size) == 0);
    CHECK(mock.batch->state() == UploadState::Executing);
    CHECK(mock.batch->publishedBuffer(0) == nullptr);
    CHECK(mock.batch->publishedBuffer(index) == nullptr);
    CHECK(mock.batch->retainedBuffer(0) == nullptr);
    if (mock.tryReentry) {
        CHECK(mock.batch->executePendingBatch(device, &Factory) == UploadResult::NotPending);
    }
    *output = index == mock.nullOutput ? nullptr : &mock.wrappers[index];
    return index == mock.failure ? 9 : 0;
}
void Reset(ImmutableUploadBatch& batch, std::vector<std::vector<std::uint8_t>> expected) {
    mock = Mock{};
    mock.batch = &batch;
    mock.expected = std::move(expected);
}
void TwoBuffers() {
    ImmutableUploadBatch batch;
    CHECK(batch.state() == UploadState::Empty);
    CHECK(batch.executePendingBatch(nullptr, &Factory) == UploadResult::NotPending);
    std::uint8_t first[]{1, 2, 3, 4}, second[]{8, 9, 10};
    const UploadRequest requests[]{{first, sizeof(first)}, {second, sizeof(second)}};
    Reset(batch, {{1, 2, 3, 4}, {8, 9, 10}});
    CHECK(batch.prepare(requests, 2));
    first[0] = 200; second[0] = 201; // Upload uses the prepared owned snapshot.
    mock.tryReentry = true;
    CHECK(batch.preparedCount() == 2);
    CHECK(batch.publishedBuffer(0) == nullptr);
    CHECK(!batch.prepare(requests, 2));
    CHECK(batch.executePendingBatch(&mock.device, &Factory) == UploadResult::Published);
    CHECK(mock.calls == 2 && batch.attemptedCount() == 2);
    CHECK(batch.state() == UploadState::Ready);
    CHECK(batch.publishedBuffer(0) == &mock.wrappers[0]);
    CHECK(batch.publishedBuffer(1) == &mock.wrappers[1]);
    CHECK(batch.publishedBuffer(2) == nullptr);
    CHECK(batch.retainedBuffer(0) == &mock.wrappers[0]);
    CHECK(batch.executePendingBatch(&mock.device, &Factory) == UploadResult::NotPending);
    CHECK(mock.calls == 2);
}
void Failure(bool nullOutput, bool nonzeroStatus) {
    ImmutableUploadBatch batch;
    std::uint8_t bytes[]{3};
    const UploadRequest requests[]{{bytes, 1}, {bytes, 1}, {bytes, 1}};
    Reset(batch, {{3}, {3}, {3}});
    mock.failure = nonzeroStatus ? 1 : MaxUploadBuffers;
    mock.nullOutput = nullOutput ? 1 : MaxUploadBuffers;
    CHECK(batch.prepare(requests, 3));
    CHECK(batch.executePendingBatch(&mock.device, &Factory) == UploadResult::Failed);
    CHECK(batch.state() == UploadState::Failed);
    CHECK(mock.calls == 2 && batch.attemptedCount() == 2);
    CHECK(batch.retainedBuffer(0) == &mock.wrappers[0]);
    CHECK(batch.retainedBuffer(1) == (nullOutput ? nullptr : &mock.wrappers[1]));
    CHECK(batch.retainedBuffer(2) == nullptr);
    CHECK(batch.publishedBuffer(0) == nullptr && batch.publishedBuffer(1) == nullptr);
    CHECK(!batch.prepare(requests, 3));
    CHECK(batch.executePendingBatch(&mock.device, &Factory) == UploadResult::NotPending);
    CHECK(mock.calls == 2);
}
void Rejected(const UploadRequest* requests, std::size_t count) {
    ImmutableUploadBatch batch;
    CHECK(!batch.prepare(requests, count));
    CHECK(batch.state() == UploadState::Rejected);
    CHECK(batch.preparedCount() == 0);
    CHECK(batch.executePendingBatch(nullptr, &Factory) == UploadResult::NotPending);
    CHECK(batch.attemptedCount() == 0 && batch.retainedBuffer(0) == nullptr);
}
void Bounds() {
    std::uint8_t byte = 5;
    UploadRequest request{&byte, 1};
    Rejected(nullptr, 1);
    Rejected(&request, 0);
    Rejected(&request, 65); // Must reject before reading past this single entry.
    request = {nullptr, 1}; Rejected(&request, 1);
    request = {&byte, 0}; Rejected(&request, 1);
    request = {&byte, MaxUploadBytes + 1}; Rejected(&request, 1);
    request = {&byte, std::numeric_limits<std::size_t>::max()}; Rejected(&request, 1);
    const UploadRequest tooManyBytes[]{{&byte, MaxUploadBytes}, {&byte, 1}};
    Rejected(tooManyBytes, 2); // Validate aggregate before copying any source.
    {
        ImmutableUploadBatch batch;
        std::vector<std::uint8_t> bytes(MaxUploadBytes, 7);
        request = {bytes.data(), bytes.size()};
        Reset(batch, {bytes});
        CHECK(batch.prepare(&request, 1));
        CHECK(batch.executePendingBatch(&mock.device, &Factory) == UploadResult::Published);
    }
    {
        ImmutableUploadBatch batch;
        UploadRequest requests[MaxUploadBuffers];
        for (auto& item : requests) item = {&byte, 1};
        Reset(batch, std::vector<std::vector<std::uint8_t>>(MaxUploadBuffers, {5}));
        CHECK(batch.prepare(requests, MaxUploadBuffers));
        CHECK(batch.executePendingBatch(&mock.device, &Factory) == UploadResult::Published);
        CHECK(mock.calls == MaxUploadBuffers);
    }
    {
        ImmutableUploadBatch batch;
        request = {&byte, 1};
        CHECK(batch.prepare(&request, 1));
        CHECK(batch.executePendingBatch(nullptr, nullptr) == UploadResult::Failed);
        CHECK(batch.attemptedCount() == 0);
        CHECK(batch.executePendingBatch(nullptr, &Factory) == UploadResult::NotPending);
    }
}
} // namespace
int main() {
    TwoBuffers();
    Failure(false, true); // Failure still returned a wrapper: retain it.
    Failure(true, false); // Status success with null output is also failure.
    Failure(true, true);
    Bounds();
    std::printf("Immutable upload harness: %d checks passed (mock factory only).\n", checks);
}
