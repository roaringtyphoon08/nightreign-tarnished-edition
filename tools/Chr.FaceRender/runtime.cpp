// Original startup integration. No reconstructed game implementation.
// The default diagnostic requires explicit registration and disable before exit.
// CHR_FACE_RENDER_STANDALONE instead uses bounded native lifecycle integration
// in standalone.inl. Neither variant implements appearance saving or unloading.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winternl.h>
#include <bcrypt.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <new>
#include "immutable_geometry_cache.h"
#ifdef CHR_FACE_RENDER_WORLD
#include "world_lifecycle.h"
#include "../Chr.WorldAppearance/player_storage.h"
#include "../Chr.WorldAppearance/save_controller.h"
#include "../Chr.WorldAppearance/preset_bank.h"
#include "../Chr.WorldAppearance/hero_identity.h"
#include "../Chr.WorldAppearance/legacy_armor.h"
#include "../Chr.WorldAppearance/hero_stats.h"
#include "../Chr.WorldAppearance/starter_weapons.h"
#include "../Chr.WorldAppearance/slot_identity.h"
#include <filesystem>
#include "world_runtime_config.h" // PRIVATE one-save binding and catalog.
#ifdef CHR_FACE_RENDER_WORLD_FACIAL_POSE
#ifdef CHR_FACE_RENDER_GENERAL
#include "appearance_reference.h"
#else
#include "facial_pose_reference.h" // PRIVATE original installed skeleton references.
#endif
#endif
#endif
#include "buffer_upload.h"
#include "position_patch.h"
#include "submission_scope.h"
#ifdef CHR_FACE_RENDER_EYE_SUBMISSION
#include "eye_submission.h"
#endif
#ifdef CHR_FACE_RENDER_THUMBNAILS
#include "thumbnail_batch.h"
#endif
#ifdef CHR_FACE_RENDER_THUMBNAIL_PROOF
#ifndef CHR_FACE_RENDER_THUMBNAILS
#error Thumbnail output proof requires thumbnail geometry.
#endif
#include "thumbnail_proof.h"
#endif
#ifdef CHR_FACE_RENDER_THUMBNAIL_MARKER
#ifndef CHR_FACE_RENDER_THUMBNAIL_PROOF
#error Thumbnail visibility marker requires owned-output proof.
#endif
#include "thumbnail_marker.h"
#endif
#ifdef CHR_FACE_RENDER_THUMBNAIL_OBSERVE
#include "thumbnail_observation.h"
#endif
#ifdef CHR_FACE_RENDER_PALETTE
#include "palette_selection.h"
#endif
#ifdef CHR_FACE_RENDER_STANDALONE
#include "editor_lifecycle.h"
#endif
#ifdef CHR_FACE_RENDER_MAPPED_ARENA
#include "mapped_arena.h"
#endif
#ifdef CHR_FACE_RENDER_GENERAL
#include "face_evaluation.h"
#endif
#ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
#include "face_template_evaluation.h"
#include "face_template_registry.h"
#include "body_shape_registry.h"
#endif
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
#include "cosmetic_resource_registry.h" // PRIVATE installed accessory/decal resource pins.
#endif
#ifdef CHR_FACE_RENDER_BROWS
#include "../Chr.FaceGen/brow_data.h"
#endif
#ifdef CHR_FACE_RENDER_LASHES
#include "../Chr.FaceGen/lash_data.h"
#endif
#ifdef CHR_FACE_RENDER_STYLE_VARIANTS
#include "../Chr.FaceGen/style_data.h"
#include "style_binding_registry.h" // PRIVATE exact variant stream contracts.
#endif
#ifdef CHR_FACE_RENDER_GENERAL
#include "general_source_layout.h"
#else
#include "source_data.h" // Private legacy diagnostics only; never distribute.
#endif
#ifdef CHR_FACE_RENDER_HAIR_STYLES
#include "hair_style_registry.h" // PRIVATE inspected original resource pins.
#endif
#pragma comment(lib, "bcrypt.lib")

