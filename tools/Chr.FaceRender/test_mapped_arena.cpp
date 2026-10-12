#include "mapped_arena.h"
#include "immutable_geometry_cache.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <thread>
#include <vector>

using namespace chr::render;
namespace {
std::atomic<unsigned> checks{0};
void Check(bool value, const char* text) {
    ++checks;
    if (!value) { std::fprintf(stderr, "FAIL: %s\n", text); std::exit(1); }
}
#define CHECK(x) Check((x), #x)
// Actual SDK interface subclass: compiler checks every production COM call's
// ABI, including the structure-valued GetDesc return. No hand-built vtables.
struct Resource final : ID3D12Resource {
    D3D12_RESOURCE_DESC description{};
    D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_UPLOAD, D3D12_CPU_PAGE_PROPERTY_UNKNOWN,
        D3D12_MEMORY_POOL_UNKNOWN, 1, 1};
    D3D12_HEAP_FLAGS flags = D3D12_HEAP_FLAG_NONE;
    HRESULT heapResult = S_OK, mapResult = S_OK;
    D3D12_GPU_VIRTUAL_ADDRESS address = 0x100000;
    std::vector<unsigned char> memory;
    void* mapped = nullptr;
    unsigned descCalls = 0, heapCalls = 0, addressCalls = 0, maps = 0;
    MappedUploadArena* arena = nullptr;
    static unsigned unexpected;
    explicit Resource(unsigned capacity = 1024) : memory(capacity, 0xa5) {
        description.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        description.Width = capacity; description.Height = 1;
        description.DepthOrArraySize = 1; description.MipLevels = 1;
        description.SampleDesc.Count = 1; description.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        mapped = memory.data();
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void**) override { ++unexpected; return E_NOTIMPL; }
    ULONG STDMETHODCALLTYPE AddRef() override { ++unexpected; return 1; }
    ULONG STDMETHODCALLTYPE Release() override { ++unexpected; return 1; }
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID, UINT*, void*) override { ++unexpected; return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID, UINT, const void*) override { ++unexpected; return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID, const IUnknown*) override { ++unexpected; return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetName(LPCWSTR) override { ++unexpected; return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetDevice(REFIID, void**) override { ++unexpected; return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Map(UINT subresource, const D3D12_RANGE* range, void** output) override {
        CHECK(arena && arena->state() == ArenaState::Executing);
        CHECK(!arena->publishedBuffer() && !arena->retainedMapping());
        ++maps; CHECK(subresource == 0); CHECK(range && range->Begin == 0 && range->End == 0);
        CHECK(output && !*output); *output = mapped; return mapResult;
    }
    void STDMETHODCALLTYPE Unmap(UINT, const D3D12_RANGE*) override { ++unexpected; }
    D3D12_RESOURCE_DESC STDMETHODCALLTYPE GetDesc() override { ++descCalls; return description; }
    D3D12_GPU_VIRTUAL_ADDRESS STDMETHODCALLTYPE GetGPUVirtualAddress() override { ++addressCalls; return address; }
    HRESULT STDMETHODCALLTYPE WriteToSubresource(UINT, const D3D12_BOX*, const void*, UINT, UINT) override { ++unexpected; return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE ReadFromSubresource(void*, UINT, UINT, UINT, const D3D12_BOX*) override { ++unexpected; return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetHeapProperties(D3D12_HEAP_PROPERTIES* output, D3D12_HEAP_FLAGS* outFlags) override {
        ++heapCalls; CHECK(output && outFlags); *output = heap; *outFlags = flags; return heapResult;
    }
};
unsigned Resource::unexpected = 0;
struct Wrapper {
    unsigned char prefix[0x20]{};
    ID3D12Resource* resource = nullptr;
    std::uint32_t size = 0, tail = 0;
};
static_assert(offsetof(Wrapper, resource) == 0x20 && offsetof(Wrapper, size) == 0x28);
struct Fixture {
    MappedUploadArena arena;
    Resource resource;
    Wrapper wrapper;
    unsigned capacity, calls = 0;
    std::uint8_t result = 0;
    void* output;
    bool reentry = true;
    explicit Fixture(unsigned size = 1024) : resource(size), capacity(size), output(&wrapper) {
        wrapper.resource = &resource; wrapper.size = size;
        resource.arena = &arena;
        CHECK(arena.prepare(size));
    }
} *current = nullptr;
std::uint8_t Factory(void* device, void** output, const BufferDescriptor* descriptor,
        const InitialData* initial, void* a5, void* a6, void* a7, void* a8) {
    Fixture& f = *current; ++f.calls;
    CHECK(device == &f); CHECK(output && !*output); CHECK(initial == nullptr);
    CHECK(!a5 && !a6 && !a7 && !a8);
    std::array<unsigned char, 24> expected{};
    std::memcpy(expected.data(), &f.capacity, 4); expected[4] = 3; expected[8] = 1;
    CHECK(std::memcmp(descriptor, expected.data(), expected.size()) == 0);
    CHECK(f.arena.state() == ArenaState::Executing); CHECK(!f.arena.publishedBuffer());
    CHECK(!f.arena.retainedBuffer()); CHECK(f.arena.diagnostics().factoryCalls == 0);
    if (f.reentry) CHECK(f.arena.executePending(device, &Factory) == ArenaExecution::NotPending);
    *output = f.output; return f.result;
}
ArenaExecution Execute(Fixture& f) { current = &f; return f.arena.executePending(&f, &Factory); }
void ExpectFailure(Fixture& f, ArenaFailure failure) {
    CHECK(Execute(f) == ArenaExecution::Failed);
    CHECK(f.arena.state() == ArenaState::Failed);
    CHECK(f.arena.diagnostics().failure == failure);
    CHECK(f.arena.retainedBuffer() == f.output);
    CHECK(!f.arena.publishedBuffer());
    CHECK(f.arena.executePending(&f, &Factory) == ArenaExecution::NotPending);
    CHECK(!f.arena.prepare(1024)); CHECK(f.calls == 1);
}
void TestPrepareAndFailures() {
    for (unsigned size : {0u, 1u, 255u, 257u, MaxMappedArenaBytes + 256u, UINT32_MAX}) {
        MappedUploadArena arena;
        CHECK(!arena.prepare(size)); CHECK(arena.state() == ArenaState::Rejected);
        CHECK(arena.diagnostics().failure == ArenaFailure::Capacity);
        CHECK(arena.executePending(nullptr, nullptr) == ArenaExecution::NotPending);
        CHECK(!arena.prepare(256));
    }
    MappedUploadArena maximum;
    CHECK(maximum.prepare(MaxMappedArenaBytes)); // prepare allocates no buffer.
    CHECK(maximum.executePending(nullptr, nullptr) == ArenaExecution::Failed);
    CHECK(maximum.diagnostics().failure == ArenaFailure::FactoryMissing);
    CHECK(maximum.diagnostics().factoryCalls == 0);
    { Fixture f; f.result = 9; ExpectFailure(f, ArenaFailure::FactoryStatus); CHECK(f.resource.descCalls == 0); }
    { Fixture f; f.output = nullptr; ExpectFailure(f, ArenaFailure::WrapperMissing); }
    { Fixture f; f.output = reinterpret_cast<void*>(1); ExpectFailure(f, ArenaFailure::WrapperRead); }
    { Fixture f; f.wrapper.size = 1000; ExpectFailure(f, ArenaFailure::WrapperSize); CHECK(f.resource.descCalls == 0); }
    { Fixture f; f.wrapper.resource = nullptr; ExpectFailure(f, ArenaFailure::ResourceMissing); }
    { Fixture f; f.resource.heapResult = E_FAIL; ExpectFailure(f, ArenaFailure::HeapQuery); CHECK(f.resource.maps == 0); }
    { Fixture f; f.resource.mapResult = E_FAIL; ExpectFailure(f, ArenaFailure::MapCall);
      CHECK(f.arena.retainedMapping() == f.resource.mapped); CHECK(f.resource.maps == 1); }
    { Fixture f; f.resource.mapped = nullptr; ExpectFailure(f, ArenaFailure::MapPointer); }
    { Fixture f; f.resource.mapped = reinterpret_cast<void*>(UINTPTR_MAX - 2); ExpectFailure(f, ArenaFailure::MapPointer); }
}
void TestDescriptions() {
    for (unsigned field = 0; field < 11; ++field) {
        Fixture f;
        auto& d = f.resource.description;
        switch (field) {
        case 0: d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE1D; break;
        case 1: d.Alignment = 4096; break;
        case 2: d.Width = 512; break;
        case 3: d.Height = 2; break;
        case 4: d.DepthOrArraySize = 2; break;
        case 5: d.MipLevels = 2; break;
        case 6: d.Format = DXGI_FORMAT_R32_FLOAT; break;
        case 7: d.SampleDesc.Count = 2; break;
        case 8: d.SampleDesc.Quality = 1; break;
        case 9: d.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN; break;
        case 10: d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS; break;
        }
        ExpectFailure(f, ArenaFailure::ResourceDescription); CHECK(f.resource.heapCalls == 1);
        CHECK(f.resource.maps == 0 && f.resource.addressCalls == 0);
        const auto recorded = f.arena.diagnostics().resourceDesc;
        CHECK(recorded.Dimension == d.Dimension && recorded.Alignment == d.Alignment && recorded.Width == d.Width);
        CHECK(recorded.Height == d.Height && recorded.DepthOrArraySize == d.DepthOrArraySize && recorded.MipLevels == d.MipLevels);
        CHECK(recorded.Format == d.Format && recorded.Layout == d.Layout && recorded.Flags == d.Flags);
        CHECK(recorded.SampleDesc.Count == d.SampleDesc.Count && recorded.SampleDesc.Quality == d.SampleDesc.Quality);
    }
    for (unsigned field = 0; field < 7; ++field) {
        Fixture f;
        switch (field) {
        case 0: f.resource.heap.Type = D3D12_HEAP_TYPE_DEFAULT; break;
        case 1: f.resource.heap.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_WRITE_BACK; break;
        case 2: f.resource.heap.MemoryPoolPreference = D3D12_MEMORY_POOL_L0; break;
        case 3: f.resource.flags = D3D12_HEAP_FLAG_SHARED; break;
        case 4: f.resource.heap.CreationNodeMask = 3; f.resource.heap.VisibleNodeMask = 3; break;
        case 5: f.resource.heap.CreationNodeMask = 2; f.resource.heap.VisibleNodeMask = 0; break;
        case 6: f.resource.heap.CreationNodeMask = 2; break;
        }
        ExpectFailure(f, ArenaFailure::HeapDescription); CHECK(f.resource.addressCalls == 0);
        const auto recorded = f.arena.diagnostics();
        CHECK(recorded.heapFlags == f.resource.flags && recorded.heapProperties.Type == f.resource.heap.Type);
        CHECK(recorded.heapProperties.CPUPageProperty == f.resource.heap.CPUPageProperty);
        CHECK(recorded.heapProperties.MemoryPoolPreference == f.resource.heap.MemoryPoolPreference);
        CHECK(recorded.heapProperties.CreationNodeMask == f.resource.heap.CreationNodeMask &&
            recorded.heapProperties.VisibleNodeMask == f.resource.heap.VisibleNodeMask);
    }
    for (auto address : {0ull, 1ull, UINT64_MAX - 255}) {
        Fixture f; f.resource.address = address; ExpectFailure(f, ArenaFailure::GpuAddress); CHECK(f.resource.maps == 0);
    }
}
void TestCapturedFlagsAndHeapDiagnostics() {
    // Exact live026 resource description. Heap2 is a mock expectation here:
    // live026 stopped before GetHeapProperties and did not establish it.
    Fixture captured(8u * 1024u * 1024u);
    captured.resource.description.Alignment = 65536;
    captured.resource.description.Flags = D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE;
    captured.resource.heap.CreationNodeMask = 0; captured.resource.heap.VisibleNodeMask = 0;
    CHECK(Execute(captured) == ArenaExecution::Ready);
    CHECK(captured.arena.diagnostics().resourceDesc.Flags == D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE);
    CHECK(captured.resource.maps == 1 && captured.arena.diagnostics().usedBytes == 0);
    for (unsigned bit = 0; bit < 32; ++bit) {
        if (bit == 3) continue;
        for (const unsigned extra : {0u, 8u}) {
            Fixture invalid;
            invalid.resource.description.Flags = static_cast<D3D12_RESOURCE_FLAGS>((1u << bit) | extra);
            invalid.resource.heap.Type = D3D12_HEAP_TYPE_READBACK;
            invalid.resource.heap.VisibleNodeMask = 3;
            ExpectFailure(invalid, ArenaFailure::ResourceDescription);
            const auto d = invalid.arena.diagnostics();
            CHECK(invalid.resource.heapCalls == 1 && invalid.resource.maps == 0);
            CHECK(d.heapResult == S_OK && d.heapType == D3D12_HEAP_TYPE_READBACK);
            CHECK(d.heapProperties.VisibleNodeMask == 3);
        }
    }
    { Fixture f; f.resource.description.Width = 0; f.resource.heapResult = E_FAIL;
      ExpectFailure(f, ArenaFailure::ResourceDescription);
      CHECK(f.arena.diagnostics().heapResult == E_FAIL && f.resource.maps == 0); }
    { Fixture f; f.resource.description.Flags = D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE;
      f.resource.heap.Type = D3D12_HEAP_TYPE_DEFAULT;
      ExpectFailure(f, ArenaFailure::HeapDescription); CHECK(f.resource.maps == 0); }
}
void TestCapturedImplicitBufferHeap() {
    // Exact027 size/shape/flags/properties; Map behavior remains mocked.
    Fixture captured(MaxMappedArenaBytes);
    captured.resource.description.Alignment = 65536;
    captured.resource.description.Flags = D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE;
    captured.resource.flags = D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS;
    CHECK(Execute(captured) == ArenaExecution::Ready);
    const auto actual = captured.arena.diagnostics();
    CHECK(actual.requestedBytes == MaxMappedArenaBytes && actual.resourceWidth == MaxMappedArenaBytes);
    CHECK(actual.heapFlags == D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS && actual.heapType == 2);
    CHECK(actual.heapProperties.CreationNodeMask == 1 && actual.heapProperties.VisibleNodeMask == 1);
    CHECK(captured.resource.maps == 1);
    for (unsigned bit = 0; bit < 32; ++bit) {
        for (const unsigned extra : {0u, 0xc0u}) {
            const unsigned bits = (1u << bit) | extra;
            if (bits == 0xc0) continue; // The exact approved combination only.
            Fixture invalid;
            invalid.resource.flags = static_cast<D3D12_HEAP_FLAGS>(bits);
            ExpectFailure(invalid, ArenaFailure::HeapDescription);
            CHECK(invalid.resource.maps == 0);
            CHECK(static_cast<unsigned>(invalid.arena.diagnostics().heapFlags) == bits);
        }
    }
    for (const auto onlyTextures : {D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES,
            D3D12_HEAP_FLAG_ALLOW_ONLY_RT_DS_TEXTURES}) {
        Fixture invalid; invalid.resource.flags = onlyTextures;
        ExpectFailure(invalid, ArenaFailure::HeapDescription); CHECK(invalid.resource.maps == 0);
    }
}
void TestSuccessAndAppend() {
    Fixture f(256);
    f.resource.heap.CreationNodeMask = 0; f.resource.heap.VisibleNodeMask = 0;
    f.resource.description.Alignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
    CHECK(Execute(f) == ArenaExecution::Ready);
    CHECK(f.arena.publishedBuffer() == &f.wrapper); CHECK(f.arena.retainedResource() == &f.resource);
    CHECK(f.arena.retainedMapping() == f.resource.memory.data());
    auto diag = f.arena.diagnostics();
    CHECK(diag.requestedBytes == 256 && diag.wrapperBytes == 256 && diag.resourceWidth == 256);
    CHECK(diag.factoryCalls == 1 && diag.mapCalls == 1 && diag.nativeStatus == 0);
    CHECK(diag.heapType == D3D12_HEAP_TYPE_UPLOAD && diag.heapResult == S_OK && diag.mapResult == S_OK);
    CHECK(diag.resourceDesc.Alignment == 65536 && diag.heapProperties.CreationNodeMask == 0 && diag.heapProperties.VisibleNodeMask == 0);
    CHECK(Execute(f) == ArenaExecution::NotPending); CHECK(f.calls == 1);
    const unsigned char a[]{1, 2, 3}, b[]{4, 5, 6, 7, 8};
    ArenaSlice first, second, rejected{&f, 99, 99};
    CHECK(f.arena.append(a, sizeof(a), first)); CHECK(first.wrapper == &f.wrapper && first.byteOffset == 0 && first.byteCount == 3);
    CHECK(f.arena.append(b, sizeof(b), second)); CHECK(second.byteOffset == 16 && second.byteCount == 5);
    CHECK(std::memcmp(f.resource.memory.data(), a, sizeof(a)) == 0);
    CHECK(std::memcmp(f.resource.memory.data() + 16, b, sizeof(b)) == 0);
    for (unsigned i = 3; i < 16; ++i) CHECK(f.resource.memory[i] == 0xa5);
    CHECK(!f.arena.append(nullptr, 10, rejected)); CHECK(!rejected.wrapper);
    CHECK(!f.arena.append(a, 0, rejected));
    CHECK(!f.arena.append(f.resource.memory.data(), 1, rejected));
    CHECK(!f.arena.append(reinterpret_cast<void*>(UINTPTR_MAX - 1), 3, rejected));
    CHECK(f.arena.diagnostics().usedBytes == 21 && f.arena.diagnostics().appendedSlices == 2);
    const std::array<unsigned char, 224> last{};
    CHECK(f.arena.append(last.data(), static_cast<unsigned>(last.size()), rejected)); CHECK(rejected.byteOffset == 32);
    CHECK(f.arena.diagnostics().usedBytes == 256);
    CHECK(!f.arena.append(a, 1, rejected)); CHECK(!rejected.wrapper);
    CHECK(f.arena.state() == ArenaState::Ready); // Exhaustion is not a resource failure.
    CHECK(std::memcmp(f.resource.memory.data(), a, sizeof(a)) == 0); // No old slice reuse.
}
void TestImmutableCache() {
    Fixture f(256); CHECK(Execute(f)==ArenaExecution::Ready);
    ImmutableGeometryCache cache(256);
    auto append=[&](const void* data,uint32_t bytes,ArenaSlice& out){return f.arena.append(data,bytes,out);};
    std::array<uint8_t,128> first{},second{};first.fill(13);second.fill(29);
    ArenaSlice a{},b{},repeat{};
    CHECK(cache.Upload(first.data(),128,a,append));CHECK(cache.Upload(second.data(),128,b,append));
    CHECK(f.arena.diagnostics().usedBytes==256);
    // Reopened previews can safely reuse bytes even after the arena is full.
    for(unsigned i=0;i<20000;++i) {
        auto& bytes=(i%2)?first:second;const auto& expected=(i%2)?a:b;
        CHECK(cache.Upload(bytes.data(),128,repeat,append));
        CHECK(repeat.wrapper==expected.wrapper&&repeat.byteOffset==expected.byteOffset);
    }
    CHECK(cache.hits()==20000&&cache.retainedBytes()==256);
    first[17]++;CHECK(!cache.Upload(first.data(),128,repeat,append));CHECK(!repeat.wrapper);
    CHECK(f.resource.memory[17]==13&&f.resource.memory[128+17]==29);
    CHECK(f.arena.diagnostics().appendedSlices==2);
    // CPU-cache eviction never releases or overwrites a GPU allocation.
    Fixture g(1024);CHECK(Execute(g)==ArenaExecution::Ready);ImmutableGeometryCache tiny(128);
    auto other=[&](const void* data,uint32_t bytes,ArenaSlice& out){return g.arena.append(data,bytes,out);};
    CHECK(tiny.Upload(first.data(),128,a,other));CHECK(tiny.Upload(second.data(),128,b,other));
    CHECK(tiny.Upload(first.data(),128,repeat,other));CHECK(repeat.byteOffset==256);
    CHECK(tiny.retainedBytes()==128&&tiny.hits()==0);
    CHECK(!memcmp(g.resource.memory.data(),first.data(),128));
}
void TestCopyFailure() {
    Fixture f;
    CHECK(Execute(f) == ArenaExecution::Ready);
    ArenaSlice result;
    CHECK(!f.arena.append(reinterpret_cast<void*>(1), 16, result));
    CHECK(!result.wrapper); CHECK(f.arena.state() == ArenaState::Failed);
    CHECK(f.arena.diagnostics().failure == ArenaFailure::CopyFault);
    CHECK(f.arena.diagnostics().usedBytes == 0);
    CHECK(f.arena.retainedMapping() == f.resource.memory.data());
    unsigned value = 1;
    CHECK(!f.arena.append(&value, sizeof(value), result));
}
void TestConcurrentFreshSlices() {
    Fixture f(4096);
    CHECK(Execute(f) == ArenaExecution::Ready);
    std::array<ArenaSlice, 64> slices{};
    std::array<std::thread, 4> threads;
    for (unsigned t = 0; t < threads.size(); ++t) threads[t] = std::thread([&, t] {
        for (unsigned i = t * 16; i < (t + 1) * 16; ++i) {
            std::array<unsigned char, 16> value{}; value.fill(static_cast<unsigned char>(i));
            unsigned attempts = 0;
            while (!f.arena.append(value.data(), static_cast<unsigned>(value.size()), slices[i])) {
                CHECK(++attempts < 100000); std::this_thread::yield();
            }
        }
    });
    for (auto& thread : threads) thread.join();
    std::array<bool, 64> occupied{};
    for (unsigned i = 0; i < slices.size(); ++i) {
        const auto& s = slices[i];
        CHECK(s.wrapper == &f.wrapper && s.byteCount == 16 && !(s.byteOffset & 15));
        CHECK(s.byteOffset / 16 < occupied.size()); CHECK(!occupied[s.byteOffset / 16]); occupied[s.byteOffset / 16] = true;
        for (unsigned j = 0; j < 16; ++j) CHECK(f.resource.memory[s.byteOffset + j] == i);
    }
    CHECK(f.arena.diagnostics().usedBytes == 1024 && f.arena.diagnostics().appendedSlices == 64);
}
}
int main() {
    TestPrepareAndFailures(); TestDescriptions(); TestCapturedFlagsAndHeapDiagnostics(); TestCapturedImplicitBufferHeap();
    TestSuccessAndAppend(); TestImmutableCache(); TestCopyFailure(); TestConcurrentFreshSlices();
    CHECK(Resource::unexpected == 0); // Includes AddRef/Release/Unmap after arena destruction.
    std::printf("Mapped upload arena: %u checks passed; no game/GPU calls.\n", checks.load());
}
