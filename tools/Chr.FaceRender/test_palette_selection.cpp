#include "palette_selection.h"
#include <cstdio>
#include <cstdlib>
#include <memory>

using namespace chr::render;
namespace {
std::size_t checks = 0, binds = 0;
std::uint32_t lastOffset = 0;
void* const Wrapper = reinterpret_cast<void*>(std::uintptr_t{0x1234});
void Check(bool value) { ++checks; if (!value) { std::fprintf(stderr,"FAIL check %zu\n",checks); std::exit(1); } }
void BindMock(void* cache, std::uint32_t slot, std::uint32_t count, void* const* buffers,
    const std::uint32_t* strides, const std::uint32_t* offsets) {
    Check(cache == reinterpret_cast<void*>(std::uintptr_t{0x4321}));
    Check(slot == 0 && count == 1 && buffers[0] == Wrapper && strides[0] == 12);
    lastOffset = offsets[0]; ++binds;
}
OwnerKey Key(std::uint32_t owner) { return OwnerKey{0x1000 + owner, 0x2000 + owner, 0x3000, owner + 1}; }
void Sources(std::uint32_t owner, SourceBinding (&out)[4]) {
    const std::uint32_t counts[]{822,648,517,128};
    const std::uint32_t offsets[]{664016,721776,767632,796704};
    for (std::uint32_t i=0; i<4; ++i)
        out[i] = SourceBinding{13+i,counts[i],offsets[i],0,
            reinterpret_cast<void*>(std::uintptr_t{0x4000+owner*16+i}),
            reinterpret_cast<void*>(std::uintptr_t{0x5000+owner*16+i})};
}
bool Draw(Patch* patch, const SourceBinding& b) {
    void* cache = reinterpret_cast<void*>(std::uintptr_t{0x4321});
    void* indirect = &cache; void* context[]{nullptr,indirect};
    Descriptor desc{0,b.sourceByteOffset,0,0,b.streamRecord,b.mesh,nullptr};
    return BindPosition(patch, context, &desc);
}
}
int main() {
    // Heap allocation is construction/setup only. Selection methods allocate nothing;
    // native addresses, uploads, source bytes and process inspection are absent.
    auto palette = std::make_unique<PaletteSelection>(Wrapper,PaletteBytes,BindMock);
    SourceBinding sources[4]; Sources(0,sources);
    Check(!palette->Select(0,Key(0),128,true));
    Check(!palette->PrepareOwner(4,Key(0),sources));
    auto wrong = std::make_unique<PaletteSelection>(Wrapper,PaletteBytes-1,BindMock);
    Check(!wrong->PrepareOwner(0,Key(0),sources));
    sources[0].meshIndex=12; Check(!palette->PrepareOwner(0,Key(0),sources)); Sources(0,sources);
    sources[3].vertexCount=129; Check(!palette->PrepareOwner(0,Key(0),sources)); Sources(0,sources);
    sources[1].mesh=sources[0].mesh; Check(!palette->PrepareOwner(0,Key(0),sources)); Sources(0,sources);
    sources[0].instanceIndex=1; Check(!palette->PrepareOwner(0,Key(0),sources)); Sources(0,sources);
    const std::uint32_t offsets[]{0,9872,17648,23856};
    for(std::uint32_t owner=0;owner<4;++owner) {
        Sources(owner,sources); Check(palette->PrepareOwner(owner,Key(owner),sources));
        Check(!palette->PrepareOwner(owner,Key(owner),sources));
        for(std::uint32_t state=0;state<256;++state) {
            auto* patch=palette->Select(owner,Key(owner),state,true);
            Check(patch && patch->count==4 && ValidatePlan(*patch));
            for(std::uint32_t mesh=0;mesh<4;++mesh) {
                const auto& b=patch->bindings[mesh];
                Check(b.targetByteOffset==state*PaletteStateBytes+offsets[mesh]);
                Check(b.buffer==Wrapper && b.bufferBytes==PaletteBytes);
                Check(b.mesh==sources[mesh].mesh && b.streamRecord==sources[mesh].streamRecord);
            }
        }
    }
    auto* old=palette->Select(0,Key(0),128,true);
    auto* newer=palette->Select(0,Key(0),255,true);
    auto* other=palette->Select(1,Key(1),0,true);
    Check(old && newer && other && old!=newer && newer!=other);
    Sources(0,sources);
    Check(Draw(newer,sources[0])); Check(lastOffset==255*PaletteStateBytes);
    Check(Draw(old,sources[0])); Check(lastOffset==128*PaletteStateBytes); // Deferred old borrower remains valid.
    Check(!Draw(other,sources[0])); // Same immutable buffer, different owner identities.
    auto absent=sources[0]; absent.mesh=reinterpret_cast<void*>(std::uintptr_t{0x9999});
    Check(!Draw(old,absent)); // Untargeted/native stream fallback.
    Check(!palette->Select(0,Key(0),256,true));
    Check(!palette->Select(0,Key(0),128,false));
    Check(palette->Select(0,Key(0),128,true)==old); // Transient fingerprint refusal is recoverable.
    auto stale=Key(0); ++stale.generation; Check(!palette->Select(0,stale,128,true));
    stale=Key(0); ++stale.model; Check(!palette->Select(0,stale,128,true));
    palette->RetireOwner(0);
    Check(!palette->Select(0,Key(0),128,true)); Check(!Draw(old,sources[0]));
    Check(!palette->PrepareOwner(0,Key(0),sources));
    palette->Disable();
    for(std::uint32_t owner=0;owner<4;++owner)
        for(std::uint32_t state=0;state<256;++state) Check(!palette->Select(owner,Key(owner),state,true));
    Sources(1,sources); Check(!Draw(other,sources[0]));
    Check(!palette->PrepareOwner(1,Key(1),sources));
    Sources(0,sources);
    auto single = std::make_unique<PaletteSelection>(Wrapper,PaletteBytes,BindMock,1);
    Check(single->PrepareOwner(0,Key(0),sources));
    Check(!single->PrepareOwner(1,Key(1),sources));
    Check(!single->Select(1,Key(1),128,true));
    Check(single->Select(0,Key(0),128,true)!=nullptr);
    single->Disable();
    Check(!single->Select(0,Key(0),128,true));
    for (const auto capacity : {0u,5u,UINT32_MAX}) {
        auto invalid = std::make_unique<PaletteSelection>(Wrapper,PaletteBytes,BindMock,capacity);
        Check(!invalid->PrepareOwner(0,Key(0),sources));
        Check(!invalid->Select(0,Key(0),0,true));
        invalid->Disable();
    }
    Check(binds==2);
    std::printf("PASS: %zu palette checks; 4 owners, 256 immutable states, shared read-only wrapper, deferred selection, fallback and terminal disable; no game calls\n",checks);
}
