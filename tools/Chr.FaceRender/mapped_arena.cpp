#include "mapped_arena.h"
#include <cstring>
#include <intrin.h>
#include <limits>

namespace chr::render {
namespace {
bool ReadWrapper(void* wrapper, ID3D12Resource*& resource, std::uint32_t& bytes) noexcept {
    __try {
        std::memcpy(&resource, static_cast<const char*>(wrapper) + 0x20, sizeof(resource));
        std::memcpy(&bytes, static_cast<const char*>(wrapper) + 0x28, sizeof(bytes));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool CopyFresh(void* destination, const void* source, std::uint32_t bytes) noexcept {
    __try { std::memcpy(destination, source, bytes); _mm_sfence(); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool Terminal(ArenaState state) noexcept {
    return state == ArenaState::Ready || state == ArenaState::Failed || state == ArenaState::Rejected;
}
}
bool MappedUploadArena::prepare(std::uint32_t capacity) noexcept {
    auto expected = ArenaState::Empty;
    if (!state_.compare_exchange_strong(expected, ArenaState::Executing, std::memory_order_acq_rel)) return false;
    if (!capacity || capacity > MaxMappedArenaBytes || (capacity & 255)) {
        failure_.store(ArenaFailure::Capacity, std::memory_order_relaxed);
        state_.store(ArenaState::Rejected, std::memory_order_release);
        return false;
    }
    capacity_ = capacity;
    state_.store(ArenaState::Pending, std::memory_order_release);
    return true;
}
bool MappedUploadArena::fail(ArenaFailure reason) noexcept {
    failure_.store(reason, std::memory_order_relaxed);
    state_.store(ArenaState::Failed, std::memory_order_release);
    return false;
}
ArenaExecution MappedUploadArena::executePending(void* deviceLike, BufferFactory factory) {
    auto expected = ArenaState::Pending;
    if (!state_.compare_exchange_strong(expected, ArenaState::Executing, std::memory_order_acq_rel)) return ArenaExecution::NotPending;
    if (!factory) { fail(ArenaFailure::FactoryMissing); return ArenaExecution::Failed; }
    BufferDescriptor descriptor{};
    descriptor.byteCount = capacity_;
    descriptor.mode = 3;
    descriptor.cpuFlags = 1;
    ++calls_;
    nativeStatus_ = factory(deviceLike, &wrapper_, &descriptor, nullptr, nullptr, nullptr, nullptr, nullptr);
    if (nativeStatus_) { fail(ArenaFailure::FactoryStatus); return ArenaExecution::Failed; }
    if (!wrapper_) { fail(ArenaFailure::WrapperMissing); return ArenaExecution::Failed; }
    if (!ReadWrapper(wrapper_, resource_, wrapperBytes_)) { fail(ArenaFailure::WrapperRead); return ArenaExecution::Failed; }
    if (wrapperBytes_ != capacity_) { fail(ArenaFailure::WrapperSize); return ArenaExecution::Failed; }
    if (!resource_) { fail(ArenaFailure::ResourceMissing); return ArenaExecution::Failed; }
    const D3D12_RESOURCE_DESC actual = resource_->GetDesc();
    resourceDesc_ = actual;
    width_ = actual.Width;
    // The pinned native conversion at RVA2121F97 emits exactly DENY_SHADER_RESOURCE;
    // live026 returned that buffer successfully. Permit only NONE or that one
    // observed flag for this allocation/Map gate, never arbitrary combinations.
    // Ready proves mapping, not portable vertex-binding support for flag8.
    const bool knownFlags = actual.Flags == D3D12_RESOURCE_FLAG_NONE ||
        actual.Flags == D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE;
    const bool descriptionValid = !(actual.Dimension != D3D12_RESOURCE_DIMENSION_BUFFER ||
        (actual.Alignment != 0 && actual.Alignment != D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT) ||
        actual.Width != capacity_ || actual.Height != 1 || actual.DepthOrArraySize != 1 ||
        actual.MipLevels != 1 || actual.Format != DXGI_FORMAT_UNKNOWN ||
        actual.SampleDesc.Count != 1 || actual.SampleDesc.Quality != 0 ||
        actual.Layout != D3D12_TEXTURE_LAYOUT_ROW_MAJOR || !knownFlags);
    // Capture heap evidence even if the resource-description gate fails. Map
    // remains strictly after both validation gates; no failed shape is mapped.
    D3D12_HEAP_PROPERTIES heap{};
    D3D12_HEAP_FLAGS heapFlags = D3D12_HEAP_FLAG_NONE;
    heapResult_ = resource_->GetHeapProperties(&heap, &heapFlags);
    heapProperties_ = heap;
    heapFlags_ = heapFlags;
    heapType_ = static_cast<std::uint32_t>(heap.Type);
    if (!descriptionValid) { fail(ArenaFailure::ResourceDescription); return ArenaExecution::Failed; }
    if (FAILED(heapResult_)) { fail(ArenaFailure::HeapQuery); return ArenaExecution::Failed; }
    // SDK: zero masks are equivalent to one on single-GPU adapters. The
    // inspected native creation path actually supplies zero for both masks.
    const auto creationNode = heap.CreationNodeMask ? heap.CreationNodeMask : 1u;
    const auto visibleNodes = heap.VisibleNodeMask ? heap.VisibleNodeMask : 1u;
    // CreateCommittedResource may report the implicit heap's resource-type
    // restriction. SDK ALLOW_ONLY_BUFFERS = DENY_RT_DS_TEXTURES |
    // DENY_NON_RT_DS_TEXTURES (0xC0); live027 returned exactly this value.
    const bool knownHeapFlags = heapFlags == D3D12_HEAP_FLAG_NONE ||
        heapFlags == D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS;
    if (heap.Type != D3D12_HEAP_TYPE_UPLOAD || heap.CPUPageProperty != D3D12_CPU_PAGE_PROPERTY_UNKNOWN ||
        heap.MemoryPoolPreference != D3D12_MEMORY_POOL_UNKNOWN || !knownHeapFlags ||
        (creationNode & (creationNode - 1)) || (creationNode & ~visibleNodes)) {
        fail(ArenaFailure::HeapDescription); return ArenaExecution::Failed;
    }
    address_ = resource_->GetGPUVirtualAddress();
    if (!address_ || (address_ & 255) || address_ > (std::numeric_limits<std::uint64_t>::max)() - capacity_) {
        fail(ArenaFailure::GpuAddress); return ArenaExecution::Failed;
    }
    const D3D12_RANGE noCpuRead{0, 0};
    ++maps_;
    mapResult_ = resource_->Map(0, &noCpuRead, &mapping_);
    if (FAILED(mapResult_)) { fail(ArenaFailure::MapCall); return ArenaExecution::Failed; }
    const auto pointer = reinterpret_cast<std::uintptr_t>(mapping_);
    if (!pointer || pointer > (std::numeric_limits<std::uintptr_t>::max)() - capacity_) {
        fail(ArenaFailure::MapPointer); return ArenaExecution::Failed;
    }
    state_.store(ArenaState::Ready, std::memory_order_release);
    return ArenaExecution::Ready;
}
void* MappedUploadArena::publishedBuffer() const noexcept { return state() == ArenaState::Ready ? wrapper_ : nullptr; }
void* MappedUploadArena::retainedBuffer() const noexcept { return Terminal(state()) ? wrapper_ : nullptr; }
ID3D12Resource* MappedUploadArena::retainedResource() const noexcept { return Terminal(state()) ? resource_ : nullptr; }
void* MappedUploadArena::retainedMapping() const noexcept { return Terminal(state()) ? mapping_ : nullptr; }
ArenaDiagnostics MappedUploadArena::diagnostics() const noexcept {
    ArenaDiagnostics result{};
    result.state = state();
    // Never race initializer writes. Pending configuration is deliberately not
    // exposed here; the caller already supplied its requested capacity.
    if (!Terminal(result.state)) return result;
    result.failure = failure_.load(std::memory_order_acquire);
    result.requestedBytes = capacity_; result.wrapperBytes = wrapperBytes_;
    result.factoryCalls = calls_; result.mapCalls = maps_; result.nativeStatus = nativeStatus_;
    result.heapResult = heapResult_; result.mapResult = mapResult_; result.resourceWidth = width_;
    result.gpuAddress = address_; result.heapType = heapType_;
    result.usedBytes = used_.load(std::memory_order_acquire);
    result.appendedSlices = slices_.load(std::memory_order_acquire);
    result.resourceDesc = resourceDesc_; result.heapProperties = heapProperties_; result.heapFlags = heapFlags_;
    return result;
}
bool MappedUploadArena::append(const void* source, std::uint32_t bytes, ArenaSlice& output) noexcept {
    output = {};
    if (state() != ArenaState::Ready || !source || !bytes || writing_.test_and_set(std::memory_order_acquire)) return false;
    bool success = false;
    const auto used = used_.load(std::memory_order_relaxed);
    const auto start = (used + 15u) & ~15u; // used <=512MiB, so no arithmetic overflow.
    if (state() == ArenaState::Ready && start <= capacity_ && bytes <= capacity_ - start) {
        const auto begin = reinterpret_cast<std::uintptr_t>(mapping_);
        const auto input = reinterpret_cast<std::uintptr_t>(source);
        // Avoid memcpy overlap and any CPU read from the mapped WC allocation.
        const bool sourceRange = input <= (std::numeric_limits<std::uintptr_t>::max)() - bytes;
        if (sourceRange && (input + bytes <= begin || input >= begin + capacity_)) {
            if (CopyFresh(static_cast<char*>(mapping_) + start, source, bytes)) {
                output = {wrapper_, start, bytes};
                slices_.fetch_add(1, std::memory_order_relaxed);
                used_.store(start + bytes, std::memory_order_release);
                success = true;
            } else fail(ArenaFailure::CopyFault);
        }
    }
    writing_.clear(std::memory_order_release);
    return success;
}
} // namespace chr::render