namespace {
using namespace chr::render;
constexpr char ExeHash[] = "9545e8732919bb6a63904cb73223641b3c4f9a67869be5722612acca413e8b3a";
constexpr char BinderHash[] = "06a5a27a7302ebb70c3e5698f25bcba8b2f5faa33e67685366ca74035a0dd028";
constexpr uintptr_t UploadCall = 0x1c2ec6a, FactoryRva = 0x2117d70;
constexpr uintptr_t DrawCall = 0xcb85b7, SubmitRva = 0x1c67e50;
constexpr size_t SlotCount = 4, MeshCount = 17;
#ifdef CHR_FACE_RENDER_PALETTE
constexpr auto& SourceMeshes = chr_face_source::kSourceMeshes;
constexpr size_t UploadCount = 1;
#ifndef CHR_FACE_RENDER_GENERAL
static_assert(sizeof(chr_face_source::kPositionBytes) == PaletteBytes);
#else
static_assert(sizeof(chr_face_source::kPositionBytes) == 16);
#endif
static_assert(chr_face_source::kStateCount == PaletteStates && chr_face_source::kStateStride == PaletteStateBytes);
static_assert(sizeof(chr_face_source::kReferenceFaceBytes) == 0x120);
#else
constexpr auto& SourceMeshes = chr_face_source::kMeshes;
constexpr size_t UploadCount = SlotCount;
#ifdef CHR_FACE_RENDER_GENERAL
static_assert(sizeof(chr_face_source::kPositionBytes) == 16);
#else
static_assert(sizeof(chr_face_source::kPositionBytes) == 110416);
#endif
#endif
static_assert(sizeof(SourceMeshes) / sizeof(SourceMeshes[0]) == MeshCount);
HMODULE ownModule = nullptr;
uintptr_t base = 0;
BufferFactory originalFactory = nullptr;
Submit originalSubmit = nullptr;
Bind originalBind = nullptr;
ImmutableUploadBatch uploads;
#ifdef CHR_FACE_RENDER_MAPPED_ARENA
MappedUploadArena mappedArena;
ImmutableGeometryCache immutableGeometry;
constexpr uint32_t MappedProbeBytes =
#ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
    512 * 1024 * 1024;
#elif defined(CHR_FACE_RENDER_GENERAL)
    64 * 1024 * 1024;
#else
    8 * 1024 * 1024;
#endif
void ExecuteMappedProbe(void* device, BufferFactory factory) {
    mappedArena.executePending(device, factory);
}
// The isolated integration harness replaces only this operation; the arena's
// own harness exercises its actual typed COM validation against a mock resource.
void (*executeMappedProbe)(void*, BufferFactory) = ExecuteMappedProbe;
#endif
std::atomic<bool> installed{false}, terminalDisabled{false};
std::atomic_flag registering = ATOMIC_FLAG_INIT;
std::atomic<uint32_t> registered{0}, claimed{0}, uploadTriggers{0}, uploadGateRejected{0};
std::atomic<uint32_t> drawCalls{0}, eligibleDraws{0}, injectedDraws{0}, ownerRejected{0}, registerRejected{0};
std::atomic<uint32_t> positionBinds{0};
thread_local bool uploading = false;
struct StreamIdentity {
    uintptr_t record, wrapper, gpu;
    uint32_t stride, offset, bytes, factor;
};
struct MeshIdentity { uintptr_t mesh, indices; StreamIdentity streams[2]; };
#ifdef CHR_FACE_RENDER_BROWS
struct BrowIdentity {
    uintptr_t part{},model{},resource{},context{},meshTable{},streamTable{};
    MeshIdentity meshes[4]{};
#ifdef CHR_FACE_RENDER_STYLE_VARIANTS
    uint32_t selector{},meshCount{};
#endif
};
#endif
#ifdef CHR_FACE_RENDER_HAIR_STYLES
struct HairIdentity {
    uintptr_t part{},model{},resource{},context{};
    uint32_t selector{};
};
#endif
#ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
struct PrototypeBeardIdentity {
    uintptr_t part{},model{},resource{},context{};
    uint32_t selector{};
};
#endif
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
struct DecalIdentity {
    uintptr_t texture{},materialResource{};
    uint32_t selector{};
};
#endif
struct Identity {
    uintptr_t avatar, assembly, part, model, resource, meshTable, streamTable;
#ifdef CHR_FACE_RENDER_PALETTE
    uintptr_t bodyPart, bodyModel, bodyResource;
#endif
    uint32_t id, slot;
#ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
    uint32_t bodyType{},nativeGender{},appearanceSelector{},bodySelector{},resourceMeshCount{};
    uintptr_t bodyContext{};
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
    BrowIdentity beard{};
#else
    PrototypeBeardIdentity beard{};
#endif
#endif
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
    BrowIdentity accessory{};
    DecalIdentity decal{};
#endif
    MeshIdentity meshes[MeshCount];
#ifdef CHR_FACE_RENDER_BROWS
    BrowIdentity brow{};
#endif
#ifdef CHR_FACE_RENDER_LASHES
    BrowIdentity lash{}; // One populated mesh; remaining identity fields stay zero.
#endif
#ifdef CHR_FACE_RENDER_EYES
    BrowIdentity eye{};
#endif
#ifdef CHR_FACE_RENDER_HAIR_STYLES
    HairIdentity hair{};
#endif
};
struct Registration {
    // Empty0 -> Writing1 -> Published2 or Retired3. Never reused.
    std::atomic<uint32_t> state{0};
    Identity identity{};
#ifndef CHR_FACE_RENDER_PALETTE
    Patch patch;
#endif
};
Registration registrations[SlotCount];
template<class T> T Read(uintptr_t pointer, size_t offset = 0) {
    return *reinterpret_cast<const T*>(pointer + offset);
}
#ifdef CHR_FACE_RENDER_PALETTE
// Constructed only by explicit registration outside draw callbacks, never freed.
std::atomic<PaletteSelection*> palette{nullptr};
std::atomic<uint32_t> inputUnstable{0}, inputFingerprintRejected{0}, inputFaults{0};
std::atomic<uint32_t> selectedValues[SlotCount]{{UINT32_MAX},{UINT32_MAX},{UINT32_MAX},{UINT32_MAX}};
std::atomic<uint32_t> selectionCounts[SlotCount]{};
OwnerKey PaletteKey(const Identity& identity, size_t index) noexcept {
    return {identity.avatar, identity.model, identity.resource, index + 1};
}
enum class InputResult { Ok, Unstable, Fingerprint, Fault };
void CopyControlBytes(uint8_t* output, uintptr_t input) noexcept {
    // Volatile forces four real bounded reads; it is not an engine scheduling
    // barrier or a claim of snapshot/ABA safety across creator lifecycles.
    const auto source = reinterpret_cast<const volatile uint8_t*>(input);
    for (size_t i = 0; i < 0x120; ++i) output[i] = source[i];
}
InputResult ReadPaletteInput(uintptr_t avatar, uint8_t& value) noexcept {
    if (!avatar) return InputResult::Fault;
    __try {
        if (Read<uintptr_t>(avatar) != base + 0x2c98210) return InputResult::Fault;
        uint8_t current[0x120], descriptor[0x120], currentAgain[0x120], descriptorAgain[0x120];
        CopyControlBytes(current, avatar + 0x258); CopyControlBytes(descriptor, avatar + 0x870);
        CopyControlBytes(currentAgain, avatar + 0x258); CopyControlBytes(descriptorAgain, avatar + 0x870);
        if (Read<uintptr_t>(avatar) != base + 0x2c98210) return InputResult::Fault;
        if (memcmp(current, descriptor, sizeof(current)) || memcmp(current, currentAgain, sizeof(current)) ||
            memcmp(current, descriptorAgain, sizeof(current))) return InputResult::Unstable;
        for (size_t i = 0; i < sizeof(current); ++i)
            if (i != 0x30 && current[i] != chr_face_source::kReferenceFaceBytes[i]) return InputResult::Fingerprint;
        value = current[0x30];
        return InputResult::Ok;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return InputResult::Fault; }
}
bool ObservePaletteInput(uintptr_t avatar, uint8_t& value) noexcept {
    const auto result = ReadPaletteInput(avatar, value);
    if (result == InputResult::Unstable) inputUnstable.fetch_add(1, std::memory_order_relaxed);
    if (result == InputResult::Fingerprint) inputFingerprintRejected.fetch_add(1, std::memory_order_relaxed);
    if (result == InputResult::Fault) inputFaults.fetch_add(1, std::memory_order_relaxed);
    return result == InputResult::Ok;
}
#endif

// SEH is confined to bounded POD memory reads, never wraps a native engine call.
#ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
bool SnapshotStyle(const Identity& face,uint32_t family,BrowIdentity& out) noexcept;
#endif
const FaceTemplateRecord* FindFaceTemplate(uint32_t selector) noexcept {
    for(const auto& record:chr_appearance::kFaces) if(record.selector==selector) return &record;
    return nullptr;
}
const BodyShapeRecord* FindBodyShape(uint32_t bodyType,uint32_t selector) noexcept {
    for(const auto& record:chr_appearance::kBodies)
        if(record.bodyType==bodyType && record.selector==selector) return &record;
    return nullptr;
}
[[maybe_unused]] bool SnapshotPrototypeBeard(const Identity& face,PrototypeBeardIdentity& out) noexcept {
    __try {
        PrototypeBeardIdentity value{};value.selector=Read<uint32_t>(face.avatar,0x258+0x1c);
        if(!IsAdmittedPrototypeBeardSelector(value.selector)) return false;
        value.part=Read<uintptr_t>(face.assembly,0x108);
        // Selector1 is the unimported nonempty baseline resource. It is admitted
        // only while no native model exists; it is never classified as empty.
        if(!value.part) { out=value;return true; }
        if(value.part==face.part || value.part==face.bodyPart || Read<uint32_t>(value.part,0x148)!=28) return false;
        value.model=Read<uintptr_t>(value.part,0x10);
        if(!value.model) { out=value;return true; }
        if(value.selector!=0 || value.model==face.model || value.model==face.bodyModel ||
            Read<uintptr_t>(value.model)!=base+0x2c932b8 || Read<uint8_t>(value.model,0x6a2) ||
            Read<uintptr_t>(value.model,0x10) || Read<uintptr_t>(value.model,0x660)) return false;
        const auto name=Read<uintptr_t>(value.model,0x6b8),capacity=Read<uint64_t>(value.model,0x6d0);
        if(!name || Read<uint64_t>(value.model,0x6c8)!=9 || capacity<9 || capacity>1048576 ||
            memcmp(reinterpret_cast<void*>(name),L"FG_A_3000",20)) return false;
        value.resource=Read<uintptr_t>(value.model,0x70);value.context=Read<uintptr_t>(value.model,0x78);
        if(!value.resource || value.resource==face.resource || value.resource==face.bodyResource ||
            Read<uint32_t>(value.resource,0xa8)!=0 || Read<uint8_t>(value.resource,0x328)) return false;
        out=value;return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SnapshotAppearance(void* avatarPointer,uint32_t slot,Identity& out) noexcept {
    if(!avatarPointer || slot!=0) return false;
    __try {
        Identity value{};value.avatar=reinterpret_cast<uintptr_t>(avatarPointer);value.slot=slot;
        if(Read<uintptr_t>(value.avatar)!=base+0x2c98210) return false;
        value.id=Read<uint32_t>(value.avatar,0xaa0);if(value.id>3) return false;
        // CFB280 passes37C toADA590's naming argument:1=M,0=F.
        // A9C remains the reset counter, independently guarded by caller.
        value.nativeGender=Read<uint8_t>(value.avatar,0x37c);if(value.nativeGender>1) return false;
        value.bodyType=value.nativeGender?0u:1u;
        value.appearanceSelector=Read<uint32_t>(value.avatar,0x258+0x0c);
        if(!IsAppearanceSelector(value.appearanceSelector)) return false;
        value.bodySelector=BodyShapeSelector(value.appearanceSelector);
        const auto* face=FindFaceTemplate(FaceTemplateSelector(value.appearanceSelector));
        const auto* body=FindBodyShape(value.bodyType,value.bodySelector);
        if(!face || !body || !face->meshes || !face->meshCount || face->meshCount>MeshCount) return false;
        value.resourceMeshCount=face->meshCount;
        value.assembly=Read<uintptr_t>(value.avatar,0x858);if(!value.assembly) return false;
        value.bodyPart=Read<uintptr_t>(value.assembly,0x30);
        if(!value.bodyPart || Read<uint32_t>(value.bodyPart,0x148)!=1) return false;
        value.bodyModel=Read<uintptr_t>(value.bodyPart,0x10);
        if(!value.bodyModel || Read<uintptr_t>(value.bodyModel)!=base+0x2c932b8) return false;
        const auto bodyName=Read<uintptr_t>(value.bodyModel,0x6b8),bodyCapacity=Read<uint64_t>(value.bodyModel,0x6d0);
        if(!bodyName || Read<uint64_t>(value.bodyModel,0x6c8)!=9 || bodyCapacity<9 || bodyCapacity>1048576 ||
            memcmp(reinterpret_cast<void*>(bodyName),body->name,20)) return false;
        value.bodyResource=Read<uintptr_t>(value.bodyModel,0x70);value.bodyContext=Read<uintptr_t>(value.bodyModel,0x78);
        if(!value.bodyResource) return false;
        value.part=Read<uintptr_t>(value.assembly,0x28);
        if(!value.part || value.part==value.bodyPart || Read<uint32_t>(value.part,0x148)!=0) return false;
        value.model=Read<uintptr_t>(value.part,0x10);
        if(!value.model || value.model==value.bodyModel || Read<uintptr_t>(value.model)!=base+0x2c932b8 ||
            Read<uint8_t>(value.model,0x6a2) || Read<uintptr_t>(value.model,0x10) || Read<uintptr_t>(value.model,0x660)) return false;
        const auto name=Read<uintptr_t>(value.model,0x6b8),capacity=Read<uint64_t>(value.model,0x6d0);
        if(!name || Read<uint64_t>(value.model,0x6c8)!=9 || capacity<9 || capacity>1048576 ||
            memcmp(reinterpret_cast<void*>(name),face->name,20)) return false;
        value.resource=Read<uintptr_t>(value.model,0x70);
        if(!value.resource || value.resource==value.bodyResource || Read<uint32_t>(value.resource,0xa8)!=face->meshCount ||
            Read<uint8_t>(value.resource,0x328)) return false;
        value.meshTable=Read<uintptr_t>(value.resource,0xb0);value.streamTable=Read<uintptr_t>(value.resource,0x298);
        if(!value.meshTable || !value.streamTable) return false;
        uintptr_t commonWrapper=0;
        for(size_t i=0;i<face->meshCount;++i) {
            const auto& expected=face->meshes[i];auto& mesh=value.meshes[i];mesh.mesh=value.meshTable+i*0x60;
            if(expected.streamCount<1 || expected.streamCount>2 || Read<uint16_t>(mesh.mesh,0x1a)!=expected.streamCount) return false;
            mesh.indices=Read<uintptr_t>(mesh.mesh,0x28);if(!mesh.indices) return false;
            for(size_t j=0;j<expected.streamCount;++j) {
                const auto index=Read<uint32_t>(mesh.indices,j*4);if(index!=expected.streamIndex[j]) return false;
                auto& stream=mesh.streams[j];stream.record=value.streamTable+index*0x40;
                stream.stride=Read<uint32_t>(stream.record,8);stream.factor=Read<uint32_t>(stream.record,12);
                stream.wrapper=Read<uintptr_t>(stream.record,16);stream.offset=Read<uint32_t>(stream.record,24);
                if(!stream.wrapper || stream.factor || stream.stride!=expected.stride[j] || stream.offset!=expected.offset[j]) return false;
                stream.gpu=Read<uintptr_t>(stream.wrapper,0x20);stream.bytes=Read<uint32_t>(stream.wrapper,0x28);
                if(!stream.gpu || stream.bytes!=expected.wrapperBytes || uint64_t(stream.offset)+uint64_t(stream.stride)*expected.vertexCount>stream.bytes) return false;
                if(!commonWrapper) commonWrapper=stream.wrapper;
                if(commonWrapper!=stream.wrapper) return false;
            }
        }
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
        if(!SnapshotStyle(value,4,value.beard)) return false;
#else
        if(!SnapshotPrototypeBeard(value,value.beard)) return false;
#endif
        out=value;return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
}
#endif
bool Snapshot(void* avatarPointer, uint32_t slot, Identity& out) noexcept {
#ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
    return SnapshotAppearance(avatarPointer,slot,out);
#else
    if (!avatarPointer || slot != 0) return false;
    __try {
        Identity value{};
        value.avatar = reinterpret_cast<uintptr_t>(avatarPointer); value.slot = slot;
        if (Read<uintptr_t>(value.avatar) != base + 0x2c98210) return false;
        value.id = Read<uint32_t>(value.avatar, 0xaa0);
        if (value.id > 3) return false;
        value.assembly = Read<uintptr_t>(value.avatar, 0x858);
        if (!value.assembly) return false;
#ifdef CHR_FACE_RENDER_PALETTE
        // Captured draft030b pins Type A separately; FACE does not prove body type.
        value.bodyPart = Read<uintptr_t>(value.assembly, 0x30);
        if (!value.bodyPart) return false;
        value.bodyModel = Read<uintptr_t>(value.bodyPart, 0x10);
        if (!value.bodyModel || Read<uintptr_t>(value.bodyModel) != base + 0x2c932b8) return false;
        const auto bodyName = Read<uintptr_t>(value.bodyModel, 0x6b8);
        const auto bodyCapacity = Read<uint64_t>(value.bodyModel, 0x6d0);
        if (!bodyName || Read<uint64_t>(value.bodyModel, 0x6c8) != 9 || bodyCapacity < 9 || bodyCapacity > 1048576 ||
            memcmp(reinterpret_cast<void*>(bodyName), L"fc_m_0000", 20)) return false;
        value.bodyResource = Read<uintptr_t>(value.bodyModel, 0x70);
        if (!value.bodyResource) return false;
#endif
        value.part = Read<uintptr_t>(value.assembly, 0x28);
        if (!value.part || Read<uint32_t>(value.part, 0x148) != 0) return false;
        value.model = Read<uintptr_t>(value.part, 0x10);
        if (!value.model || Read<uintptr_t>(value.model) != base + 0x2c932b8
            || Read<uint8_t>(value.model, 0x6a2) != 0
            || Read<uintptr_t>(value.model, 0x10) != 0
            || Read<uintptr_t>(value.model, 0x660) != 0) return false;
        const auto length = Read<uint64_t>(value.model, 0x6c8);
        const auto capacity = Read<uint64_t>(value.model, 0x6d0);
        const auto name = Read<uintptr_t>(value.model, 0x6b8);
        if (length != 9 || capacity < 9 || capacity > 1048576 || !name
            || memcmp(reinterpret_cast<void*>(name), L"FG_A_0100", 20)) return false;
        value.resource = Read<uintptr_t>(value.model, 0x70);
        if (!value.resource || Read<uint32_t>(value.resource, 0xa8) != MeshCount
            || Read<uint8_t>(value.resource, 0x328) != 0) return false;
        value.meshTable = Read<uintptr_t>(value.resource, 0xb0);
        value.streamTable = Read<uintptr_t>(value.resource, 0x298);
        if (!value.meshTable || !value.streamTable) return false;
        uintptr_t commonWrapper = 0;
        for (size_t i = 0; i < MeshCount; ++i) {
            auto& mesh = value.meshes[i];
            const auto& source = SourceMeshes[i];
            if (source.meshIndex != i || source.byteCount != source.vertexCount * 12) return false;
            mesh.mesh = value.meshTable + i * 0x60;
            if (Read<uint16_t>(mesh.mesh, 0x1a) != 2) return false;
            mesh.indices = Read<uintptr_t>(mesh.mesh, 0x28);
            if (!mesh.indices) return false;
            for (size_t j = 0; j < 2; ++j) {
                const auto index = Read<uint32_t>(mesh.indices, j * 4);
                if (index != i * 2 + j) return false;
                auto& s = mesh.streams[j];
                s.record = value.streamTable + index * 0x40;
                s.stride = Read<uint32_t>(s.record, 8);
                s.factor = Read<uint32_t>(s.record, 12);
                s.wrapper = Read<uintptr_t>(s.record, 16);
                s.offset = Read<uint32_t>(s.record, 24);
                const uint32_t expectedStride = j == 0 ? 12 : (i == 16 ? 24 : 40);
                const uint32_t expectedOffset = j == 0 ? source.sourceByteOffset :
                    (source.sourceByteOffset + source.byteCount + 15) & ~uint32_t{15};
                if (!s.wrapper || s.stride != expectedStride || s.offset != expectedOffset || s.factor) return false;
                s.gpu = Read<uintptr_t>(s.wrapper, 0x20);
                s.bytes = Read<uint32_t>(s.wrapper, 0x28);
                if (!s.gpu || s.bytes != 801312 || uint64_t(s.offset) + uint64_t(source.vertexCount) * s.stride > s.bytes) return false;
                if (!commonWrapper) commonWrapper = s.wrapper;
                if (s.wrapper != commonWrapper) return false;
            }
        }
        out = value;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
#endif
}
#ifdef CHR_FACE_RENDER_BROWS
#include "brow_binding.inl"
#endif
#ifdef CHR_FACE_RENDER_LASHES
#include "lash_binding.inl"
#endif
#ifdef CHR_FACE_RENDER_STYLE_VARIANTS
#include "style_binding.inl"
#endif
#ifdef CHR_FACE_RENDER_HAIR_STYLES
#include "hair_binding.inl"
#endif
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
#include "cosmetic_binding.inl"
#endif
bool Equal(const Identity& a, const Identity& b) noexcept {
    // All members are initialized, but compare members rather than padding.
    if (a.avatar != b.avatar || a.assembly != b.assembly || a.part != b.part
        || a.model != b.model || a.resource != b.resource || a.meshTable != b.meshTable
        || a.streamTable != b.streamTable || a.id != b.id || a.slot != b.slot) return false;
#ifdef CHR_FACE_RENDER_PALETTE
    if (a.bodyPart != b.bodyPart || a.bodyModel != b.bodyModel || a.bodyResource != b.bodyResource) return false;
#endif
#ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
    if(a.bodyType!=b.bodyType || a.nativeGender!=b.nativeGender || a.appearanceSelector!=b.appearanceSelector ||
        a.bodySelector!=b.bodySelector || a.resourceMeshCount!=b.resourceMeshCount || a.bodyContext!=b.bodyContext) return false;
    if(a.beard.selector!=b.beard.selector || a.beard.part!=b.beard.part || a.beard.model!=b.beard.model ||
        a.beard.resource!=b.beard.resource || a.beard.context!=b.beard.context) return false;
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
    if(a.beard.meshCount!=b.beard.meshCount||a.beard.meshTable!=b.beard.meshTable||a.beard.streamTable!=b.beard.streamTable)return false;
    for(size_t i=0;i<a.beard.meshCount;++i)if(memcmp(&a.beard.meshes[i],&b.beard.meshes[i],sizeof(MeshIdentity)))return false;
#endif
#endif
    for (size_t i = 0; i < MeshCount; ++i) {
        if (a.meshes[i].mesh != b.meshes[i].mesh || a.meshes[i].indices != b.meshes[i].indices) return false;
        for (size_t j = 0; j < 2; ++j) {
            const auto& x = a.meshes[i].streams[j]; const auto& y = b.meshes[i].streams[j];
            if (x.record != y.record || x.wrapper != y.wrapper || x.gpu != y.gpu
                || x.stride != y.stride || x.offset != y.offset || x.bytes != y.bytes || x.factor != y.factor) return false;
        }
    }
#ifdef CHR_FACE_RENDER_BROWS
    if(!EqualBrow(a.brow,b.brow)) return false;
#endif
#ifdef CHR_FACE_RENDER_LASHES
    if(!EqualBrow(a.lash,b.lash)) return false;
#endif
#ifdef CHR_FACE_RENDER_EYES
    if(!EqualBrow(a.eye,b.eye)) return false;
#endif
#ifdef CHR_FACE_RENDER_HAIR_STYLES
    if(!EqualHair(a.hair,b.hair)) return false;
#endif
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
    if(!EqualBrow(a.accessory,b.accessory) || a.decal.selector!=b.decal.selector ||
        a.decal.texture!=b.decal.texture || a.decal.materialResource!=b.decal.materialResource) return false;
#endif
    return true;
}
bool PrivateBufferReady(void* buffer) noexcept {
    if (!buffer) return false;
    __try {
        const auto address = reinterpret_cast<uintptr_t>(buffer);
        return Read<uintptr_t>(address, 0x20) != 0 && Read<uint32_t>(address, 0x28) == sizeof(chr_face_source::kPositionBytes);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool MatchesResourceInterface(const Identity& owner, void* interfacePointer) noexcept {
    if (!interfacePointer) return false;
    __try {
        const auto address = reinterpret_cast<uintptr_t>(interfacePointer);
        // CB5A40's verified stack interface, consumed by CB5D20. No virtual call.
        return Read<uintptr_t>(address) == base + 0x2c93388
            && Read<uintptr_t>(address, 8) == owner.resource
            && Read<uintptr_t>(address, 16) == Read<uintptr_t>(owner.model, 0x78);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void BindingHook(void* cache, uint32_t slot, uint32_t count, void* const* buffers,
    const uint32_t* strides, const uint32_t* offsets) {
    originalBind(cache, slot, count, buffers, strides, offsets);
    positionBinds.fetch_add(1, std::memory_order_relaxed);
}
bool OriginalUploadGate(void** output, const BufferDescriptor* descriptor,
    const InitialData* initial, void* a5, void* a6, void* a7, void* a8) noexcept {
    if (!output || !descriptor || !initial || a5 || a6 || a7 || a8) return false;
    __try {
        const BufferDescriptor expected{96, 1, 0, 1, 0, 0, 0, 0};
        return *output && !memcmp(descriptor, &expected, sizeof(expected))
            && initial->bytes == reinterpret_cast<void*>(base + 0x2ff7f80) && initial->reserved == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
uint8_t UploadHook(void* device, void** output, const BufferDescriptor* descriptor,
    const InitialData* initial, void* a5, void* a6, void* a7, void* a8) {
    const auto status = originalFactory(device, output, descriptor, initial, a5, a6, a7, a8);
    if (!installed.load(std::memory_order_acquire) || terminalDisabled.load(std::memory_order_acquire)
        || uploading || uploads.state() != UploadState::Pending) return status;
    if (status || !OriginalUploadGate(output, descriptor, initial, a5, a6, a7, a8)) {
        uploadGateRejected.fetch_add(1, std::memory_order_relaxed); return status;
    }
    uploading = true;
    uploadTriggers.fetch_add(1, std::memory_order_relaxed);
    uploads.executePendingBatch(device, originalFactory);
#ifdef CHR_FACE_RENDER_MAPPED_ARENA
    if (uploads.state() == UploadState::Ready) executeMappedProbe(device, originalFactory);
#endif
    uploading = false;
    return status;
}
#ifdef CHR_FACE_RENDER_STANDALONE
#ifdef CHR_FACE_RENDER_GENERAL
#ifdef CHR_FACE_RENDER_THUMBNAILS
void ThumbnailRetire(void* actor) noexcept;
void Log(const char* message);
#endif
#ifdef CHR_FACE_RENDER_THUMBNAIL_OBSERVE
#include "thumbnail_observation.inl"
#endif
#ifdef CHR_FACE_RENDER_EYE_SUBMISSION
void ObserveEyeRaster(const Patch*,const Binding&,void*,void*) noexcept;
#ifdef CHR_FACE_RENDER_WORLD_EYE_TRANSFORM
uint32_t PrepareWorldEye(const Patch*,const Binding&,void*) noexcept;
void FlushWorldEyeTransform() noexcept;
#endif
#endif
#include "general_standalone.inl"
#ifdef CHR_FACE_RENDER_THUMBNAILS
#include "thumbnail_snapshot.inl"
#include "thumbnail_cpu.inl"
#include "thumbnail_standalone.inl"
#endif
#ifdef CHR_FACE_RENDER_WORLD
#include "world_snapshot.inl"
#include "world_cpu.inl"
#include "world_runtime.inl"
#endif
#else
#include "standalone.inl"
#endif
#endif
#ifdef CHR_FACE_RENDER_EYE_SUBMISSION
#include "eye_submission.inl"
#ifdef CHR_FACE_RENDER_WORLD_EYE_TRANSFORM
#include "world_eye_transform.inl"
#endif
#endif
void SubmissionHook(void* model, void* context, void* resourceInterface, uintptr_t a4,
    void* descriptor, uintptr_t a6, uintptr_t a7, uintptr_t a8, uintptr_t a9, uintptr_t a10, float a11) {
    drawCalls.fetch_add(1, std::memory_order_relaxed);
    Patch* patch = nullptr;
#ifdef CHR_FACE_RENDER_EYE_SUBMISSION
    EyeSubmissionOwner eyeOwner{};
#endif
    if (installed.load(std::memory_order_acquire) && !terminalDisabled.load(std::memory_order_acquire)
#ifdef CHR_FACE_RENDER_GENERAL
        && GeneralArenaReady()) {
#else
        && uploads.state() == UploadState::Ready) {
#endif
#ifdef CHR_FACE_RENDER_STANDALONE
        patch = StandaloneSelect(model, resourceInterface
#ifdef CHR_FACE_RENDER_EYE_SUBMISSION
            ,&eyeOwner
#endif
        );
#ifdef CHR_FACE_RENDER_THUMBNAILS
        if(!patch)patch=ThumbnailSelect(model,resourceInterface);
#endif
#ifdef CHR_FACE_RENDER_WORLD
        if(!patch)patch=WorldSelect(model,resourceInterface
#ifdef CHR_FACE_RENDER_EYE_SUBMISSION
            ,&eyeOwner
#endif
        );
#endif
#else
        for (size_t index = 0; index < SlotCount; ++index) {
            auto& r = registrations[index];
            if (r.state.load(std::memory_order_acquire) != 2 || r.identity.model != reinterpret_cast<uintptr_t>(model)) continue;
            Identity current{};
            if (Snapshot(reinterpret_cast<void*>(r.identity.avatar), r.identity.slot, current) && Equal(current, r.identity)
                && MatchesResourceInterface(current, resourceInterface)) {
#ifdef CHR_FACE_RENDER_PALETTE
                uint8_t value = 0;
                auto* retained = palette.load(std::memory_order_acquire);
                if (retained && ObservePaletteInput(current.avatar, value)) {
                    Identity afterInput{};
                    if (Snapshot(reinterpret_cast<void*>(current.avatar), current.slot, afterInput) && Equal(current, afterInput))
                        patch = retained->Select(static_cast<uint32_t>(index), PaletteKey(current, index), value, true);
                    else {
                        ownerRejected.fetch_add(1, std::memory_order_relaxed);
                        retained->RetireOwner(static_cast<uint32_t>(index)); r.state.store(3, std::memory_order_release);
                    }
                    if (patch) {
                        selectedValues[index].store(value, std::memory_order_relaxed);
                        selectionCounts[index].fetch_add(1, std::memory_order_relaxed);
                    }
                }
#else
                patch = &r.patch;
#endif
                if (patch) eligibleDraws.fetch_add(1, std::memory_order_relaxed);
            } else {
                ownerRejected.fetch_add(1, std::memory_order_relaxed);
#ifdef CHR_FACE_RENDER_PALETTE
                if (auto* retained = palette.load(std::memory_order_acquire)) retained->RetireOwner(static_cast<uint32_t>(index));
#else
                r.patch.enabled.store(false, std::memory_order_release);
#endif
                r.state.store(3, std::memory_order_release);
            }
            break;
        }
#endif
    }
    const Submission args{model, context, resourceInterface, a4, descriptor, a6, a7, a8, a9, a10, a11};
    const bool eligible=patch&&!terminalDisabled.load(std::memory_order_acquire);
#ifdef CHR_FACE_RENDER_EYE_SUBMISSION
    EyeSubmissionSample sample{};
    const bool observed=eligible&&eyeOwner&&ReadEyeSubmission(args,eyeOwner,sample);
    if(eligible&&eyeOwner&&!observed)eyeSubmissionCensus.Fault();
#endif
    const bool injected=SubmitScoped(originalSubmit,args,patch,eligible);
    if(injected)
        injectedDraws.fetch_add(1, std::memory_order_relaxed);
#ifdef CHR_FACE_RENDER_EYE_SUBMISSION
    if(observed)eyeSubmissionCensus.Record(sample,injected);
#endif
}

void Log(const char* message) {
    wchar_t buffer[32768];
    if (!GetModuleFileNameW(ownModule, buffer, 32768)) return;
    const std::wstring path = std::wstring(buffer) + L".log";
    HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ,
        nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD written;
    WriteFile(file, message, static_cast<DWORD>(strlen(message)), &written, nullptr);
    WriteFile(file, "\r\n", 2, &written, nullptr);
    CloseHandle(file);
}

#ifdef CHR_FACE_RENDER_STANDALONE
// Only the startup/CPU worker calls this. No file I/O under lifecycle guards
// or from native frame callbacks, including when a terminal failure occurs.
bool LogStandaloneState() {
    uint32_t used = 0; bool disabled = false;
#ifdef CHR_FACE_RENDER_GENERAL
    size_t helpers = 0;
#endif
    {
        EditorLifecycle::Guard guard(lifecycle);
        used = lifecycle.UsedGenerations(guard); disabled = lifecycle.Disabled(guard);
#ifdef CHR_FACE_RENDER_GENERAL
        helpers = generalPatchUsed;
#endif
    }
    char summary[768];
    sprintf_s(summary, "Lifecycle visits=%u updates=%u snapshots=%u mutations=%u generations=%u retired=%u refused=%u disabled=%u draws=%u binds=%u values=%u,%u,%u,%u mismatches=%u unstable=%u faults=%u",
        editorVisits.load(), previewUpdates.load(), previewSnapshots.load(), previewMutations.load(),
        used, lifecycleRetirements.load(), lifecycleRefusals.load(), unsigned(disabled),
        injectedDraws.load(), positionBinds.load(), selectedValues[0].load(), selectedValues[1].load(),
        selectedValues[2].load(), selectedValues[3].load(), inputFingerprintRejected.load(), inputUnstable.load(), inputFaults.load());
    Log(summary);
#ifdef CHR_FACE_RENDER_GENERAL
    const auto arena = mappedArena.diagnostics();
    const auto failure = generalFailureReason.load(std::memory_order_acquire);
    const char* reason = "none";
    switch (failure) {
    case GeneralFailureReason::CpuResult: reason = "cpu-result"; break;
    case GeneralFailureReason::ArenaAppend: reason = "arena-append-or-capacity"; break;
    case GeneralFailureReason::HelperCapacity: reason = "helper-capacity"; break;
    case GeneralFailureReason::HelperValidation: reason = "helper-validation"; break;
    case GeneralFailureReason::BrowCpuResult: reason = "brow-cpu-result"; break;
    case GeneralFailureReason::LashCpuResult: reason = "lash-cpu-result"; break;
    default: break;
    }
    sprintf_s(summary, "General evaluations=%u published=%u stale=%u coalesced=%u reused=%u failures=%u stopReason=%s terminal=%u arenaState=%u arenaFailure=%u arenaUsed=%u slices=%u capacity=%u remaining=%u requestedSlice=%u helpers=%llu/%llu",
        generalEvaluations.load(), generalPublished.load(), generalStale.load(), generalCoalesced.load(), generalReused.load(),
        generalFailures.load(), reason, unsigned(terminalDisabled.load()), unsigned(arena.state), unsigned(arena.failure),
        arena.usedBytes, arena.appendedSlices, arena.requestedBytes,
        arena.usedBytes <= arena.requestedBytes ? arena.requestedBytes-arena.usedBytes : 0u,
        static_cast<unsigned>(GeneralBundleBytes), static_cast<unsigned long long>(helpers),
        static_cast<unsigned long long>(GeneralPatchLimit));
    Log(summary);
    sprintf_s(summary,"Geometry cache hits=%llu retainedCpuBytes=%llu capacityRejected=%u",
        static_cast<unsigned long long>(immutableGeometry.hits()),
        static_cast<unsigned long long>(immutableGeometry.retainedBytes()),generalCapacityRejected.load());
    Log(summary);
#endif
    return disabled;
}
#endif
#ifdef CHR_FACE_RENDER_MAPPED_ARENA
void LogMappedProbe() {
    // Worker only: the original immutable upload may publish slightly before
    // the same startup callback finishes the separate allocation/Map probe.
    for (unsigned i = 0; i < 300; ++i) {
        const auto state = mappedArena.state();
        if (state != ArenaState::Pending && state != ArenaState::Executing) break;
        Sleep(100);
    }
    const auto d = mappedArena.diagnostics();
    char message[768];
    sprintf_s(message, "Mapped arena state=%u failure=%u requested=%u wrapperBytes=%u factoryCalls=%u nativeStatus=%u width=%llu heapType=%u heapResult=%08lx mapCalls=%u mapResult=%08lx mapped=%u used=%u slices=%u; startup validation",
        unsigned(d.state), unsigned(d.failure), d.requestedBytes, d.wrapperBytes, d.factoryCalls,
        d.nativeStatus, static_cast<unsigned long long>(d.resourceWidth), d.heapType,
        static_cast<unsigned long>(d.heapResult), d.mapCalls, static_cast<unsigned long>(d.mapResult),
        unsigned(mappedArena.retainedMapping() != nullptr), d.usedBytes, d.appendedSlices);
    Log(message);
    sprintf_s(message, "Mapped description dimension=%u alignment=%llu height=%u depth=%u mips=%u format=%u sample=%u/%u layout=%u flags=%u heapFlags=%u cpuPage=%u pool=%u nodes=%u/%u",
        unsigned(d.resourceDesc.Dimension), static_cast<unsigned long long>(d.resourceDesc.Alignment),
        d.resourceDesc.Height, unsigned(d.resourceDesc.DepthOrArraySize), unsigned(d.resourceDesc.MipLevels),
        unsigned(d.resourceDesc.Format), d.resourceDesc.SampleDesc.Count, d.resourceDesc.SampleDesc.Quality,
        unsigned(d.resourceDesc.Layout), unsigned(d.resourceDesc.Flags), unsigned(d.heapFlags),
        unsigned(d.heapProperties.CPUPageProperty), unsigned(d.heapProperties.MemoryPoolPreference),
        d.heapProperties.CreationNodeMask, d.heapProperties.VisibleNodeMask);
    Log(message);
}
#endif
bool HashMatches(const wchar_t* path, const char* expected) {
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool ok = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0;
    if (ok) ok = BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0;
    std::vector<unsigned char> buffer(1024 * 1024);
    DWORD count;
    while (ok) {
        if (!ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &count, nullptr)) { ok = false; break; }
        if (!count) break;
        ok = BCryptHashData(hash, buffer.data(), count, 0) >= 0;
    }
    unsigned char digest[32]{};
    if (ok) ok = BCryptFinishHash(hash, digest, sizeof(digest), 0) >= 0;
    if (hash) BCryptDestroyHash(hash);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    CloseHandle(file);
    char hex[65]{};
    for (size_t i = 0; i < 32; ++i) sprintf_s(hex + i * 2, 3, "%02x", digest[i]);
    return ok && strcmp(hex, expected) == 0;
}
bool RelativeOffset(uintptr_t from, uintptr_t to, int32_t& result) {
    const int64_t delta = static_cast<int64_t>(to) - static_cast<int64_t>(from);
    if (delta < INT32_MIN || delta > INT32_MAX) return false;
    result = static_cast<int32_t>(delta);
    return true;
}
void* NearbyRelay(uintptr_t call, void* target) {
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const uintptr_t granularity = info.dwAllocationGranularity;
    const uintptr_t origin = call & ~(granularity - 1);
    for (uintptr_t distance = granularity; distance < 0x7fff0000; distance += granularity) {
        for (int direction : {1, -1}) {
            if (direction < 0 && distance > origin) continue;
            const uintptr_t address = direction > 0 ? origin + distance : origin - distance;
            int32_t displacement;
            if (!RelativeOffset(call + 5, address, displacement)) continue;
            auto relay = static_cast<unsigned char*>(VirtualAlloc(reinterpret_cast<void*>(address),
                4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
            if (!relay) continue;
            unsigned char code[] = {0x48,0xb8,0,0,0,0,0,0,0,0,0xff,0xe0};
            memcpy(code + 2, &target, sizeof(target));
            memcpy(relay, code, sizeof(code));
            DWORD old;
            if (!VirtualProtect(relay, 4096, PAGE_EXECUTE_READ, &old)) {
                VirtualFree(relay, 0, MEM_RELEASE); return nullptr;
            }
            if (!FlushInstructionCache(GetCurrentProcess(), relay, sizeof(code))) {
                VirtualFree(relay, 0, MEM_RELEASE); return nullptr;
            }
            return relay;
        }
    }
    return nullptr;
}
bool IsCall(const unsigned char* call, const void* expected) {
    int32_t offset;
    memcpy(&offset, call + 1, sizeof(offset));
    return *call == 0xe8 && call + 5 + offset == expected;
}
bool BinderEntryMatches(const unsigned char* bytes, uintptr_t entryAddress, uintptr_t imageBase) {
    // The complete entry is this unconditional rel32 JMP. Bytes after it are
    // not fallthrough code: RVA 12C62C holds a DIR64 relocation in an adjacent
    // MOVABS immediate. Comparing 16 disk bytes rejects valid ASLR images.
    // Keep both the exact executed instruction and its pinned destination.
    constexpr unsigned char jump[]{0xe9,0x20,0xa0,0xdc,0x00};
    if (entryAddress != imageBase + 0x12c620 || memcmp(bytes, jump, sizeof(jump))) return false;
    int32_t displacement;
    memcpy(&displacement, bytes + 1, sizeof(displacement));
    return entryAddress + 5 + static_cast<uintptr_t>(displacement) == imageBase + 0xef6645;
}
constexpr size_t ThreadLimit = 256;
struct ThreadList { DWORD ids[ThreadLimit]{}; size_t count = 0; };
struct PreparedCall { unsigned char* call; void* expected; int32_t displacement, originalDisplacement; DWORD protection; bool writable; };
[[noreturn]] void NativeFatal(void*) {
    // Exceptional unrecoverable OS failure only. Never log, write a save or
    // return into heap/loader work while a live thread may remain suspended.
    TerminateProcess(GetCurrentProcess(), 0xe0000260u);
    for (;;) Sleep(INFINITE); // Termination is asynchronous; never continue.
}
struct FreezeOps {
    void* user;
    bool (*inventory)(void*, ThreadList&);
    HANDLE (*open)(void*, DWORD);
    DWORD (*suspend)(void*, HANDLE);
    bool (*instruction)(void*, HANDLE, uintptr_t&);
    DWORD (*resume)(void*, HANDLE);
    void (*close)(void*, HANDLE);
    bool (*write)(void*);
    void (*fatal)(void*); // Production never returns; injectable only for tests.
};
enum class FreezeReason : uint32_t {
    None, Inventory1, Empty, InitialCount, Open, Suspend, Context,
    InstructionOverlap, Inventory2, Count, Ids, Write, Resume
};
struct FreezeReport {
    FreezeReason reason=FreezeReason::None;
    uint32_t firstCount=0,secondCount=0,opened=0,suspended=0,resumed=0;
    uint32_t failingIndex=UINT32_MAX,threadId=0;uintptr_t instruction=0;
};
const char* FreezeReasonName(FreezeReason reason) noexcept {
    switch(reason) {
#define CHR_FREEZE_NAME(x) case FreezeReason::x:return #x
        CHR_FREEZE_NAME(None);CHR_FREEZE_NAME(Inventory1);CHR_FREEZE_NAME(Empty);CHR_FREEZE_NAME(InitialCount);
        CHR_FREEZE_NAME(Open);CHR_FREEZE_NAME(Suspend);CHR_FREEZE_NAME(Context);CHR_FREEZE_NAME(InstructionOverlap);
        CHR_FREEZE_NAME(Inventory2);CHR_FREEZE_NAME(Count);CHR_FREEZE_NAME(Ids);CHR_FREEZE_NAME(Write);CHR_FREEZE_NAME(Resume);
#undef CHR_FREEZE_NAME
    }
    return "Unknown";
}
// No allocation/logging/loader calls while any thread is suspended. All handles
// are opened beforehand; report updates are local POD only. Caller may log the
// copied report only after this function returns and all threads have thawed.
bool FreezeAndWrite(const FreezeOps& ops, uintptr_t firstCall, uintptr_t secondCall,
    size_t firstBytes = 5, size_t secondBytes = 5, FreezeReport* output=nullptr) noexcept {
    ThreadList first{}, second{}; HANDLE handles[ThreadLimit]{};FreezeReport report{};
    size_t opened = 0, suspended = 0; bool success = false;
    const bool inventoried=ops.inventory(ops.user,first);report.firstCount=static_cast<uint32_t>(first.count);
    if(!inventoried || !first.count || first.count>ThreadLimit) {
        report.reason=!inventoried?FreezeReason::Inventory1:(!first.count?FreezeReason::Empty:FreezeReason::InitialCount);
        if(output) *output=report;return false;
    }
    for (; opened < first.count; ++opened) {
        handles[opened] = ops.open(ops.user, first.ids[opened]);
        if (!handles[opened]) {
            report.reason=FreezeReason::Open;report.failingIndex=static_cast<uint32_t>(opened);report.threadId=first.ids[opened];break;
        }
    }
    report.opened=static_cast<uint32_t>(opened);
    if (opened == first.count) {
        bool contextsValid = true;
        for (; suspended < opened;) {
            const auto index=suspended;
            if (ops.suspend(ops.user, handles[index]) == DWORD(-1)) {
                report.reason=FreezeReason::Suspend;report.failingIndex=static_cast<uint32_t>(index);report.threadId=first.ids[index];break;
            }
            ++suspended;
            uintptr_t ip = 0;
            const bool context=ops.instruction(ops.user,handles[index],ip);
            if(!context || (ip>=firstCall && ip-firstCall<firstBytes) || (ip>=secondCall && ip-secondCall<secondBytes)) {
                report.reason=context?FreezeReason::InstructionOverlap:FreezeReason::Context;
                report.failingIndex=static_cast<uint32_t>(index);report.threadId=first.ids[index];report.instruction=ip;
                contextsValid=false;break;
            }
        }
        if (suspended == opened && contextsValid) {
            const bool secondOk=ops.inventory(ops.user,second);report.secondCount=static_cast<uint32_t>(second.count);
            if(!secondOk) report.reason=FreezeReason::Inventory2;
            else if(second.count!=first.count) report.reason=FreezeReason::Count;
            else {
                bool same=true;
                for(size_t i=0;i<first.count;++i) if(first.ids[i]!=second.ids[i]) {
                    same=false;report.reason=FreezeReason::Ids;report.failingIndex=static_cast<uint32_t>(i);report.threadId=first.ids[i];break;
                }
                if(same) { success=ops.write(ops.user);if(!success) report.reason=FreezeReason::Write; }
            }
        }
    }
    report.suspended=static_cast<uint32_t>(suspended);
    // Exactly one resume for each successful suspend, preserving prior counts.
    while (suspended) {
        --suspended;
        const auto result = ops.resume(ops.user, handles[suspended]);
        if (result == DWORD(-1) || result == 0) {
            report.reason=FreezeReason::Resume;report.failingIndex=static_cast<uint32_t>(suspended);report.threadId=first.ids[suspended];
            ops.fatal(ops.user);
            // Production fatal cannot return. Only a mock can inspect this POD.
            if(output) *output=report;return false;
        }
        ++report.resumed;
    }
    for (size_t i = 0; i < opened; ++i) ops.close(ops.user, handles[i]);
    if(output) *output=report;
    return success;
}
struct FreezeRetryCallbacks {
    void* user=nullptr;
    void (*pause)(void*,uint32_t)=nullptr;
    void (*retryNotice)(void*,uint32_t,const FreezeReport&)=nullptr;
};
// Startup only. Each retry obtains a completely new inventory and handle set.
// Count/Ids are detected before write is called, so retry never follows a write
// or guard failure. Callbacks execute only after the previous full thaw/close.
bool FreezeStartupRetry(const FreezeOps& ops,uintptr_t firstCall,uintptr_t secondCall,
    size_t firstBytes,size_t secondBytes,FreezeReport& report,uint32_t& attempts,
    const FreezeRetryCallbacks& callbacks,uint32_t maximumAttempts=1) noexcept {
    report={};attempts=0;
    if(!maximumAttempts || maximumAttempts>4 || (maximumAttempts>1 && !callbacks.pause)) return false;
    while(attempts<maximumAttempts) {
        ++attempts;
        if(FreezeAndWrite(ops,firstCall,secondCall,firstBytes,secondBytes,&report)) return true;
        // A thread that refused to suspend (usually one exiting during loading; build 168 lost the whole runtime to this) fails before
        // anything is written and after every suspended thread was resumed, like a changed inventory: retry with a fresh one.
        if((report.reason!=FreezeReason::Count && report.reason!=FreezeReason::Ids && report.reason!=FreezeReason::Suspend) || attempts==maximumAttempts) return false;
        if(callbacks.retryNotice) callbacks.retryNotice(callbacks.user,attempts,report);
        callbacks.pause(callbacks.user,10);
    }
    return false;
}
void LogFreezeFailure(const char* operation,const FreezeReport& report) {
    // Startup worker only, AFTER FreezeAndWrite has returned; never while frozen.
    char message[320];sprintf_s(message,
        "Freeze refusal %s: reason=%s first=%u second=%u opened=%u suspended=%u resumed=%u index=%u tid=%u ip=0x%llx",
        operation,FreezeReasonName(report.reason),report.firstCount,report.secondCount,report.opened,report.suspended,
        report.resumed,report.failingIndex,report.threadId,static_cast<unsigned long long>(report.instruction));Log(message);
}

using QuerySystem = NTSTATUS (NTAPI*)(SYSTEM_INFORMATION_CLASS, PVOID, ULONG, PULONG);
struct FreezeContext {
    QuerySystem query; void* buffer; ULONG bufferBytes; DWORD processId, threadId;
    HANDLE process; PreparedCall calls[2];
    BOOL (WINAPI* flush)(HANDLE, LPCVOID, SIZE_T) = FlushInstructionCache;
    void (*fatal)(void*) = NativeFatal;
};
static_assert(sizeof(SYSTEM_PROCESS_INFORMATION) == 0x100);
static_assert(sizeof(SYSTEM_THREAD_INFORMATION) == 0x50);
bool NativeInventory(void* opaque, ThreadList& result) {
    auto& context = *static_cast<FreezeContext*>(opaque); ULONG length = 0;
    if (context.query(SystemProcessInformation, context.buffer, context.bufferBytes, &length) < 0
        || length > context.bufferBytes || length < sizeof(SYSTEM_PROCESS_INFORMATION)) return false;
    const auto data = static_cast<unsigned char*>(context.buffer);
    for (size_t offset = 0; offset + sizeof(SYSTEM_PROCESS_INFORMATION) <= length;) {
        const auto row = reinterpret_cast<const SYSTEM_PROCESS_INFORMATION*>(data + offset);
        const size_t extent = row->NextEntryOffset ? row->NextEntryOffset : length - offset;
        if (extent < sizeof(*row) || extent > length - offset || extent % alignof(SYSTEM_PROCESS_INFORMATION)) return false;
        if (reinterpret_cast<uintptr_t>(row->UniqueProcessId) == context.processId) {
            if (!row->NumberOfThreads || row->NumberOfThreads > ThreadLimit + 1
                || sizeof(*row) + size_t(row->NumberOfThreads) * sizeof(SYSTEM_THREAD_INFORMATION) > extent) return false;
            const auto threads = reinterpret_cast<const SYSTEM_THREAD_INFORMATION*>(row + 1);
            bool selfFound = false; result.count = 0;
            for (ULONG i = 0; i < row->NumberOfThreads; ++i) {
                const auto tid = reinterpret_cast<uintptr_t>(threads[i].ClientId.UniqueThread);
                if (!tid || tid > MAXDWORD || reinterpret_cast<uintptr_t>(threads[i].ClientId.UniqueProcess) != context.processId) return false;
                if (tid == context.threadId) { if (selfFound) return false; selfFound = true; continue; }
                if (result.count == ThreadLimit) return false;
                result.ids[result.count++] = static_cast<DWORD>(tid);
            }
            // Small bounded insertion sort; no library allocation or callbacks.
            for (size_t i = 1; i < result.count; ++i) {
                const auto id = result.ids[i]; size_t j = i;
                while (j && result.ids[j - 1] > id) { result.ids[j] = result.ids[j - 1]; --j; }
                result.ids[j] = id;
            }
            for (size_t i = 1; i < result.count; ++i) if (result.ids[i] == result.ids[i - 1]) return false;
            return selfFound;
        }
        if (!row->NextEntryOffset) break;
        offset += row->NextEntryOffset;
    }
    return false;
}
HANDLE NativeOpen(void* opaque, DWORD id) {
    const auto& c = *static_cast<FreezeContext*>(opaque);
    HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, id);
    if (thread && (GetProcessIdOfThread(thread) != c.processId || GetThreadId(thread) != id)) { CloseHandle(thread); return nullptr; }
    return thread;
}
DWORD NativeSuspend(void*, HANDLE thread) { return SuspendThread(thread); }
bool NativeInstruction(void*, HANDLE thread, uintptr_t& ip) {
    CONTEXT context{}; context.ContextFlags = CONTEXT_CONTROL;
    if (!GetThreadContext(thread, &context)) return false;
    ip = context.Rip; return true;
}
DWORD ResumeWithPolicy(void* opaque, HANDLE thread, DWORD (*resume)(void*, HANDLE), DWORD (*wait)(void*, HANDLE)) noexcept {
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        const auto result = resume(opaque, thread);
        if (result != DWORD(-1)) return result ? result : DWORD(-1);
        if (wait(opaque, thread) == WAIT_OBJECT_0) return 1; // Exited thread, no suspended execution remains.
    }
    return DWORD(-1); // Fatal at caller, without closing handles/logging.
}
DWORD RawResume(void*, HANDLE thread) { return ResumeThread(thread); }
DWORD WaitExited(void*, HANDLE thread) { return WaitForSingleObject(thread, 0); }
DWORD NativeResume(void* opaque, HANDLE thread) { return ResumeWithPolicy(opaque, thread, RawResume, WaitExited); }
void NativeClose(void*, HANDLE thread) { CloseHandle(thread); }
bool NativeWrite(void* opaque) {
    auto& c = *static_cast<FreezeContext*>(opaque);
    for (const auto& p : c.calls) if (!p.writable || !IsCall(p.call, p.expected)) return false;
    for (const auto& p : c.calls) {
        memcpy(p.call + 1, &p.displacement, sizeof(p.displacement));
        if (!c.flush(c.process, p.call, 5)) {
            // Both old operands were captured before suspension. Restore and
            // synchronize both while frozen; never blindly undo after thaw.
            for (const auto& old : c.calls) memcpy(old.call + 1, &old.originalDisplacement, sizeof(old.originalDisplacement));
            bool restored = true;
            for (const auto& old : c.calls) if (!c.flush(c.process, old.call, 5)) restored = false;
            if (!restored) c.fatal(&c);
            return false;
        }
    }
    return true;
}
bool InstallBothCalls(unsigned char* uploadCall, unsigned char* drawCall) {
    // Allocate relay code, syscall workspace, resolve imports and open handles
    // BEFORE suspending. This routine is never exported for live reinstallation.
    FreezeContext context{};
    context.processId = GetCurrentProcessId(); context.threadId = GetCurrentThreadId(); context.process = GetCurrentProcess();
    const auto module = GetModuleHandleW(L"ntdll.dll");
    const auto procedure = module ? GetProcAddress(module, "NtQuerySystemInformation") : nullptr;
    if (!procedure) return false;
    static_assert(sizeof(procedure) == sizeof(context.query));
    memcpy(&context.query, &procedure, sizeof(procedure));
    context.bufferBytes = 8 * 1024 * 1024;
    context.buffer = VirtualAlloc(nullptr, context.bufferBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!context.buffer) return false;
    // Prefault the bounded workspace before thread suspension.
    memset(context.buffer, 0, context.bufferBytes);
    context.calls[0] = {uploadCall, reinterpret_cast<void*>(originalFactory), 0, 0, 0, false};
    context.calls[1] = {drawCall, reinterpret_cast<void*>(originalSubmit), 0, 0, 0, false};
    void* replacements[]{reinterpret_cast<void*>(&UploadHook), reinterpret_cast<void*>(&SubmissionHook)};
    bool prepared = true;
    for (size_t i = 0; i < 2; ++i) {
        auto& p = context.calls[i];
        if (!IsCall(p.call, p.expected)) { prepared = false; break; }
        memcpy(&p.originalDisplacement, p.call + 1, sizeof(p.originalDisplacement));
        const auto relay = NearbyRelay(reinterpret_cast<uintptr_t>(p.call), replacements[i]);
        if (!relay || !RelativeOffset(reinterpret_cast<uintptr_t>(p.call + 5), reinterpret_cast<uintptr_t>(relay), p.displacement)
            || !VirtualProtect(p.call, 5, PAGE_EXECUTE_READWRITE, &p.protection)) { prepared = false; break; }
        p.writable = true;
    }
    const FreezeOps ops{&context, NativeInventory, NativeOpen, NativeSuspend, NativeInstruction, NativeResume, NativeClose, NativeWrite, NativeFatal};
    FreezeReport report{};
    // A thread that refuses to suspend (for example one that exited between listing and suspending) or a thread list that changed fails before
    // anything is written, after every suspended thread was resumed; those cases are retried a few times with a fresh inventory.
    bool patched = false;
    for (int attempt = 0; prepared && attempt < 4 && !patched; ++attempt) {
        report = {};
        patched = FreezeAndWrite(ops, reinterpret_cast<uintptr_t>(uploadCall), reinterpret_cast<uintptr_t>(drawCall),5,5,&report);
        if (patched) break;
        LogFreezeFailure("render calls",report);
        const auto reason = report.reason;
        if (reason != FreezeReason::Suspend && reason != FreezeReason::Count && reason != FreezeReason::Ids && reason != FreezeReason::Open) break;
        Sleep(10);
    }
    bool protectedAgain = true;
    for (const auto& p : context.calls) if (p.writable) {
        DWORD old; if (!VirtualProtect(p.call, 5, p.protection, &old)) protectedAgain = false;
    }
    VirtualFree(context.buffer, 0, MEM_RELEASE);
    return patched && protectedAgain;
}


#ifdef CHR_FACE_RENDER_STANDALONE
#include "standalone_hooks.inl"
#endif
#ifdef CHR_FACE_RENDER_WORLD
struct WorldFreezeContext {
    FreezeContext native{};
    void* plan=nullptr;
    bool(*writer)(void*) noexcept=nullptr;
};
static_assert(offsetof(WorldFreezeContext,native)==0);
bool WorldWriteFrozen(void* opaque) {auto& c=*static_cast<WorldFreezeContext*>(opaque);return c.writer(c.plan);}
bool WorldFrozenInstaller(void* plan,bool(*writer)(void*) noexcept,uintptr_t address,size_t bytes) noexcept {
    if(!plan||!writer||!address||bytes!=5)return false;
    WorldFreezeContext c{};c.plan=plan;c.writer=writer;
    c.native.process=GetCurrentProcess();c.native.processId=GetCurrentProcessId();c.native.threadId=GetCurrentThreadId();
    const auto query=GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"NtQuerySystemInformation");if(!query)return false;
    memcpy(&c.native.query,&query,sizeof(query));c.native.bufferBytes=8*1024*1024;
    c.native.buffer=VirtualAlloc(nullptr,c.native.bufferBytes,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);if(!c.native.buffer)return false;
    memset(c.native.buffer,0,c.native.bufferBytes);
    const FreezeOps ops{&c,NativeInventory,NativeOpen,NativeSuspend,NativeInstruction,NativeResume,NativeClose,WorldWriteFrozen,NativeFatal};
    // The game starts and ends threads while loading; a changed thread set between the two inventories refuses the write, so retry a
    // few times (the invisible-Tarnished launches were this refusal).
    FreezeReport report{};bool result=false;
    for(int attempt=0;attempt<8&&!result;++attempt){
        report={};memset(c.native.buffer,0,c.native.bufferBytes);
        result=FreezeAndWrite(ops,address,0,bytes,0,&report);
        if(result)break;
        LogFreezeFailure("world appearance",report);
        const auto reason=report.reason;
        if(reason!=FreezeReason::Suspend&&reason!=FreezeReason::Count&&reason!=FreezeReason::Ids&&reason!=FreezeReason::Open)break;
        Sleep(20+attempt*20);
    }
    VirtualFree(c.native.buffer,0,MEM_RELEASE);return result;
}
#endif
bool PrepareBatch() noexcept {
#ifdef CHR_FACE_RENDER_MAPPED_ARENA
    if (!mappedArena.prepare(MappedProbeBytes)) return false;
#endif
    UploadRequest requests[UploadCount];
    for (auto& request : requests) request = {chr_face_source::kPositionBytes, sizeof(chr_face_source::kPositionBytes)};
    return uploads.prepare(requests, UploadCount);
}
#ifdef CHR_FACE_RENDER_GENERAL
#ifdef CHR_FACE_RENDER_STYLE_VARIANTS
constexpr size_t StylePayloadReadLimit(uint32_t family) noexcept {
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
    if(family==4)return 8u*1024u*1024u;
#else
    (void)family;
#endif
    return 4u*1024u*1024u;
}
bool LoadStyleContexts(const std::wstring& package) noexcept {
    try {
        for(const auto& record:chr_style_variants::kRecords) {
            std::wstring name=record.name;
            for(auto& c:name) if(c>=L'A' && c<=L'Z') c=static_cast<wchar_t>(c-L'A'+L'a');
            if(!HashMatches((package+L"\\mod\\parts\\"+name+L".partsbnd.dcx").c_str(),record.binderSha256)) return false;
            if(!record.meshCount) continue;
            auto& handle=
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
                record.family==4?generalBeardStyles[record.selector]:
#endif
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
                record.family==5?generalAccessoryStyles[record.selector]:
#endif
#ifdef CHR_FACE_RENDER_EYES
                record.family==2?generalEyeContext:
#endif
                (record.family==3?generalBrowStyles[record.selector]:generalLashStyles[record.selector]);
            if(handle) return false;
            std::wstring filename;for(const char* c=record.payloadFile;*c;++c) filename+=static_cast<wchar_t>(*c);
            const auto path=package+L"\\natives\\styles\\"+filename;
            HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(file==INVALID_HANDLE_VALUE) return false;
            LARGE_INTEGER size{};
            if(!GetFileSizeEx(file,&size) || size.QuadPart<=0 || uint64_t(size.QuadPart)>StylePayloadReadLimit(record.family)) { CloseHandle(file);return false; }
            std::vector<uint8_t> bytes;
            try { bytes.resize(static_cast<size_t>(size.QuadPart)); } catch(...) { CloseHandle(file);return false; }
            DWORD count=0;const bool copied=ReadFile(file,bytes.data(),static_cast<DWORD>(bytes.size()),&count,nullptr) && count==bytes.size();
            CloseHandle(file);
            if(!copied || ChrFaceGenStyleCreateV1(1,record.family,record.selector,bytes.data(),bytes.size(),&handle)) return false;
        }
        generalBrowContext=generalBrowStyles[3];generalLashContext=generalLashStyles[2];
        return generalBrowContext && generalLashContext;
    } catch(...) { return false; }
}
#endif
#ifdef CHR_FACE_RENDER_LASHES
bool LoadLashContext(const std::wstring& package) noexcept {
    try {
        if(generalLashContext || !HashMatches((package+L"\\mod\\parts\\fg_a_7002.partsbnd.dcx").c_str(),
            "89df6adf168b96aba5bbd4c8b780a245b142d5b9a30c62ac37c40d3a0dc9795f")) return false;
        const auto path=package+L"\\natives\\lash-runtime-data.bin";
        HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER size{};
        if(!GetFileSizeEx(file,&size) || size.QuadPart!=2880612) { CloseHandle(file);return false; }
        std::vector<uint8_t> data;
        try { data.resize(2880612); } catch(...) { CloseHandle(file);return false; }
        DWORD count=0;const bool copied=ReadFile(file,data.data(),static_cast<DWORD>(data.size()),&count,nullptr) && count==data.size();
        CloseHandle(file);
        return copied && ChrFaceGenLashCreateV1(ChrFaceGenLashSchemaV1,data.data(),data.size(),&generalLashContext)==0;
    } catch(...) { return false; }
}
#endif
#ifdef CHR_FACE_RENDER_BROWS
bool LoadBrowContext(const std::wstring& package) noexcept {
    try {
        if(generalBrowContext || !HashMatches((package+L"\\mod\\parts\\fg_a_2003.partsbnd.dcx").c_str(),
            "ca62e4b918cd12d18d36091c8b3a9f632db4e8a804b9d588c90867316e419c14")) return false;
        const auto path=package+L"\\natives\\brow-runtime-data.bin";
        HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER size{};
        if(!GetFileSizeEx(file,&size) || size.QuadPart!=992648) { CloseHandle(file);return false; }
        std::vector<uint8_t> data;
        try { data.resize(992648); } catch(...) { CloseHandle(file);return false; }
        DWORD count=0;const bool copied=ReadFile(file,data.data(),static_cast<DWORD>(data.size()),&count,nullptr) && count==data.size();
        CloseHandle(file);
        return copied && ChrFaceGenBrowCreateV1(ChrFaceGenBrowSchemaV1,data.data(),data.size(),&generalBrowContext)==0;
    } catch(...) { return false; }
}
#endif
#ifdef CHR_FACE_RENDER_HAIR_STYLES
bool LoadHairResources(const std::wstring& package) noexcept {
    try {
        for(const auto& record:chr_hair_styles::kRecords) {
            std::wstring name=record.name;
            for(auto& c:name) if(c>=L'A' && c<=L'Z') c=static_cast<wchar_t>(c-L'A'+L'a');
            if(!HashMatches((package+L"\\mod\\parts\\"+name+L".partsbnd.dcx").c_str(),record.binderSha256)) return false;
        }
        return true;
    } catch(...) { return false; }
}
#endif
#ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
bool LoadAppearanceContexts(const std::wstring& package,const uint8_t* coefficients,size_t coefficientBytes) noexcept {
    // Startup worker only; each CPU context independently copies/hashes both payloads.
    try {
        if(!HashMatches((package+L"\\mod\\parts\\fg_a_3000.partsbnd.dcx").c_str(),
            "0ae443c684ca843ac8c300504a88e1535a7e973287da8814c1732db1f1319ee5")) return false;
        for(const auto& record:chr_appearance::kBodies) {
            std::wstring name=record.name;
            for(auto& c:name) if(c>=L'A' && c<=L'Z') c=static_cast<wchar_t>(c-L'A'+L'a');
            if(!HashMatches((package+L"\\mod\\parts\\"+name+L".partsbnd.dcx").c_str(),record.binderSha256)) return false;
        }
        for(const auto& record:chr_appearance::kFaces) {
            const auto index=FaceTemplateIndex(record.selector);
            if(index>=18 || generalFaceTemplates[index]) return false;
            std::wstring name=record.name;
            for(auto& c:name) if(c>=L'A' && c<=L'Z') c=static_cast<wchar_t>(c-L'A'+L'a');
            if(!HashMatches((package+L"\\mod\\parts\\"+name+L".partsbnd.dcx").c_str(),record.binderSha256)) return false;
            std::wstring filename;for(const char* c=record.payloadFile;*c;++c) filename.push_back(static_cast<wchar_t>(*c));
            const auto path=package+L"\\natives\\faces\\"+filename;
            HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(file==INVALID_HANDLE_VALUE) return false;
            LARGE_INTEGER size{};
            if(!GetFileSizeEx(file,&size) || size.QuadPart<=0 || size.QuadPart>2*1024*1024) { CloseHandle(file);return false; }
            std::vector<uint8_t> data;
            try { data.resize(static_cast<size_t>(size.QuadPart)); } catch(...) { CloseHandle(file);return false; }
            DWORD count=0;const bool copied=ReadFile(file,data.data(),static_cast<DWORD>(data.size()),&count,nullptr) && count==data.size();
            CloseHandle(file);if(!copied) return false;
            generalFaceTemplates[index]=FaceTemplateCpuContext::Create(record.selector,data.data(),data.size(),coefficients,coefficientBytes);
            if(!generalFaceTemplates[index]) return false;
        }
        for(const auto& context:generalFaceTemplates) if(!context) return false;
        return true;
    } catch(...) { return false; }
}
#endif
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
bool LoadCosmeticResources(const std::wstring& package) noexcept {
    try {
        for(const auto& record:chr_cosmetic_resources::kResources) {
            std::wstring name=record.partName;
            for(auto& c:name) if(c>=L'A' && c<=L'Z') c=static_cast<wchar_t>(c-L'A'+L'a');
            if(!HashMatches((package+L"\\mod\\parts\\"+name+L".partsbnd.dcx").c_str(),record.binderSha256)) return false;
        }
        for(uint32_t selector:{1u,2u,10u}) if(!generalAccessoryStyles[selector]) return false;
        return true;
    } catch(...) { return false; }
}
#endif
bool LoadGeneralContext(const std::wstring& package) noexcept {
    // Startup worker only. The CPU adapter hashes its own copy before accepting
    // the exact schema/payload; unrecognized data never reaches native hooks.
    try {
        const auto path = package + L"\\natives\\face-runtime-data.bin";
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER size{};
        if (!GetFileSizeEx(file, &size) || size.QuadPart != 1945936) { CloseHandle(file); return false; }
        std::vector<uint8_t> data;
        try { data.resize(1945936); } catch (...) { CloseHandle(file); return false; }
        DWORD read = 0;
        const bool copied = ReadFile(file, data.data(), static_cast<DWORD>(data.size()), &read, nullptr) && read == data.size();
        CloseHandle(file);
        return copied
#ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
            && LoadAppearanceContexts(package,data.data(),data.size())
#else
            && PrepareGeneralContext(data.data(), data.size())
#endif
#ifdef CHR_FACE_RENDER_STYLE_VARIANTS
            && LoadStyleContexts(package)
#else
#ifdef CHR_FACE_RENDER_BROWS
            && LoadBrowContext(package)
#endif
#ifdef CHR_FACE_RENDER_LASHES
            && LoadLashContext(package)
#endif
#endif
#ifdef CHR_FACE_RENDER_HAIR_STYLES
            && LoadHairResources(package)
#endif
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
            && LoadCosmeticResources(package)
#endif
            ;
    } catch (...) { return false; }
}
#endif
[[maybe_unused]] DWORD WINAPI Initialize(void*) {
    wchar_t path[32768];
    if (!GetModuleFileNameW(nullptr, path, 32768) || !HashMatches(path, ExeHash)) {
        Log("Refused: executable hash mismatch"); return 0;
    }
    if (!GetModuleFileNameW(ownModule, path, 32768)) return 0;
    std::wstring package(path);
    const auto slash = package.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return 0;
    package.resize(slash);
    const auto parent = package.find_last_of(L"\\/");
    if (parent == std::wstring::npos) return 0;
    package.resize(parent);
#ifdef CHR_WORLD_TORSO_CARRIER
    {bool accepted=HashMatches((package+L"/mod/regulation.bin").c_str(),chr_world_config::TorsoRegulationSha256);
#ifdef CHR_WORLD_CONFIG_EXTRA_REGULATION
        // Additional exact regulation files approved by the private configuration (e.g. armor sets added to the same base).
        for(const char* sha:chr_world_config::TorsoRegulationExtraSha256)if(!accepted)accepted=HashMatches((package+L"/mod/regulation.bin").c_str(),sha);
#endif
        if(!accepted){Log("Refused: torso carrier regulation differs");return 0;}
    }
    for(const auto& asset:chr_world_config::TorsoAssets)if(!HashMatches((package+asset.path).c_str(),asset.sha)){
        Log("Refused: torso carrier resource missing or changed");return 0;
    }
#endif
    if (!HashMatches((package + L"\\mod\\parts\\fg_a_0100.partsbnd.dcx").c_str(), BinderHash)) {
        Log("Refused: packaged FG_A_0100 binder is missing or differs from original-position source"); return 0;
    }
#ifdef CHR_FACE_RENDER_GENERAL
    if(!chr::release::LoadAppearanceReference((package+L"\\natives\\appearance-reference.bin").c_str())) {
        Log("Refused: generated appearance reference missing or changed");return 0;
    }
#endif
    if (terminalDisabled.load(std::memory_order_acquire) || !PrepareBatch()) {
        Log("Refused: terminal disable or source preparation failed"); return 0;
    }
    base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    originalFactory = reinterpret_cast<BufferFactory>(base + FactoryRva);
    originalSubmit = reinterpret_cast<Submit>(base + SubmitRva);
    originalBind = reinterpret_cast<Bind>(base + 0x12c620);
    auto uploadCall = reinterpret_cast<unsigned char*>(base + UploadCall);
    auto drawCall = reinterpret_cast<unsigned char*>(base + DrawCall);
    constexpr unsigned char factoryEntry[]{0x40,0x53,0x48,0x83,0xec,0x40,0x48,0x8b,0x84,0x24,0x88,0x00,0x00,0x00,0x4d,0x8b};
    constexpr unsigned char submitEntry[]{0x40,0x53,0x55,0x56,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x81,0xec,0x20};
    if (!IsCall(uploadCall, reinterpret_cast<void*>(originalFactory)) || !IsCall(drawCall, reinterpret_cast<void*>(originalSubmit))) {
        Log("Refused: pinned call instruction/targets differ"); return 0;
    }
    if (memcmp(reinterpret_cast<void*>(originalFactory), factoryEntry, sizeof(factoryEntry)) ||
        memcmp(reinterpret_cast<void*>(originalSubmit), submitEntry, sizeof(submitEntry)) ||
        !BinderEntryMatches(reinterpret_cast<const unsigned char*>(originalBind),
            reinterpret_cast<uintptr_t>(originalBind), base)) {
        Log("Refused: pinned factory, submission or binder entry differs"); return 0;
    }
    HMODULE pinned;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&UploadHook), &pinned)) { Log("Refused: module pin failed"); return 0; }
    // Installation is invoked once by the startup loader, never from an export.
    // On partial failure installed stays false; any installed wrapper passes through.
    if (!InstallBothCalls(uploadCall, drawCall)) {
        Log("Refused: call installation failed; diagnostic remains disabled"); return 0;
    }
#ifdef CHR_FACE_RENDER_GENERAL
    if (!LoadGeneralContext(package)) { Log("Refused: general Type A CPU dataset missing, damaged or unsupported"); return 0; }
#endif
#ifdef CHR_FACE_RENDER_STANDALONE
    if (!InstallLifecycleHooks()) {
        char failure[192];
        sprintf_s(failure, "Refused: lifecycle hook installation failed at %s; rendering remains disabled",
            StandaloneInstallStageName());
        Log(failure); return 0;
    }
#endif
#ifdef CHR_FACE_RENDER_WORLD
    if(!PrepareWorldController() || !InstallWorldHooks()) {
        Log("Refused: world appearance initialization or guarded native hook installation failed"); return 0;
    }
#endif
    installed.store(true, std::memory_order_release);
#if defined(CHR_FACE_RENDER_WORLD) && defined(CHR_WORLD_STARTER_WEAPONS)
    // Build 205: the game code patches (Deep of Night gates, Everdark setter, enemy scaling, hero sound banks) go in at startup; the hero
    // sound bank is loaded before the first world frame, where 204 installed them (log: loads=0).
    chr::world::starter::EnsureOfflineModes(base);
    chr::world::starter::StartEarly(base);
#endif
#ifdef CHR_FACE_RENDER_STANDALONE
#ifdef CHR_FACE_RENDER_GENERAL
#ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
#ifdef CHR_FACE_RENDER_WORLD
    Log("Installed: qualified local Tarnished world hooks and confirmed appearance save controller; actual world render acknowledgement required");
#else
    Log("Installed: automatic human appearance variants; Type A/B and18 face templates; position streams only; no appearance saving");
#endif
#else
    Log("Installed: automatic Type A general geometry test; position streams only; no appearance saving");
#endif
#else
    Log("Installed: automatic editor lifetime hooks; Type A Warrior brow only; no timed activation or appearance saving");
#endif
#else
    Log("Installed: startup-only immutable face-position diagnostic; explicit fresh-owner registration required; disable before leaving editor; no unload");
#endif
    // Low-frequency diagnostics on this startup worker only. No engine calls.
    for (unsigned i = 0; i < 360 && !terminalDisabled.load(std::memory_order_acquire); ++i) {
        const auto state = uploads.state();
        if (state == UploadState::Ready || state == UploadState::Failed || state == UploadState::Rejected) {
            char message[160];
            sprintf_s(message, "Upload state=%u; attempted=%llu; trigger-count=%u; gate-rejected=%u",
                static_cast<unsigned>(state), static_cast<unsigned long long>(uploads.attemptedCount()),
                uploadTriggers.load(), uploadGateRejected.load());
            Log(message);
#ifdef CHR_FACE_RENDER_MAPPED_ARENA
            LogMappedProbe();
#endif
#ifdef CHR_FACE_RENDER_STANDALONE
            if (state != UploadState::Ready || !PrepareStandalonePool()) {
                terminalDisabled.store(true, std::memory_order_release); StandaloneDisable();
                Log("Refused: retained helper pool preparation failed"); return 0;
            }
#ifdef CHR_FACE_RENDER_GENERAL
#ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
#ifdef CHR_FACE_RENDER_WORLD
            Log("Ready: human appearance editor and one-slot Roundtable appearance bridge; worker-only sidecar I/O; no saving until verified Finish and world position bind");
#else
            Log("Ready: automatic human appearance variants; Type A/B and18 face templates;200ms stable-input settling; retained last completed shape;512MiB arena with immutable geometry cache; no normal/attachment updates or saving");
#endif
#else
            Log("Ready: automatic general geometry renderer; Type A Warrior resource selection;200ms stable-input settling; retained last completed shape;64MiB immutable arena; no normal/attachment updates or saving");
#endif
            ULONGLONG nextGeneralLog = GetTickCount64() + 10000;
#else
            Log("Ready: automatic brow renderer; 32 retained preview generations, no reuse; requires in-game verification");
#endif
            while (!terminalDisabled.load(std::memory_order_acquire)) {
#ifdef CHR_FACE_RENDER_GENERAL
                ProcessGeneralFaceWork();
#ifdef CHR_FACE_RENDER_THUMBNAILS
                ProcessThumbnailWork();
                FlushThumbnailState();
#endif
#ifdef CHR_FACE_RENDER_WORLD
                ProcessWorldWork();
                WorldSlotStep();
                worldController->WorkerStep();
                WorldPresetWorker();
                FlushWorldState();
#endif
#ifdef CHR_FACE_RENDER_THUMBNAIL_OBSERVE
                FlushThumbnailObservations();
#endif
                Sleep(10);
                if (GetTickCount64() < nextGeneralLog) continue;
                nextGeneralLog = GetTickCount64() + 10000;
#ifdef CHR_FACE_RENDER_EYE_SUBMISSION
                FlushEyeSubmissionCensus();
#ifdef CHR_FACE_RENDER_WORLD_EYE_TRANSFORM
                FlushWorldEyeTransform();
#endif
#endif
#else
                Sleep(10000);
#endif
                if (LogStandaloneState()) { Log("Automatic rendering disabled; restart the isolated test after reviewing the log"); return 0; }
            }
            // Do not lose the terminal event between periodic status intervals.
            LogStandaloneState();
            Log("Automatic rendering stopped; terminal status recorded above; restart the isolated test after reviewing the log");
#endif
            return 0;
        }
        Sleep(500);
    }
    Log("Upload monitor ended; consult exported status; no fallback thread invocation attempted");
    return 0;
}
} // namespace

extern "C" __declspec(dllexport) uint32_t ChrRenderRegister(void* avatar, uint32_t slot) {
#ifdef CHR_FACE_RENDER_STANDALONE
    (void)avatar; (void)slot;
    return 7; // Only native creator ownership admits previews in this variant.
#else
    if (!installed.load(std::memory_order_acquire) || terminalDisabled.load(std::memory_order_acquire)) return 2;
    if (uploads.state() != UploadState::Ready) return 3;
    if (registering.test_and_set(std::memory_order_acquire)) return 6;
    struct Unlock { ~Unlock() { registering.clear(std::memory_order_release); } } unlock;
    Identity identity{};
    if (!Snapshot(avatar, slot, identity)) { registerRejected.fetch_add(1); return 4; }
#ifdef CHR_FACE_RENDER_PALETTE
    uint8_t initialValue = 0;
    const auto initialInput = ReadPaletteInput(identity.avatar, initialValue);
    if (initialInput == InputResult::Unstable) { inputUnstable.fetch_add(1); return 6; }
    if (initialInput == InputResult::Fingerprint) inputFingerprintRejected.fetch_add(1);
    if (initialInput == InputResult::Fault) inputFaults.fetch_add(1);
    if (initialInput != InputResult::Ok || !PrivateBufferReady(uploads.publishedBuffer(0))) {
        registerRejected.fetch_add(1); return 4;
    }
    auto* retained = palette.load(std::memory_order_acquire);
    if (!retained) {
        retained = new (std::nothrow) PaletteSelection(uploads.publishedBuffer(0), PaletteBytes, &BindingHook);
        if (!retained) { registerRejected.fetch_add(1); return 4; }
        palette.store(retained, std::memory_order_release);
        if (terminalDisabled.load(std::memory_order_acquire)) { retained->Disable(); return 2; }
    }
#endif
    for (auto& r : registrations) {
        const auto state = r.state.load(std::memory_order_acquire);
        if (state == 2 && Equal(identity, r.identity)) return 1;
        // No model/address reuse across a different generation, even if a slot remains free.
        if (state && (identity.model == r.identity.model || identity.avatar == r.identity.avatar)) return 4;
    }
    for (size_t i = 0; i < SlotCount; ++i) {
        auto& r = registrations[i]; uint32_t empty = 0;
        if (!r.state.compare_exchange_strong(empty, 1, std::memory_order_acq_rel)) continue;
        claimed.fetch_add(1, std::memory_order_relaxed);
        r.identity = identity;
#ifdef CHR_FACE_RENDER_PALETTE
        SourceBinding sources[PaletteMeshes];
        for (size_t mesh = 0; mesh < PaletteMeshes; ++mesh) {
            const auto& source = SourceMeshes[13 + mesh];
            const auto& m = identity.meshes[13 + mesh];
            sources[mesh] = {source.meshIndex, source.vertexCount, source.sourceByteOffset, 0,
                reinterpret_cast<void*>(m.mesh), reinterpret_cast<void*>(m.streams[0].record)};
        }
        const bool prepared = retained->PrepareOwner(static_cast<uint32_t>(i), PaletteKey(identity, i), sources);
#else
        r.patch.bind = &BindingHook;
        r.patch.count = MeshCount;
        for (size_t mesh = 0; mesh < MeshCount; ++mesh) {
            const auto& s = SourceMeshes[mesh];
            const auto& m = identity.meshes[mesh];
            r.patch.bindings[mesh] = {reinterpret_cast<void*>(m.mesh), reinterpret_cast<void*>(m.streams[0].record),
                s.sourceByteOffset, 0, uploads.publishedBuffer(i), static_cast<uint32_t>(sizeof(chr_face_source::kPositionBytes)),
                s.targetByteOffset, s.vertexCount};
        }
#endif
        Identity recheck{};
        if (!Snapshot(avatar, slot, recheck) || !Equal(identity, recheck)
#ifdef CHR_FACE_RENDER_PALETTE
            || !prepared || !ObservePaletteInput(identity.avatar, initialValue)
            || !Snapshot(avatar, slot, recheck) || !Equal(identity, recheck)
            || !PrivateBufferReady(uploads.publishedBuffer(0))
#else
            || !PrivateBufferReady(uploads.publishedBuffer(i)) || !Enable(r.patch)
#endif
            || terminalDisabled.load(std::memory_order_acquire)) {
#ifdef CHR_FACE_RENDER_PALETTE
            retained->RetireOwner(static_cast<uint32_t>(i));
            r.state.store(3, std::memory_order_release);
#else
            r.patch.enabled.store(false, std::memory_order_release); r.state.store(3, std::memory_order_release);
#endif
            registerRejected.fetch_add(1); return 4;
        }
        r.state.store(2, std::memory_order_release); registered.fetch_add(1, std::memory_order_relaxed);
        return 0;
    }
    return 5;
#endif
}
extern "C" __declspec(dllexport) void ChrRenderDisable() {
    terminalDisabled.store(true, std::memory_order_release);
#ifdef CHR_FACE_RENDER_STANDALONE
    StandaloneDisable();
#endif
#ifdef CHR_FACE_RENDER_PALETTE
    if (auto* retained = palette.load(std::memory_order_acquire)) retained->Disable();
#else
    for (auto& r : registrations) r.patch.enabled.store(false, std::memory_order_release);
#endif
}
struct DiagnosticStatus {
    uint32_t structBytes, version, installed, terminalDisabled, uploadState, registered, claimed;
    uint32_t uploadTriggers, uploadGateRejected, drawCalls, eligibleDraws, injectedDraws, ownerRejected, registerRejected;
    uint32_t positionBinds;
};
static_assert(sizeof(DiagnosticStatus) == 60);
extern "C" __declspec(dllexport) uint32_t ChrRenderStatus(void* output, uint32_t bytes) {
    if (!output || bytes != sizeof(DiagnosticStatus)) return 0;
    const DiagnosticStatus status{sizeof(DiagnosticStatus), 1, installed.load(), terminalDisabled.load(),
        static_cast<uint32_t>(uploads.state()), registered.load(), claimed.load(), uploadTriggers.load(),
        uploadGateRejected.load(), drawCalls.load(), eligibleDraws.load(), injectedDraws.load(), ownerRejected.load(), registerRejected.load(), positionBinds.load()};
    __try { memcpy(output, &status, sizeof(status)); return 1; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
#ifdef CHR_FACE_RENDER_PALETTE
// Optional diagnostic-only extension; existing 60-byte status remains unchanged.
struct PaletteDiagnosticStatus {
    uint32_t structBytes, version, anchorValue, stateCount;
    uint32_t unstable, fingerprintRejected, faults;
    uint32_t values[SlotCount], counts[SlotCount];
};
static_assert(sizeof(PaletteDiagnosticStatus) == 60);
extern "C" __declspec(dllexport) uint32_t ChrRenderPaletteStatus(void* output, uint32_t bytes) {
    if (!output || bytes != sizeof(PaletteDiagnosticStatus)) return 0;
    PaletteDiagnosticStatus status{sizeof(PaletteDiagnosticStatus), 1, chr_face_source::kAnchorValue,
        static_cast<uint32_t>(PaletteStates), inputUnstable.load(), inputFingerprintRejected.load(), inputFaults.load(), {}, {}};
    for (size_t i = 0; i < SlotCount; ++i) { status.values[i] = selectedValues[i].load(); status.counts[i] = selectionCounts[i].load(); }
    __try { memcpy(output, &status, sizeof(status)); return 1; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
#endif
#ifndef CHR_FACE_RENDER_RUNTIME_TEST
BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        ownModule = instance;
        HANDLE worker = CreateThread(nullptr, 0, Initialize, nullptr, 0, nullptr);
        if (worker) CloseHandle(worker);
    }
    return TRUE;
}
#else
namespace {
unsigned checks = 0, factoryCalls = 0, extraCalls = 0, submissionCalls = 0, nativeBinds = 0;
uint32_t expectedBindOffset = SourceMeshes[0].targetByteOffset;
uint8_t mockStatus = 0;
alignas(16) unsigned char gpuWrappers[4][0x30]{};
void CheckAt(const char* file,unsigned line,bool ok) {
    ++checks;if(!ok) { fprintf(stderr,"FAIL %u at %s:%u\n",checks,file,line);ExitProcess(1); }
}
#define Check(...) CheckAt(__FILE__,__LINE__,(__VA_ARGS__))
template<class T> void Put(void* where, size_t offset, T value) { memcpy(static_cast<unsigned char*>(where) + offset, &value, sizeof(value)); }
struct Fixture {
    alignas(16) unsigned char avatar[0xb60]{}, assembly[0x3b0]{}, part[0x150]{}, model[0x700]{};
#ifdef CHR_FACE_RENDER_PALETTE
    alignas(16) unsigned char bodyPart[0x150]{}, bodyModel[0x700]{};
#endif
    alignas(16) unsigned char resource[0x340]{}, meshes[MeshCount * 0x60]{}, streams[MeshCount * 2 * 0x40]{}, wrapper[0x30]{};
#ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
    alignas(16) unsigned char bodyResource[0x340]{};
    alignas(16) unsigned char beardPart[0x150]{},beardModel[0x700]{},beardResource[0x340]{};
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
    alignas(16) unsigned char beardMeshes[4*0x60]{},beardStreams[8*0x40]{},beardWrapper[0x30]{};
    uint32_t beardIndices[4][2]{};wchar_t beardName[10]{};unsigned char beardAlignmentPad[12]{};
#endif
#endif
    uint32_t indices[MeshCount][2]{};
#ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
    void SetBeard(uint32_t selector,bool loaded=false) {
        Put(avatar,0x258+0x1c,selector);Put(avatar,0x870+0x1c,selector);
        Put(assembly,0x108,loaded?beardPart:nullptr);
        memset(beardPart,0,sizeof(beardPart));memset(beardModel,0,sizeof(beardModel));memset(beardResource,0,sizeof(beardResource));
        if(!loaded) return;
        Put(beardPart,0x148,28u);Put(beardPart,0x10,beardModel);
        Put(beardModel,0,base+0x2c932b8);Put(beardModel,0x70,beardResource);Put(beardModel,0x78,uintptr_t{0});
        Put(beardModel,0x6b8,L"FG_A_3000");Put(beardModel,0x6c8,uint64_t{9});Put(beardModel,0x6d0,uint64_t{9});
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
        const auto* record=FindStyle(4,selector);Check(record&&record->meshCount<=4);
        memcpy(beardName,record->name,sizeof(beardName));Put(beardModel,0x6b8,beardName);
        Put(beardResource,0xa8,record->meshCount);Put(beardResource,0xb0,beardMeshes);Put(beardResource,0x298,beardStreams);
        memset(beardMeshes,0,sizeof(beardMeshes));memset(beardStreams,0,sizeof(beardStreams));
        Put(beardWrapper,0x20,uintptr_t{0xcba987});
        for(size_t i=0;i<record->meshCount;++i){const auto& mesh=record->meshes[i];Put(beardWrapper,0x28,mesh.wrapperBytes);
            Put(beardMeshes,i*0x60+0x1a,uint16_t{2});Put(beardMeshes,i*0x60+0x28,beardIndices[i]);
            for(size_t j=0;j<2;++j){beardIndices[i][j]=static_cast<uint32_t>(2*i+j);const auto start=(2*i+j)*0x40;
                Put(beardStreams,start+8,j?mesh.secondaryStride:12u);Put(beardStreams,start+12,0u);
                Put(beardStreams,start+16,beardWrapper);Put(beardStreams,start+24,j?mesh.secondaryOffset:mesh.sourceOffset);
            }
        }
#endif
    }
    void SetAppearance(uint32_t bodyType,uint32_t wholeSelector) {
        SetBeard(bodyType?0u:1u
#ifdef CHR_FACE_RENDER_BEARD_VARIANTS
            ,true
#endif
        );
        const auto* face=FindFaceTemplate(FaceTemplateSelector(wholeSelector));
        const auto* body=FindBodyShape(bodyType,BodyShapeSelector(wholeSelector));Check(face && body);
        memset(meshes,0,sizeof(meshes));memset(streams,0,sizeof(streams));memset(indices,0,sizeof(indices));
        Put(avatar,0x37c,static_cast<uint8_t>(bodyType?0:1));Put(avatar,0xa9c,0u);
        Put(avatar,0x258+0x0c,wholeSelector);Put(avatar,0x870+0x0c,wholeSelector);
        Put(bodyPart,0x148,1u);Put(bodyModel,0x70,bodyResource);Put(bodyModel,0x78,uintptr_t{0});
        Put(bodyModel,0x6b8,body->name);Put(bodyModel,0x6c8,uint64_t{9});Put(bodyModel,0x6d0,uint64_t{9});
        Put(model,0x6b8,face->name);Put(model,0x6c8,uint64_t{9});Put(model,0x6d0,uint64_t{9});
        Put(resource,0xa8,face->meshCount);
        for(uint32_t i=0;i<face->meshCount;++i) {
            const auto& spec=face->meshes[i];Put(wrapper,0x28,spec.wrapperBytes);
            Put(meshes,i*0x60+0x1a,static_cast<uint16_t>(spec.streamCount));Put(meshes,i*0x60+0x28,indices[i]);
            for(uint32_t j=0;j<spec.streamCount;++j) {
                indices[i][j]=spec.streamIndex[j];const auto start=spec.streamIndex[j]*0x40;
                Put(streams,start+8,spec.stride[j]);Put(streams,start+12,0u);Put(streams,start+16,wrapper);Put(streams,start+24,spec.offset[j]);
            }
        }
    }
#endif
#ifdef CHR_FACE_RENDER_BROWS
    uint64_t browAlignmentPad{};
    alignas(16) unsigned char browPart[0x150]{},browModel[0x700]{},browResource[0x340]{},
        browMeshes[2*0x60]{},browStreams[4*0x40]{},browWrapper[0x30]{};
    uint32_t browIndices[2][2]{};
#endif
#ifdef CHR_FACE_RENDER_LASHES
    alignas(16) unsigned char lashPart[0x150]{},lashModel[0x700]{},lashResource[0x340]{},
        lashMesh[0x60]{},lashStreams[2*0x40]{},lashWrapper[0x30]{};
    uint32_t lashIndices[2]{};uint64_t lashAlignmentPad{};
#endif
#ifdef CHR_FACE_RENDER_EYES
    alignas(16) unsigned char eyePart[0x150]{},eyeModel[0x700]{},eyeResource[0x340]{},
        eyeMeshes[2*0x60]{},eyeStreams[4*0x40]{},eyeWrapper[0x30]{};
    uint32_t eyeIndices[2][2]{};
    void SetEyes() {
        Put(assembly,0xf0,eyePart);Put(eyePart,0x10,eyeModel);Put(eyePart,0x148,25u);
        Put(eyeModel,0,base+0x2c932b8);Put(eyeModel,0x70,eyeResource);Put(eyeModel,0x78,uintptr_t{0});
        Put(eyeModel,0x6b8,L"FG_A_1500");Put(eyeModel,0x6c8,uint64_t{9});Put(eyeModel,0x6d0,uint64_t{9});
        Put(eyeResource,0xa8,2u);Put(eyeResource,0xb0,eyeMeshes);Put(eyeResource,0x298,eyeStreams);
        Put(eyeWrapper,0x20,uintptr_t{0x987654});Put(eyeWrapper,0x28,103840u);
        constexpr uint32_t offsets[2][2]{{24224,31152},{76128,83056}};
        for(size_t i=0;i<2;++i) {
            Put(eyeMeshes,i*0x60+0x1a,uint16_t{2});Put(eyeMeshes,i*0x60+0x28,eyeIndices[i]);
            for(size_t j=0;j<2;++j) {
                eyeIndices[i][j]=static_cast<uint32_t>(i*2+j);const auto start=(i*2+j)*0x40;
                Put(eyeStreams,start+8,j?36u:12u);Put(eyeStreams,start+12,0u);Put(eyeStreams,start+16,eyeWrapper);Put(eyeStreams,start+24,offsets[i][j]);
            }
        }
    }
#endif
#ifdef CHR_FACE_RENDER_HAIR_STYLES
    alignas(16) unsigned char hairPart[0x150]{},hairModel[0x700]{},hairResource[0x340]{};
    wchar_t hairName[10]{};
    void SetHair(uint32_t selector) {
        const auto* record=FindHairStyle(selector);Check(record!=nullptr);
        memcpy(hairName,record->name,sizeof(hairName));
        Put(avatar,0x258+0x10,selector);Put(avatar,0x870+0x10,selector);
        Put(assembly,0x58,hairPart);Put(hairPart,0x10,hairModel);Put(hairPart,0x148,uint32_t{6});
        Put(hairModel,0,base+0x2c932b8);Put(hairModel,0x70,hairResource);Put(hairModel,0x78,uintptr_t{0});
        Put(hairModel,0x6b8,hairName);Put(hairModel,0x6c8,uint64_t{9});Put(hairModel,0x6d0,uint64_t{9});
        Put(hairResource,0xa8,record->meshCount);
    }
#endif
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
    unsigned char accessoryPrefixAlignmentPad[12]{};
    alignas(16) unsigned char accessoryPart[0x150]{},accessoryModel[0x700]{},accessoryResource[0x340]{},
        accessoryMesh[0x60]{},accessoryStreams[2*0x40]{},accessoryWrapper[0x30]{},decalTexture[0x80]{};
    uint32_t accessoryIndices[2]{};
    wchar_t accessoryName[10]{};
    uint32_t accessoryAlignmentPad{};
    void SetAccessory(uint32_t selector,bool absent=false) {
        const auto* record=FindStyle(5,selector);Check(record && record->meshCount<=1);
        Put(avatar,0x258+0x20,selector);Put(avatar,0x870+0x20,selector);
        Put(assembly,0x110,absent?nullptr:accessoryPart);
        memset(accessoryModel,0,sizeof(accessoryModel));memset(accessoryResource,0,sizeof(accessoryResource));
        Put(accessoryPart,0x10,accessoryModel);Put(accessoryPart,0x148,29u);
        memcpy(accessoryName,record->name,20);
        Put(accessoryModel,0,base+0x2c932b8);Put(accessoryModel,0x70,accessoryResource);Put(accessoryModel,0x78,uintptr_t{0});
        Put(accessoryModel,0x6b8,accessoryName);Put(accessoryModel,0x6c8,uint64_t{9});Put(accessoryModel,0x6d0,uint64_t{9});
        Put(accessoryResource,0xa8,record->meshCount);Put(accessoryResource,0xb0,accessoryMesh);Put(accessoryResource,0x298,accessoryStreams);
        if(!record->meshCount) return;
        const auto& mesh=record->meshes[0];Put(accessoryMesh,0x1a,uint16_t{2});Put(accessoryMesh,0x28,accessoryIndices);
        Put(accessoryWrapper,0x20,uintptr_t{0xabc987});Put(accessoryWrapper,0x28,mesh.wrapperBytes);
        for(size_t j=0;j<2;++j) {
            accessoryIndices[j]=static_cast<uint32_t>(j);const auto offset=j*0x40;
            Put(accessoryStreams,offset+8,j?mesh.secondaryStride:12u);Put(accessoryStreams,offset+12,0u);
            Put(accessoryStreams,offset+16,accessoryWrapper);Put(accessoryStreams,offset+24,j?mesh.secondaryOffset:mesh.sourceOffset);
        }
    }
    void SetDecal(uint32_t selector) {
        Put(avatar,0x258+0x24,selector);Put(avatar,0x870+0x24,selector);
        Put(assembly,0x3a0,decalTexture);Put(decalTexture,0x78,uintptr_t{0xabc123});
    }
#endif
#ifdef CHR_FACE_RENDER_STYLE_VARIANTS
    wchar_t browName[10]{},lashName[10]{};
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
    uint64_t cosmeticTailAlignmentPad{};
#endif
    void SetStyle(uint32_t family,uint32_t selector) {
        const auto* record=FindStyle(family,selector);Check(record!=nullptr);
        const bool brow=family==3;
        auto* childPart=brow?browPart:lashPart;auto* childModel=brow?browModel:lashModel;
        auto* childResource=brow?browResource:lashResource;auto* childMeshes=brow?browMeshes:lashMesh;
        auto* childStreams=brow?browStreams:lashStreams;auto* childWrapper=brow?browWrapper:lashWrapper;
        auto* childIndices=brow?&browIndices[0][0]:lashIndices;auto* childName=brow?browName:lashName;
        memcpy(childName,record->name,20);
        Put(avatar,0x258+(brow?0x18:0x28),selector);Put(avatar,0x870+(brow?0x18:0x28),selector);
        Put(assembly,brow?0xf8:0x100,childPart);Put(childPart,0x10,childModel);Put(childPart,0x148,brow?26u:27u);
        Put(childModel,0,base+0x2c932b8);Put(childModel,0x70,childResource);Put(childModel,0x78,uintptr_t{0});
        Put(childModel,0x6b8,childName);Put(childModel,0x6c8,uint64_t{9});Put(childModel,0x6d0,uint64_t{9});
        Put(childResource,0xa8,record->meshCount);Put(childResource,0xb0,childMeshes);Put(childResource,0x298,childStreams);
        Put(childWrapper,0x20,uintptr_t{0x7654321});
        for(size_t i=0;i<record->meshCount;++i) {
            const auto& mesh=record->meshes[i];Put(childWrapper,0x28,mesh.wrapperBytes);
            Put(childMeshes,i*0x60+0x1a,uint16_t{2});Put(childMeshes,i*0x60+0x28,childIndices+i*2);
            for(size_t j=0;j<2;++j) {
                childIndices[i*2+j]=static_cast<uint32_t>(i*2+j);const auto start=(i*2+j)*0x40;
                Put(childStreams,start+8,j?32u:12u);Put(childStreams,start+12,0u);Put(childStreams,start+16,childWrapper);
                Put(childStreams,start+24,j?mesh.secondaryOffset:mesh.sourceOffset);
            }
        }
    }
#endif
    Fixture() {
#ifdef CHR_FACE_RENDER_EYES
        SetEyes();
#endif
#ifdef CHR_FACE_RENDER_PALETTE
        memcpy(avatar + 0x258, chr_face_source::kReferenceFaceBytes, 0x120);
        memcpy(avatar + 0x870, chr_face_source::kReferenceFaceBytes, 0x120);
#endif
        Put(avatar, 0, base + 0x2c98210); Put(avatar, 0x858, assembly);
#ifdef CHR_FACE_RENDER_HAIR_STYLES
        SetHair(9);
#endif
#ifdef CHR_FACE_RENDER_PALETTE
        Put(assembly,0x30,bodyPart); Put(bodyPart,0x10,bodyModel);
        Put(bodyModel,0,base + 0x2c932b8); Put(bodyModel,0x70,resource);
        Put(bodyModel,0x6b8,L"fc_m_0000"); Put(bodyModel,0x6c8,uint64_t{9}); Put(bodyModel,0x6d0,uint64_t{9});
#endif
        Put(assembly, 0x28, part); Put(part, 0x10, model);
        Put(model, 0, base + 0x2c932b8); Put(model, 0x70, resource);
        Put(model, 0x6b8, L"FG_A_0100"); Put(model, 0x6c8, uint64_t{9}); Put(model, 0x6d0, uint64_t{9});
        Put(resource, 0xa8, uint32_t{17}); Put(resource, 0xb0, meshes); Put(resource, 0x298, streams);
        Put(wrapper, 0x20, uintptr_t{0x123456}); Put(wrapper, 0x28, uint32_t{801312});
        for (size_t i = 0; i < MeshCount; ++i) {
            const auto& s = SourceMeshes[i];
            Put(meshes, i * 0x60 + 0x1a, uint16_t{2}); Put(meshes, i * 0x60 + 0x28, indices[i]);
            for (size_t j = 0; j < 2; ++j) {
                indices[i][j] = static_cast<uint32_t>(i * 2 + j);
                const auto start = (i * 2 + j) * 0x40;
                Put(streams, start + 8, uint32_t(j == 0 ? 12 : (i == 16 ? 24 : 40)));
                Put(streams, start + 16, wrapper);
                Put(streams, start + 24, j == 0 ? s.sourceByteOffset : (s.sourceByteOffset + s.byteCount + 15) & ~uint32_t{15});
            }
        }
#ifdef CHR_FACE_RENDER_BROWS
        Put(assembly,0xf8,browPart);Put(browPart,0x10,browModel);Put(browPart,0x148,uint32_t{26});
        Put(browModel,0,base+0x2c932b8);Put(browModel,0x70,browResource);
        Put(browModel,0x6b8,L"FG_A_2003");Put(browModel,0x6c8,uint64_t{9});Put(browModel,0x6d0,uint64_t{9});
        Put(browResource,0xa8,uint32_t{2});Put(browResource,0xb0,browMeshes);Put(browResource,0x298,browStreams);
        Put(browWrapper,0x20,uintptr_t{0x456789});Put(browWrapper,0x28,BrowNativeBufferBytes);
        for(size_t i=0;i<2;++i) {
            Put(browMeshes,i*0x60+0x1a,uint16_t{2});Put(browMeshes,i*0x60+0x28,browIndices[i]);
            for(size_t j=0;j<2;++j) {
                browIndices[i][j]=static_cast<uint32_t>(i*2+j);const auto start=(i*2+j)*0x40;
                Put(browStreams,start+8,j?uint32_t{32}:uint32_t{12});Put(browStreams,start+16,browWrapper);
                Put(browStreams,start+24,j?BrowSecondaryOffsets[i]:BrowSourceOffsets[i]);
            }
        }
#endif
#ifdef CHR_FACE_RENDER_LASHES
        Put(assembly,0x100,lashPart);Put(lashPart,0x10,lashModel);Put(lashPart,0x148,uint32_t{27});
        Put(lashModel,0,base+0x2c932b8);Put(lashModel,0x70,lashResource);
        Put(lashModel,0x6b8,L"FG_A_7002");Put(lashModel,0x6c8,uint64_t{9});Put(lashModel,0x6d0,uint64_t{9});
        Put(lashResource,0xa8,uint32_t{1});Put(lashResource,0xb0,lashMesh);Put(lashResource,0x298,lashStreams);
        Put(lashWrapper,0x20,uintptr_t{0x6789ab});Put(lashWrapper,0x28,LashNativeBufferBytes);
        Put(lashMesh,0x1a,uint16_t{2});Put(lashMesh,0x28,lashIndices);
        for(size_t j=0;j<2;++j) {
            lashIndices[j]=static_cast<uint32_t>(j);const auto start=j*0x40;
            Put(lashStreams,start+8,j?uint32_t{32}:uint32_t{12});Put(lashStreams,start+16,lashWrapper);
            Put(lashStreams,start+24,j?LashSecondaryOffset:LashSourceOffset);
        }
#endif
#ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
        SetAppearance(0,0);
#endif
#ifdef CHR_FACE_RENDER_COSMETIC_VARIANTS
        SetAccessory(0);SetDecal(0);
#endif
    }
};
uint8_t MockFactory(void*, void** output, const BufferDescriptor* desc, const InitialData* initial,
    void* a5, void* a6, void* a7, void* a8) {
    ++factoryCalls;
    if (desc->byteCount == sizeof(chr_face_source::kPositionBytes)) {
        Check(extraCalls < UploadCount && !a5 && !a6 && !a7 && !a8 && initial && initial->reserved == 0);
        Check(!memcmp(initial->bytes, chr_face_source::kPositionBytes, sizeof(chr_face_source::kPositionBytes)));
        Check(desc->mode == 1 && desc->bindFlags == 1 && desc->cpuFlags == 0);
        Put(gpuWrappers[extraCalls], 0x20, uintptr_t{0x876543});
        Put(gpuWrappers[extraCalls], 0x28, static_cast<uint32_t>(sizeof(chr_face_source::kPositionBytes)));
        *output = gpuWrappers[extraCalls++];
    } else *output = reinterpret_cast<void*>(uintptr_t{0x1234});
    return mockStatus;
}

void MockBind(void* cache, uint32_t slot, uint32_t count, void* const* buffers, const uint32_t* strides, const uint32_t* offsets) {
    ++nativeBinds; Check(cache == reinterpret_cast<void*>(uintptr_t{123}) && slot == 0 && count == 1);
    Check(*buffers == gpuWrappers[0] && *strides == 12 && *offsets == expectedBindOffset);
}
Patch* expectedPatch = nullptr;
void MockSubmit(void* model, void* context, void* resourceInterface, uintptr_t a4, void* descriptor,
    uintptr_t a6, uintptr_t a7, uintptr_t a8, uintptr_t a9, uintptr_t a10, float a11) {
    ++submissionCalls;
    Check(model && context == reinterpret_cast<void*>(uintptr_t{2}) && resourceInterface != nullptr);
    Check(a4 == 4 && a6 == 6 && a7 == 7 && a8 == 8 && a9 == 9 && a10 == 10 && a11 == 1.25f);
    Check(Read<Patch*>(reinterpret_cast<uintptr_t>(descriptor), 0x30) == expectedPatch);
}
void Draw(Fixture& fixture, void* descriptor) {
    uintptr_t resourceInterface[]{base + 0x2c93388, reinterpret_cast<uintptr_t>(fixture.resource), 0};
    SubmissionHook(fixture.model, reinterpret_cast<void*>(uintptr_t{2}), resourceInterface,
        4, descriptor, 6, 7, 8, 9, 10, 1.25f);
}
struct FreezeFixture {
    unsigned inventory = 0, opened = 0, suspended = 0, resumed = 0, closed = 0, writes = 0;
    unsigned failOpen = 0, failSuspend = 0, failContext = 0, overlap = 0;
    size_t firstCount=3,secondCount=3;uintptr_t overlapIp=0x1002;
    bool initialFail = false, secondFail = false, changed = false, failWrite = false, failResume = false, fatal = false;
    unsigned outstanding = 0;
    FreezeOps ops() {
        return {this,
            [](void* raw, ThreadList& list) {
                auto& f = *static_cast<FreezeFixture*>(raw); ++f.inventory;
                if ((f.inventory == 1 && f.initialFail) || (f.inventory == 2 && f.secondFail)) return false;
                list.count = f.inventory==1?f.firstCount:f.secondCount; list.ids[0] = 10; list.ids[1] = 20; list.ids[2] = 30;
                if (f.inventory == 2 && f.changed) list.ids[2] = 40;
                return true;
            },
            [](void* raw, DWORD id) -> HANDLE {
                auto& f = *static_cast<FreezeFixture*>(raw); Check(f.outstanding == 0);
                if (++f.opened == f.failOpen) return nullptr;
                return reinterpret_cast<HANDLE>(uintptr_t(id));
            },
            [](void* raw, HANDLE) -> DWORD {
                auto& f = *static_cast<FreezeFixture*>(raw);
                if (f.suspended + 1 == f.failSuspend) return DWORD(-1);
                ++f.suspended; ++f.outstanding;
                return 2; // Existing suspension depth is preserved, never drained.
            },
            [](void* raw, HANDLE thread, uintptr_t& ip) {
                auto& f = *static_cast<FreezeFixture*>(raw);
                const auto index = reinterpret_cast<uintptr_t>(thread) / 10;
                if (index == f.failContext) return false;
                ip = index == f.overlap ? f.overlapIp : 0x9000;
                return true;
            },
            [](void* raw, HANDLE) -> DWORD {
                auto& f = *static_cast<FreezeFixture*>(raw); Check(f.outstanding > 0);
                if (f.failResume) return DWORD(-1); // Failed resume does NOT prove thaw.
                --f.outstanding; ++f.resumed;
                return 3;
            },
            [](void* raw, HANDLE) {
                auto& f = *static_cast<FreezeFixture*>(raw); Check(f.outstanding == 0); ++f.closed;
            },
            [](void* raw) {
                auto& f = *static_cast<FreezeFixture*>(raw); Check(f.outstanding == 3 && f.inventory == 2);
                ++f.writes; return !f.failWrite;
            },
            [](void* raw) {
                auto& f = *static_cast<FreezeFixture*>(raw); Check(f.outstanding > 0);
                f.fatal = true;
            }
        };
    }
};
void TestFreeze() {
    constexpr FreezeReason expected[]{FreezeReason::None,FreezeReason::Inventory1,FreezeReason::Open,
        FreezeReason::Suspend,FreezeReason::Context,FreezeReason::InstructionOverlap,FreezeReason::Inventory2,
        FreezeReason::Ids,FreezeReason::Write,FreezeReason::Resume,FreezeReason::Empty,FreezeReason::InitialCount,FreezeReason::Count};
    for (unsigned mode = 0; mode < 13; ++mode) {
        FreezeFixture f;FreezeReport report{};
        if (mode == 1) f.initialFail = true;
        if (mode == 2) f.failOpen = 2;
        if (mode == 3) f.failSuspend = 2;
        if (mode == 4) f.failContext = 3; // Last-thread context failure must abort.
        if (mode == 5) f.overlap = 2;
        if (mode == 6) f.secondFail = true;
        if (mode == 7) f.changed = true;
        if (mode == 8) f.failWrite = true;
        if (mode == 9) f.failResume = true;
        if (mode == 10) f.firstCount=0;
        if (mode == 11) f.firstCount=ThreadLimit+1;
        if (mode == 12) f.secondCount=2;
        Check(FreezeAndWrite(f.ops(), 0x1000, 0x2000,5,5,&report) == (mode == 0));
        Check(report.reason==expected[mode]);Check(FreezeReasonName(report.reason)!=nullptr);
        Check(report.opened==f.closed || mode==9);Check(report.suspended==f.suspended && report.resumed==f.resumed);
        Check(mode == 9 ? f.fatal && f.outstanding == 3 : f.resumed == f.suspended && f.outstanding == 0);
        const bool initialRejected=mode==1 || mode==10 || mode==11;
        Check(f.closed == (mode == 2 ? 1u : initialRejected || mode == 9 ? 0u : 3u));
        Check(f.writes == (mode == 0 || mode == 8 || mode == 9 ? 1u : 0u));
        if(mode==2 || mode==3 || mode==5) Check(report.failingIndex==1 && report.threadId==20);
        if(mode==4 || mode==7 || mode==9) Check(report.failingIndex==2 && report.threadId==30);
        if(mode==5) Check(report.instruction==0x1002);
        if(mode==10) Check(report.firstCount==0);
        if(mode==11) Check(report.firstCount==ThreadLimit+1);
        if(mode==12) Check(report.firstCount==3 && report.secondCount==2);
    }
    // Every suspend/context position, including the final thread, must report
    // exactly that thread and fully thaw the successful prefix.
    for(unsigned index=1;index<=3;++index) for(unsigned gate=0;gate<3;++gate) {
        FreezeFixture f;FreezeReport report{};
        if(gate==0) f.failOpen=index;
        if(gate==1) f.failSuspend=index;
        if(gate==2) f.failContext=index;
        Check(!FreezeAndWrite(f.ops(),0x1000,0x2000,6,5,&report));
        Check(report.reason==(gate==0?FreezeReason::Open:gate==1?FreezeReason::Suspend:FreezeReason::Context));
        Check(report.failingIndex==index-1 && report.threadId==index*10);
        Check(report.instruction==0 && !f.writes && !f.outstanding && f.resumed==f.suspended);
    }
    // Both instruction spans include their final byte and exclude their end.
    for(unsigned index=1;index<=3;++index) for(unsigned span=0;span<2;++span) for(unsigned point=0;point<3;++point) {
        FreezeFixture f;FreezeReport report{};f.overlap=index;
        const uintptr_t begin=span?0x2000:0x1000;const size_t length=span?5:6;
        f.overlapIp=begin+(point==0?0:point==1?length-1:length);
        const bool allowed=point==2;
        Check(FreezeAndWrite(f.ops(),0x1000,0x2000,6,5,&report)==allowed);
        Check(report.reason==(allowed?FreezeReason::None:FreezeReason::InstructionOverlap));
        if(!allowed) Check(report.failingIndex==index-1 && report.threadId==index*10 && report.instruction==f.overlapIp);
        Check(!f.outstanding && f.resumed==f.suspended && f.closed==3 && f.writes==(allowed?1u:0u));
    }
    FreezeFixture legacy;Check(FreezeAndWrite(legacy.ops(),0x1000,0x2000)); // Optional report retains old API.
}

struct StartupRetryFixture {
    //0stable,1countgrowth,2changedIDs,3openfailure,4contextfailure,5writefailure.
    unsigned modes[4]{},round=0,inventory=0,opened=0,closed=0,suspended=0,resumed=0,outstanding=0;
    unsigned writes=0,pauses=0,notices=0;
#ifdef CHR_FACE_RENDER_STANDALONE
    StandaloneInstallContext* guardedWrite=nullptr;void** changePointer=nullptr;
#endif
    FreezeOps ops() {
        return {this,
            [](void* raw,ThreadList& list) {
                auto& f=*static_cast<StartupRetryFixture*>(raw);++f.inventory;
                Check(f.inventory<=2 && f.round<4);
                list.count=f.inventory==2 && f.modes[f.round]==1?4:3;
                list.ids[0]=10;list.ids[1]=20;list.ids[2]=30;list.ids[3]=40;
                if(f.inventory==2 && f.modes[f.round]==2) list.ids[2]=40;
                return true;
            },
            [](void* raw,DWORD tid)->HANDLE {
                auto& f=*static_cast<StartupRetryFixture*>(raw);Check(!f.outstanding);
                if(f.modes[f.round]==3 && tid==20) return nullptr;
                ++f.opened;return reinterpret_cast<HANDLE>(uintptr_t(tid));
            },
            [](void* raw,HANDLE)->DWORD {
                auto& f=*static_cast<StartupRetryFixture*>(raw);++f.suspended;++f.outstanding;return 0;
            },
            [](void* raw,HANDLE thread,uintptr_t& ip) {
                auto& f=*static_cast<StartupRetryFixture*>(raw);
                if(f.modes[f.round]==4 && reinterpret_cast<uintptr_t>(thread)==20) return false;
                ip=0x9000;return true;
            },
            [](void* raw,HANDLE)->DWORD {
                auto& f=*static_cast<StartupRetryFixture*>(raw);Check(f.outstanding>0);--f.outstanding;++f.resumed;return 1;
            },
            [](void* raw,HANDLE) {
                auto& f=*static_cast<StartupRetryFixture*>(raw);Check(!f.outstanding);++f.closed;
            },
            [](void* raw) {
                auto& f=*static_cast<StartupRetryFixture*>(raw);Check(f.outstanding==3 && f.inventory==2);++f.writes;
#ifdef CHR_FACE_RENDER_STANDALONE
                if(f.guardedWrite) return StandaloneWriteFrozen(f.guardedWrite);
#endif
                return f.modes[f.round]!=5;
            },
            [](void*) { Check(false); }
        };
    }
    FreezeRetryCallbacks callbacks() {
        return {this,
            [](void* raw,uint32_t milliseconds) {
                auto& f=*static_cast<StartupRetryFixture*>(raw);
                Check(milliseconds==10 && !f.outstanding && f.opened==f.closed && f.suspended==f.resumed);
                Check(f.inventory==2 && f.notices==f.pauses+1);
#ifdef CHR_FACE_RENDER_STANDALONE
                if(f.changePointer) *f.changePointer=reinterpret_cast<void*>(uintptr_t{999});
#endif
                ++f.pauses;++f.round;f.inventory=0;
            },
            [](void* raw,uint32_t attempt,const FreezeReport& report) {
                auto& f=*static_cast<StartupRetryFixture*>(raw);
                Check(attempt==f.round+1 && !f.outstanding && f.opened==f.closed && f.suspended==f.resumed);
                Check(report.reason==FreezeReason::Count || report.reason==FreezeReason::Ids);
                Check(report.resumed==report.suspended && report.suspended==3);++f.notices;
            }};
    }
};
void TestStartupFreezeRetry() {
    for(unsigned mode=0;mode<8;++mode) {
        StartupRetryFixture f;FreezeReport report{};uint32_t attempts=99;
        if(mode==1) {f.modes[0]=1;f.modes[1]=2;} // Count then IDs then new stable inventory.
        if(mode==2) for(auto& value:f.modes)value=1;
        if(mode>=3 && mode<=5) f.modes[0]=mode;
        if(mode==6) {f.modes[0]=2;f.modes[1]=4;} // Prefix thaw, then no retry after context failure.
        if(mode==7) {f.modes[0]=1;f.modes[1]=5;} // Never retry a failed write.
        const bool success=mode==0 || mode==1;
        Check(FreezeStartupRetry(f.ops(),0x1000,0x2000,6,5,report,attempts,f.callbacks(),4)==success);
        const unsigned count=mode==1?3u:mode==2?4u:mode>=6?2u:1u;
        Check(attempts==count && f.pauses==count-1 && f.notices==count-1);
        Check(!f.outstanding && f.opened==f.closed && f.suspended==f.resumed);
        Check(f.writes==(success || mode==5 || mode==7?1u:0u));
        Check(report.reason==(success?FreezeReason::None:mode==2?FreezeReason::Count:mode==3?FreezeReason::Open:
            mode==4 || mode==6?FreezeReason::Context:FreezeReason::Write));
    }
    StartupRetryFixture single;single.modes[0]=1;FreezeReport report{};uint32_t attempts=0;
    Check(!FreezeStartupRetry(single.ops(),0x1000,0x2000,6,5,report,attempts,single.callbacks()));
    Check(attempts==1 && !single.pauses && !single.writes);
    StartupRetryFixture invalid;
    Check(!FreezeStartupRetry(invalid.ops(),0x1000,0x2000,6,5,report,attempts,{},5));Check(!attempts && !invalid.inventory);
    Check(!FreezeStartupRetry(invalid.ops(),0x1000,0x2000,6,5,report,attempts,{},4));Check(!attempts && !invalid.inventory);
#ifdef CHR_FACE_RENDER_STANDALONE
    // A pointer changed after a fully thawed inventory mismatch must be caught
    // by the real frozen writer on the next attempt, before any text writes.
    StartupRetryFixture changed;changed.modes[0]=1;StandaloneInstallContext context{};
    unsigned char code[2][6]{};void* pointers[std::size(context.pointers)]{};
#ifdef CHR_FACE_RENDER_THUMBNAILS
    context.thumbnailCode[0]={ThumbnailDispatchBytes,ThumbnailDispatchBytes,sizeof(ThumbnailDispatchBytes)};
    context.thumbnailCode[1]={ThumbnailWaitBytes,ThumbnailWaitBytes,sizeof(ThumbnailWaitBytes)};
    context.thumbnailCode[2]={ThumbnailDestroyBytes,ThumbnailDestroyBytes,sizeof(ThumbnailDestroyBytes)};
#endif
    for(size_t i=0;i<2;++i) {
        context.text[i].address=code[i];context.text[i].size=i?5:6;
        memset(context.text[i].after,0xcc,context.text[i].size);
    }
    for(size_t i=0;i<std::size(context.pointers);++i) {
        pointers[i]=reinterpret_cast<void*>(uintptr_t{100}+i);
        context.pointers[i]={&pointers[i],pointers[i],reinterpret_cast<void*>(uintptr_t{200}+i),false};
    }
    changed.guardedWrite=&context;changed.changePointer=&pointers[1];
    Check(!FreezeStartupRetry(changed.ops(),0x1000,0x2000,6,5,report,attempts,changed.callbacks(),4));
    Check(attempts==2 && changed.pauses==1 && changed.writes==1 && report.reason==FreezeReason::Write);
    Check(standaloneInstallStage.load()==StandaloneInstallStage::FrozenPointerGuard);
    Check(!changed.outstanding && changed.opened==changed.closed && changed.suspended==changed.resumed);
    for(const auto& row:code) for(auto value:row) Check(value==0);
    for(const auto& pointer:context.pointers) Check(!pointer.changed);
    Check(pointers[0]==context.pointers[0].before && pointers[2]==context.pointers[2].before);
#endif
}
struct ResumeFixture { unsigned attempts = 0, failCount = 0, decrements = 0; bool exited = false, zero = false; };
DWORD MockResumeAttempt(void* raw, HANDLE) {
    auto& f = *static_cast<ResumeFixture*>(raw); ++f.attempts;
    if (f.attempts <= f.failCount) return DWORD(-1);
    if (f.zero) return 0;
    ++f.decrements; return 3;
}
DWORD MockExitWait(void* raw, HANDLE) { return static_cast<ResumeFixture*>(raw)->exited ? WAIT_OBJECT_0 : WAIT_TIMEOUT; }
void TestResumePolicy() {
    for (unsigned failures = 0; failures < 4; ++failures) {
        ResumeFixture f; f.failCount = failures;
        Check(ResumeWithPolicy(&f, nullptr, MockResumeAttempt, MockExitWait) == (failures < 3 ? 3 : DWORD(-1)));
        Check(f.attempts == (failures < 3 ? failures + 1 : 3)); Check(f.decrements == (failures < 3 ? 1u : 0u));
    }
    ResumeFixture exited; exited.failCount = 99; exited.exited = true;
    Check(ResumeWithPolicy(&exited, nullptr, MockResumeAttempt, MockExitWait) == 1 && exited.decrements == 0 && exited.attempts == 1);
    ResumeFixture zero; zero.zero = true;
    Check(ResumeWithPolicy(&zero, nullptr, MockResumeAttempt, MockExitWait) == DWORD(-1) && zero.attempts == 1);
}
unsigned flushCalls = 0, flushFailCount = 0, flushFailAt = 0; bool writeFatal = false;
BOOL WINAPI MockFlush(HANDLE, LPCVOID, SIZE_T) { ++flushCalls; return flushCalls <= flushFailCount || flushCalls == flushFailAt ? FALSE : TRUE; }
void MockWriteFatal(void*) { writeFatal = true; }
void TestWriteRollback() {
    for (unsigned failures = 0; failures < 5; ++failures) {
        unsigned char bytes[32]{}; bytes[0] = bytes[16] = 0xe8;
        int32_t first = 7, second = 9; memcpy(bytes + 1, &first, 4); memcpy(bytes + 17, &second, 4);
        FreezeContext c{};
        c.calls[0] = {bytes, bytes + 12, 101, first, 0, true};
        c.calls[1] = {bytes + 16, bytes + 30, 202, second, 0, true};
        c.flush = MockFlush; c.fatal = MockWriteFatal;
        flushCalls = 0; flushFailCount = failures == 4 ? 0 : failures;
        flushFailAt = failures == 4 ? 2 : 0; writeFatal = false;
        Check(NativeWrite(&c) == (failures == 0));
        Check(Read<int32_t>(reinterpret_cast<uintptr_t>(bytes), 1) == (failures ? first : 101));
        Check(Read<int32_t>(reinterpret_cast<uintptr_t>(bytes), 17) == (failures ? second : 202));
        Check(writeFatal == (failures == 2 || failures == 3));
        Check(flushCalls == (failures == 4 ? 4u : failures ? 3u : 2u));
    }
}
unsigned inventoryMode = 0;
NTSTATUS NTAPI MockInventoryQuery(SYSTEM_INFORMATION_CLASS info, PVOID buffer, ULONG size, PULONG length) {
    Check(info == SystemProcessInformation && size >= 0x1a0);
    memset(buffer, 0, size); *length = 0x1a0;
    auto process = static_cast<SYSTEM_PROCESS_INFORMATION*>(buffer);
    process->NumberOfThreads = 2; process->UniqueProcessId = reinterpret_cast<HANDLE>(uintptr_t{123});
    auto threads = reinterpret_cast<SYSTEM_THREAD_INFORMATION*>(process + 1);
    threads[0].ClientId = {reinterpret_cast<HANDLE>(uintptr_t{123}), reinterpret_cast<HANDLE>(uintptr_t{456})};
    threads[1].ClientId = {reinterpret_cast<HANDLE>(uintptr_t{123}), reinterpret_cast<HANDLE>(uintptr_t{789})};
    if (inventoryMode == 1) *length = size + 1;
    if (inventoryMode == 2) *length = 100;
    if (inventoryMode == 3) process->NextEntryOffset = 8;
    if (inventoryMode == 4) process->NumberOfThreads = 258;
    if (inventoryMode == 5) threads[1].ClientId.UniqueThread = threads[0].ClientId.UniqueThread;
    if (inventoryMode == 6) process->UniqueProcessId = reinterpret_cast<HANDLE>(uintptr_t{124});
    if (inventoryMode == 7) threads[0].ClientId.UniqueThread = reinterpret_cast<HANDLE>(uintptr_t{457});
    if (inventoryMode == 8) return static_cast<NTSTATUS>(0xc0000004u);
    return 0;
}
struct TestWorker { HANDLE ready, release; };
DWORD WINAPI TestWorkerEntry(void* raw) {
    auto& worker = *static_cast<TestWorker*>(raw);
    SetEvent(worker.ready); WaitForSingleObject(worker.release, 10000); return 0;
}
unsigned realFrozenWrites = 0;
bool TestFrozenNoOp(void*) { ++realFrozenWrites; return true; }
void TestInventory() {
    alignas(16) unsigned char bytes[1024]{};
    FreezeContext context{}; context.query = MockInventoryQuery; context.buffer = bytes;
    context.bufferBytes = sizeof(bytes); context.processId = 123; context.threadId = 456;
    for (inventoryMode = 0; inventoryMode < 9; ++inventoryMode) {
        ThreadList result{};
        Check(NativeInventory(&context, result) == (inventoryMode == 0));
        if (!inventoryMode) Check(result.count == 1 && result.ids[0] == 789);
    }
    // Read-only ABI smoke check against this isolated test executable's own
    // process. Never opens/suspends another process or calls an engine address.
    const auto proc = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation");
    Check(proc != nullptr); memcpy(&context.query, &proc, sizeof(proc));
    context.processId = GetCurrentProcessId(); context.threadId = GetCurrentThreadId();
    context.bufferBytes = 8 * 1024 * 1024;
    context.buffer = VirtualAlloc(nullptr, context.bufferBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Check(context.buffer != nullptr); ThreadList real{}; Check(NativeInventory(&context, real));
    for (size_t i = 0; i < real.count; ++i) Check(real.ids[i] != context.threadId);
    HANDLE release = CreateEventW(nullptr, TRUE, FALSE, nullptr); Check(release != nullptr);
    TestWorker workers[2]{}; HANDLE threads[2]{}, ready[2]{};
    for (size_t i = 0; i < 2; ++i) {
        ready[i] = CreateEventW(nullptr, TRUE, FALSE, nullptr); Check(ready[i] != nullptr);
        workers[i] = {ready[i], release};
        threads[i] = CreateThread(nullptr, 0, TestWorkerEntry, &workers[i], 0, nullptr); Check(threads[i] != nullptr);
    }
    Check(WaitForMultipleObjects(2, ready, TRUE, 5000) == WAIT_OBJECT_0);
    context.process = GetCurrentProcess();
    const FreezeOps actual{&context, NativeInventory, NativeOpen, NativeSuspend, NativeInstruction, NativeResume, NativeClose, TestFrozenNoOp, NativeFatal};
    // Fake instruction spans and a no-op writer; never rewrites test/game code.
    Check(FreezeAndWrite(actual, 1, 16)); Check(realFrozenWrites == 1);
    SetEvent(release); Check(WaitForMultipleObjects(2, threads, TRUE, 5000) == WAIT_OBJECT_0);
    for (size_t i = 0; i < 2; ++i) { CloseHandle(threads[i]); CloseHandle(ready[i]); }
    CloseHandle(release);
    VirtualFree(context.buffer, 0, MEM_RELEASE);
}
}
#ifdef CHR_FACE_RENDER_STANDALONE
namespace {
#ifdef CHR_FACE_RENDER_GENERAL
#include "test_general_standalone.inl"
#ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
#ifdef CHR_FACE_RENDER_THUMBNAILS
void RunThumbnailRuntimeTests();
#endif
#include "test_appearance_variants.inl"
#ifdef CHR_FACE_RENDER_THUMBNAILS
#include "test_thumbnail_runtime.inl"
#endif
#ifdef CHR_FACE_RENDER_WORLD
#include "world_test_contract.inl"
#include "world_test_bridge.inl"
#ifdef CHR_WORLD_HERO_STATS
#include "world_test_stats.inl"
#endif
#ifdef CHR_FACE_RENDER_WORLD_FACIAL_POSE
#include "world_test_facial_pose.inl"
#endif
#endif
#endif
#else
#include "test_standalone.inl"
#endif
#include "test_standalone_hooks.inl"
}
#endif
#ifdef CHR_FACE_RENDER_EYE_SUBMISSION
namespace {
#include "test_eye_submission.inl"
}
#endif
int main() {
#ifdef CHR_FACE_RENDER_GENERAL
    Check(chr::release::LoadAppearanceReference(L"appearance-reference.bin"));
#endif
    // No Initialize/DllMain, hook installation, game-process inspection or engine
    // address calls. Windows inventory/freeze smoke targets this test process only.
    originalFactory = MockFactory; originalSubmit = MockSubmit; originalBind = MockBind;
#ifdef CHR_FACE_RENDER_MAPPED_ARENA
    static unsigned mappedProbeCalls = 0;
    executeMappedProbe = [](void*, BufferFactory factory) {
        Check(factory == MockFactory);
        Check(uploads.state() == UploadState::Ready);
        ++mappedProbeCalls;
    };
#endif
    // Captured launch 027: ASLR changes the adjacent MOVABS, not the entry JMP.
    constexpr unsigned char diskBinder[]{0xe9,0x20,0xa0,0xdc,0x00,0x83,0xf8,0x02,0x41,0x55,0x49,0xbd,0x43,0xe8,0x68,0x41};
    constexpr unsigned char liveBinder[]{0xe9,0x20,0xa0,0xdc,0x00,0x83,0xf8,0x02,0x41,0x55,0x49,0xbd,0x43,0xe8,0xed,0xe2};
    constexpr uintptr_t preferredBase = 0x140000000, liveBase = 0x7ff6e1850000;
    Check(memcmp(diskBinder, liveBinder, sizeof(diskBinder)) != 0);
    Check(BinderEntryMatches(diskBinder, preferredBase + 0x12c620, preferredBase));
    Check(BinderEntryMatches(liveBinder, liveBase + 0x12c620, liveBase));
    unsigned char entryOnly[]{0xe9,0x20,0xa0,0xdc,0x00};
    Check(BinderEntryMatches(entryOnly, liveBase + 0x12c620, liveBase));
    Check(!BinderEntryMatches(entryOnly, liveBase + 0x12c621, liveBase));
    for (size_t i = 0; i < sizeof(entryOnly); ++i) {
        entryOnly[i] ^= 1;
        Check(!BinderEntryMatches(entryOnly, liveBase + 0x12c620, liveBase));
        entryOnly[i] ^= 1;
    }
    TestFreeze();
    TestStartupFreezeRetry();
    TestResumePolicy();
    TestWriteRollback();
    TestInventory();
#ifdef CHR_FACE_RENDER_EYE_SUBMISSION
    RunEyeSubmissionTests();
#endif
#ifdef CHR_FACE_RENDER_STANDALONE
    TestStandaloneHooks();
#ifdef CHR_FACE_RENDER_GENERAL
#ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
    RunAppearanceVariantsTests();
#ifdef CHR_FACE_RENDER_WORLD
    RunWorldContractTests();
    RunWorldBridgeTests();
#ifdef CHR_WORLD_STARTER_WEAPONS
    Check(chr::world::starter::TestFreshLoadoutAuthority());
#endif
#ifdef CHR_WORLD_HERO_STATS
    RunHeroStatsTests();
#endif
#ifdef CHR_FACE_RENDER_WORLD_FACIAL_POSE
    RunWorldFacialPoseTests();
#endif
#endif
#else
    RunGeneralStandaloneTests();
#endif
#else
    RunStandaloneTests();
#endif
#ifdef CHR_FACE_RENDER_MAPPED_ARENA
#ifndef CHR_FACE_RENDER_GENERAL
    Check(mappedProbeCalls == 1);
#endif
#endif
    printf("PASS: %u standalone runtime checks; native callback mocks, lifetime guards, retained helpers and startup rollback; no game calls\n", checks);
#elif defined(CHR_FACE_RENDER_PALETTE)
    Check(PrepareBatch()); Check(uploads.state() == UploadState::Pending);
    Fixture f[5];
    Check(ChrRenderRegister(f[0].avatar, 0) == 2);
    installed.store(true); Check(ChrRenderRegister(f[0].avatar, 0) == 3);
    BufferDescriptor desc{96,1,0,1,0,0,0,0};
    InitialData initial{reinterpret_cast<void*>(base + 0x2ff7f80),0}; void* output=nullptr;
    mockStatus=1; Check(UploadHook(nullptr,&output,&desc,&initial,nullptr,nullptr,nullptr,nullptr)==1);
    Check(extraCalls==0 && uploads.state()==UploadState::Pending);
    mockStatus=0; desc.bindFlags=2;
    Check(UploadHook(nullptr,&output,&desc,&initial,nullptr,nullptr,nullptr,nullptr)==0); Check(extraCalls==0);
    desc.bindFlags=1; Check(UploadHook(nullptr,&output,&desc,&initial,nullptr,nullptr,nullptr,nullptr)==0);
    Check(extraCalls==1 && uploads.state()==UploadState::Ready && uploadTriggers.load()==1);
    Check(output==reinterpret_cast<void*>(uintptr_t{0x1234}));
    UploadHook(nullptr,&output,&desc,&initial,nullptr,nullptr,nullptr,nullptr); Check(extraCalls==1);
    uint8_t value=0;
    Check(ReadPaletteInput(reinterpret_cast<uintptr_t>(f[0].avatar),value)==InputResult::Ok && value==chr_face_source::kAnchorValue);
    Check(ReadPaletteInput(1,value)==InputResult::Fault);
    f[0].avatar[0x258+0x31]^=1;
    Check(ChrRenderRegister(f[0].avatar,0)==6 && claimed.load()==0);
    f[0].avatar[0x870+0x31]^=1;
    Check(ChrRenderRegister(f[0].avatar,0)==4 && claimed.load()==0);
    f[0].avatar[0x258+0x31]^=1; f[0].avatar[0x870+0x31]^=1;
    Put(gpuWrappers[0],0x28,uint32_t{110416});
    Check(ChrRenderRegister(f[0].avatar,0)==4 && claimed.load()==0);
    Put(gpuWrappers[0],0x28,uint32_t{PaletteBytes});
    // Body type is a separate resource identity, not assumed to be in FACE.
    Put(f[0].bodyModel,0x6b8,L"fc_f_0000");
    Check(ChrRenderRegister(f[0].avatar,0)==4 && claimed.load()==0);
    Put(f[0].bodyModel,0x6b8,L"fc_m_0000");
    Identity beforeBody{}, afterBody{};
    Check(Snapshot(f[0].avatar,0,beforeBody));
    Put(f[0].bodyModel,0x70,f[1].resource);
    Check(Snapshot(f[0].avatar,0,afterBody) && !Equal(beforeBody,afterBody));
    Put(f[0].bodyModel,0x70,f[0].resource);
    Check(ChrRenderRegister(f[0].avatar,0)==0); Check(ChrRenderRegister(f[0].avatar,0)==1);
    auto* retained=palette.load(); Check(retained!=nullptr);
    unsigned char descriptor[0x38]{};
    Patch* saved=nullptr;
    for(uint32_t scalar=0;scalar<256;++scalar) {
        f[0].avatar[0x258+0x30]=static_cast<uint8_t>(scalar);
        f[0].avatar[0x870+0x30]=static_cast<uint8_t>(scalar);
        expectedPatch=retained->Select(0,PaletteKey(registrations[0].identity,0),scalar,true);
        Check(expectedPatch && expectedPatch->count==4);
        if(scalar==chr_face_source::kAnchorValue) saved=expectedPatch;
        Draw(f[0],descriptor);
        Check(injectedDraws.load()==scalar+1 && selectedValues[0].load()==scalar);
        Check(Read<Patch*>(reinterpret_cast<uintptr_t>(descriptor),0x30)==nullptr);
    }
    Check(saved!=nullptr && selectionCounts[0].load()==256);
    void* cache=reinterpret_cast<void*>(uintptr_t{123}); void* indirect=&cache; void* context[]{nullptr,indirect};
    const auto& oldBinding=saved->bindings[0];
    Descriptor binding{0,oldBinding.sourceByteOffset,0,0,oldBinding.streamRecord,oldBinding.mesh,nullptr};
    expectedBindOffset=chr_face_source::kAnchorValue*PaletteStateBytes;
    Check(BindPosition(saved,context,&binding)); // Old queued state remains bound to old immutable offset.
    Check(positionBinds.load()==1);
    binding.mesh=f[0].meshes; binding.streamRecord=f[0].streams; binding.byteOffset=SourceMeshes[0].sourceByteOffset;
    Check(!BindPosition(saved,context,&binding)); // Body stream falls through.
    expectedPatch=nullptr; f[0].avatar[0x870+0x30]=0; Draw(f[0],descriptor);
    Check(injectedDraws.load()==256 && registrations[0].state.load()==2);
    f[0].avatar[0x870+0x30]=255;
    f[0].avatar[0x258+0x31]^=1; f[0].avatar[0x870+0x31]^=1;
    Draw(f[0],descriptor); Check(injectedDraws.load()==256 && registrations[0].state.load()==2);
    f[0].avatar[0x258+0x31]^=1; f[0].avatar[0x870+0x31]^=1;
    expectedPatch=retained->Select(0,PaletteKey(registrations[0].identity,0),255,true);
    Draw(f[0],descriptor); Check(injectedDraws.load()==257);
    Patch nativePatch; Put(descriptor,0x30,&nativePatch); expectedPatch=&nativePatch;
    Draw(f[0],descriptor); Check(injectedDraws.load()==257); Put(descriptor,0x30,static_cast<Patch*>(nullptr));
    for(size_t i=1;i<4;++i) Check(ChrRenderRegister(f[i].avatar,0)==0);
    Check(ChrRenderRegister(f[4].avatar,0)==5);
    // Even a body source-layout change retires the owner: full17-mesh validation persists.
    Put(f[0].streams,8,uint32_t{16}); expectedPatch=nullptr; Draw(f[0],descriptor);
    Check(ownerRejected.load()==1 && registrations[0].state.load()==3 && !saved->enabled.load());
    Put(f[0].streams,8,uint32_t{12}); Check(ChrRenderRegister(f[0].avatar,0)==4);
    PaletteDiagnosticStatus detail{};
    Check(ChrRenderPaletteStatus(&detail,sizeof(detail))==1);
    Check(detail.structBytes==60 && detail.version==1 && detail.anchorValue==118 && detail.stateCount==256);
    Check(detail.values[0]==255 && detail.values[1]==UINT32_MAX && detail.counts[0]==258);
    Check(detail.unstable==2 && detail.fingerprintRejected==2 && detail.faults==0);
    Check(ChrRenderPaletteStatus(&detail,56)==0 && ChrRenderPaletteStatus(reinterpret_cast<void*>(uintptr_t{1}),60)==0);
    DiagnosticStatus status{}; Check(ChrRenderStatus(&status,sizeof(status))==1);
    Check(status.structBytes==60 && status.registered==4 && status.claimed==4 && status.positionBinds==1);
    Put(f[1].bodyModel,0x70,f[2].resource); expectedPatch=nullptr;
    Draw(f[1],descriptor);
    Check(registrations[1].state.load()==3 && ownerRejected.load()==2);
    Put(f[1].bodyModel,0x70,f[1].resource);
    ChrRenderDisable(); Check(ChrRenderRegister(f[1].avatar,0)==2);
    Draw(f[1],descriptor); Check(!retained->Select(1,PaletteKey(registrations[1].identity,1),118,true));
    Check(!BindPosition(saved,context,&binding));
    Check(ChrRenderStatus(&status,sizeof(status))==1 && status.terminalDisabled==1);
    printf("PASS: %u palette runtime checks; one immutable upload, full source ownership, bounded FACE equality/fingerprint, 256 retained states, fallback and terminal disable; no game calls\n",checks);
#else
    Check(PrepareBatch()); Check(uploads.state() == UploadState::Pending);
    Fixture f[5];
    Check(ChrRenderRegister(f[0].avatar, 0) == 2);
    installed.store(true); Check(ChrRenderRegister(f[0].avatar, 0) == 3);
    BufferDescriptor desc{96, 1, 0, 1, 0, 0, 0, 0};
    InitialData initial{reinterpret_cast<void*>(base + 0x2ff7f80), 0}; void* output = nullptr;
    desc.bindFlags = 2; Check(UploadHook(nullptr, &output, &desc, &initial, nullptr, nullptr, nullptr, nullptr) == 0);
    Check(extraCalls == 0 && uploadGateRejected.load() == 1);
    desc.bindFlags = 1; mockStatus = 1;
    Check(UploadHook(nullptr, &output, &desc, &initial, nullptr, nullptr, nullptr, nullptr) == 1);
    Check(extraCalls == 0); mockStatus = 0;
    Check(UploadHook(nullptr, &output, &desc, &initial, nullptr, nullptr, nullptr, nullptr) == 0);
    Check(extraCalls == 4 && uploads.state() == UploadState::Ready && uploadTriggers.load() == 1);
    Check(output == reinterpret_cast<void*>(uintptr_t{0x1234}));
    UploadHook(nullptr, &output, &desc, &initial, nullptr, nullptr, nullptr, nullptr);
    Check(extraCalls == 4);
    Check(!OriginalUploadGate(nullptr, &desc, &initial, nullptr, nullptr, nullptr, nullptr));
    Check(!OriginalUploadGate(&output, reinterpret_cast<BufferDescriptor*>(uintptr_t{1}), &initial, nullptr, nullptr, nullptr, nullptr));
    Check(!PrivateBufferReady(reinterpret_cast<void*>(uintptr_t{1})));
    Identity snapshot{};
    Check(Snapshot(f[0].avatar, 0, snapshot)); Check(!Snapshot(f[0].avatar, 1, snapshot));
    Check(!Snapshot(reinterpret_cast<void*>(uintptr_t{1}), 0, snapshot));
    Check(Snapshot(f[0].avatar, 0, snapshot));
    uintptr_t matchingInterface[]{base + 0x2c93388, snapshot.resource, 0};
    Check(MatchesResourceInterface(snapshot, matchingInterface));
    matchingInterface[1]++;
    Check(!MatchesResourceInterface(snapshot, matchingInterface));
    Check(!MatchesResourceInterface(snapshot, reinterpret_cast<void*>(uintptr_t{1})));
    Put(f[0].model, 0x660, uintptr_t{1}); Check(!Snapshot(f[0].avatar, 0, snapshot)); Put(f[0].model, 0x660, uintptr_t{0});
    Put(f[0].resource, 0x328, uint8_t{1}); Check(!Snapshot(f[0].avatar, 0, snapshot)); Put(f[0].resource, 0x328, uint8_t{0});
    Check(ChrRenderRegister(f[0].avatar, 0) == 0); Check(ChrRenderRegister(f[0].avatar, 0) == 1);
    Check(claimed.load() == 1 && registered.load() == 1);
    for (size_t i = 0; i < MeshCount; ++i) {
        const auto& b = registrations[0].patch.bindings[i];
        Check(b.buffer == gpuWrappers[0] && b.instanceIndex == 0 && b.vertexCount == chr_face_source::kMeshes[i].vertexCount);
        Check(b.streamRecord == f[0].streams + i * 0x80 && b.mesh == f[0].meshes + i * 0x60);
    }
    unsigned char descriptor[0x38]{};
    expectedPatch = &registrations[0].patch; Draw(f[0], descriptor);
    Check(Read<Patch*>(reinterpret_cast<uintptr_t>(descriptor), 0x30) == nullptr && injectedDraws.load() == 1);
    // Confirm actual replacement binding forwards the complete cache ABI.
    void* cache = reinterpret_cast<void*>(uintptr_t{123}); void* indirect = &cache;
    void* context[2]{nullptr, indirect};
    const auto& b = registrations[0].patch.bindings[0];
    Descriptor binding{0, b.sourceByteOffset, 0, 0, b.streamRecord, b.mesh, nullptr};
    Check(BindPosition(&registrations[0].patch, context, &binding)); Check(nativeBinds == 1 && positionBinds.load() == 1);
    Patch nativePatch; Put(descriptor, 0x30, &nativePatch); expectedPatch = &nativePatch;
    Draw(f[0], descriptor); Check(injectedDraws.load() == 1); Put(descriptor, 0x30, static_cast<Patch*>(nullptr));
    for (size_t i = 1; i < 4; ++i) Check(ChrRenderRegister(f[i].avatar, 0) == 0);
    Check(ChrRenderRegister(f[4].avatar, 0) == 5);
    // Stale resource/layout permanently retires this generation.
    Put(f[0].streams, 8, uint32_t{16}); expectedPatch = nullptr; Draw(f[0], descriptor);
    Check(ownerRejected.load() == 1 && registrations[0].state.load() == 3);
    Put(f[0].streams, 8, uint32_t{12}); Check(ChrRenderRegister(f[0].avatar, 0) == 4);
    Draw(f[0], descriptor); Check(injectedDraws.load() == 1);
    DiagnosticStatus status{}; Check(ChrRenderStatus(&status, sizeof(status)) == 1);
    Check(status.structBytes == 60 && status.version == 1 && status.registered == 4 && status.claimed == 4 && status.positionBinds == 1);
    Check(ChrRenderStatus(&status, 56) == 0); Check(ChrRenderStatus(reinterpret_cast<void*>(uintptr_t{1}), sizeof(status)) == 0);
    ChrRenderDisable(); Check(ChrRenderRegister(f[1].avatar, 0) == 2);
    Draw(f[1], descriptor); Check(!registrations[1].patch.enabled.load());
    Check(!BindPosition(&registrations[0].patch, context, &binding));
    Check(ChrRenderStatus(&status, sizeof(status)) == 1 && status.terminalDisabled == 1);
    Check(submissionCalls == 5 && factoryCalls == 8);
    printf("PASS: %u runtime checks; bounded upload gates, immutable ownership, exact submission ABI, actual bind forwarding, terminal disable; no game calls\n", checks);
#endif
}
#endif
