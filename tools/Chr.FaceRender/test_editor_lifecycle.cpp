#include "editor_lifecycle.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <thread>

using namespace chr::render;
namespace {
unsigned checks = 0;
void Check(bool ok) { ++checks; if (!ok) { std::fprintf(stderr, "FAIL check %u\n", checks); std::exit(1); } }
const std::uintptr_t avatars[4]{0x1000,0x2000,0x3000,0x4000};
PreviewIdentity Identity(unsigned slot) { return {0x5000 + slot,0x6000 + slot,0x7000 + slot,0x8000,0x9000 + slot}; }
EditorSelection Select(EditorLifecycle& state, const EditorLifecycle::Guard& guard, unsigned slot) {
    const auto identity = Identity(slot);
    return state.Select(guard,identity.model,identity.resource,identity.resourceContext);
}
void Basics() {
    EditorLifecycle state;
    RetiredGenerations retired;
    const int payloads[]{11,22,33,44,55};
    EditorLifecycle::Guard guard(state);
    auto bad = std::uintptr_t{0};
    const std::uintptr_t duplicates[4]{1,2,3,3}, missing[4]{1,2,3,0};
    Check(!state.BeginEditor(guard,bad,avatars));
    Check(!state.BeginEditor(guard,0x50,duplicates));
    Check(!state.BeginEditor(guard,0x50,missing));
    const auto editor = state.BeginEditor(guard,0x50,avatars);
    Check(bool(editor));
    Check(!state.BeginEditor(guard,0x50,avatars)); // No silent replacement of a live editor.
    Check(!state.CurrentEditor(guard,0x51));
    Check(!state.CurrentPreview(guard,editor,4,avatars[0]));
    Check(!state.CurrentPreview(guard,editor,0,avatars[1]));
    const auto preview = state.CurrentPreview(guard,editor,0,avatars[0]);
    Check(bool(preview));
    auto identity = Identity(0); identity.part = 0;
    Check(!state.Reserve(guard,preview,identity,retired));
    const auto ticket = state.Reserve(guard,preview,Identity(0),retired);
    Check(ticket.ordinal == 1);
    Check(!state.Reserve(guard,preview,Identity(0),retired));
    Check(!Select(state,guard,0));
    Check(!state.SetInput(guard,ticket,118,true));
    Check(!state.Publish(guard,ticket,nullptr));
    Check(state.Publish(guard,ticket,payloads));
    Check(!state.Publish(guard,ticket,payloads+1));
    Check(!Select(state,guard,0));
    Check(state.SetInput(guard,ticket,118,true));
    const auto old = Select(state,guard,0);
    Check(old && old.scalar == 118 && old.generation->payload == payloads);
    Check(!state.Select(guard,Identity(0).model,Identity(0).resource+1,Identity(0).resourceContext));
    Check(!state.Select(guard,Identity(0).model,Identity(0).resource,Identity(0).resourceContext+1));
    Check(state.SetInput(guard,ticket,255,false));
    Check(!Select(state,guard,0));
    Check(state.SetInput(guard,ticket,255,true));
    Check(Select(state,guard,0).scalar == 255);
    Check(old.scalar == 118); // Owned scalar copy is not a reference into mutable UI state.
    const auto other = state.CurrentPreview(guard,editor,1,avatars[1]);
    Check(!state.Reserve(guard,other,Identity(0),retired)); // Ambiguous currently-owned model refused.
    const auto reset = state.BeginMutation(guard,editor,avatars[0],PreviewChange::Reset,retired);
    Check(bool(reset)); Check(retired.count == 1 && retired.records[0] == old.generation);
    Check(!Select(state,guard,0));
    Check(!state.SetInput(guard,ticket,118,true));
    Check(!state.CurrentPreview(guard,editor,0,avatars[0]));
    const auto prefree = state.BeginMutation(guard,editor,avatars[0],PreviewChange::PreFree,retired);
    Check(bool(prefree)); Check(retired.count == 1);
    Check(state.EndMutation(guard,reset));
    Check(!state.EndMutation(guard,reset)); // Duplicate completion cannot reopen a nested free.
    Check(!state.CurrentPreview(guard,editor,0,avatars[0]));
    Check(state.EndMutation(guard,prefree));
    auto rebuilt = state.CurrentPreview(guard,editor,0,avatars[0]);
    Check(rebuilt && rebuilt.revision != preview.revision);
    Check(!state.Reserve(guard,preview,Identity(0),retired));
    const auto replacement = state.Reserve(guard,rebuilt,Identity(0),retired);
    Check(replacement.ordinal == 2); // Same native addresses, different immutable generation.
    Check(state.Publish(guard,replacement,payloads+1));
    Check(state.SetInput(guard,replacement,0,true));
    Check(Select(state,guard,0).generation != old.generation);
    Check(*static_cast<const int*>(old.generation->payload) == 11);
    Check(old.generation->ticket.ordinal == 1 && old.generation->identity.model == Identity(0).model);
    const auto pending = state.Reserve(guard,other,Identity(1),retired);
    Check(bool(pending));
    const auto setupReset = state.BeginMutation(guard,editor,avatars[1],PreviewChange::Reset,retired);
    Check(bool(setupReset));
    Check(!state.Publish(guard,pending,payloads+2)); // Deterministic late worker rejection.
    Check(retired.count == 1); // Unpublished records have no deferred helper to disable.
    Check(bool(Select(state,guard,0))); // Another preview's reset stays isolated.
    Check(state.EndMutation(guard,setupReset));
    const auto freshOther = state.CurrentPreview(guard,editor,1,avatars[1]);
    Check(bool(freshOther));
    const auto pendingAgain = state.Reserve(guard,freshOther,Identity(1),retired);
    Check(bool(pendingAgain));
    const auto destroy = state.BeginMutation(guard,editor,avatars[0],PreviewChange::Destroy,retired);
    Check(destroy && retired.count == 2);
    Check(state.EndMutation(guard,destroy));
    Check(!state.CurrentPreview(guard,editor,0,avatars[0])); // A destructor cannot reopen a binding.
    Check(!state.BeginMutation(guard,editor,0xdead,PreviewChange::Reset,retired));
    Check(state.EndEditor(guard,editor,retired));
    Check(!state.Publish(guard,pendingAgain,payloads+3));
    const auto reopened = state.BeginEditor(guard,0x50,avatars);
    Check(reopened && reopened.epoch != editor.epoch);
    Check(!state.EndEditor(guard,editor,retired));
    Check(!state.EndMutation(guard,prefree));
    Check(!state.Publish(guard,replacement,payloads+2));
    Check(!state.CurrentPreview(guard,editor,0,avatars[0]));
    Check(bool(state.CurrentPreview(guard,reopened,0,avatars[0])));
    state.Disable(guard,retired);
    Check(state.Disabled(guard));
    Check(!state.BeginEditor(guard,0x50,avatars));
    Check(!state.CurrentEditor(guard,0x50));
    Check(!Select(state,guard,0));
}
void Exhaustion() {
    EditorLifecycle state;
    RetiredGenerations retired;
    static_assert(RetainedEditorGenerations % EditorPreviewSlots == 0);
    constexpr auto sessions = RetainedEditorGenerations / EditorPreviewSlots;
    int payloads[RetainedEditorGenerations]{};
    const RetainedGeneration* saved[RetainedEditorGenerations]{};
    EditorLifecycle::Guard guard(state);
    EditorEpoch lastEditor;
    for (unsigned session=0; session<sessions; ++session) {
        const auto editor = state.BeginEditor(guard,0x50,avatars);
        Check(bool(editor));
        for (unsigned slot=0; slot<4; ++slot) {
            const auto ticket = state.Reserve(guard,state.CurrentPreview(guard,editor,slot,avatars[slot]),Identity(slot),retired);
            const auto n = session*4+slot; payloads[n] = int(n);
            Check(ticket.ordinal == n+1);
            Check(state.Publish(guard,ticket,payloads+n));
            Check(state.SetInput(guard,ticket,118,true));
            saved[n] = Select(state,guard,slot).generation;
            Check(saved[n] != nullptr);
        }
        if (session + 1 < sessions) Check(state.EndEditor(guard,editor,retired));
        else lastEditor = editor;
    }
    Check(retired.count == RetainedEditorGenerations - EditorPreviewSlots &&
        state.UsedGenerations(guard) == RetainedEditorGenerations);
    Check(state.RetirePreview(guard,state.CurrentPreview(guard,lastEditor,0,avatars[0]),retired));
    Check(retired.count == RetainedEditorGenerations - EditorPreviewSlots + 1);
    Check(!state.Reserve(guard,state.CurrentPreview(guard,lastEditor,0,avatars[0]),Identity(0),retired));
    Check(state.Disabled(guard)); Check(retired.count == RetainedEditorGenerations);
    Check(!state.BeginEditor(guard,0x50,avatars)); // Exhaustion is terminal; no ordinal reuse.
    for (unsigned slot=0;slot<4;++slot) Check(!Select(state,guard,slot));
    for (unsigned n=0;n<RetainedEditorGenerations;++n) {
        Check(retired.records[n] == saved[n]);
        Check(*static_cast<const int*>(saved[n]->payload) == int(n));
        Check(saved[n]->ticket.ordinal == n+1);
        Check(!state.Publish(guard,saved[n]->ticket,payloads+n));
        Check(!state.SetInput(guard,saved[n]->ticket,118,true));
    }
    Check(state.UsedGenerations(guard) == RetainedEditorGenerations);
    // Nested mutation overflow is a separate bounded fail-closed condition.
    EditorLifecycle nested;
    EditorLifecycle::Guard nestedGuard(nested);
    RetiredGenerations none;
    const auto e = nested.BeginEditor(nestedGuard,0x50,avatars);
    for (unsigned i=0;i<8;++i) Check(bool(nested.BeginMutation(nestedGuard,e,avatars[0],PreviewChange::Reset,none)));
    Check(!nested.BeginMutation(nestedGuard,e,avatars[0],PreviewChange::PreFree,none));
    Check(nested.Disabled(nestedGuard));
    // A guard for another registry cannot authorize access.
    Check(!state.CurrentEditor(nestedGuard,0x50));
}
void Races() {
    // Publication vs reset may linearize either way. After both complete, no
    // selection may survive, and a late publication can never resurrect it.
    for (unsigned run=0;run<64;++run) {
        EditorLifecycle state;
        RetiredGenerations retired;
        EditorEpoch editor; GenerationTicket ticket;
        const int payload = 123;
        { EditorLifecycle::Guard guard(state);
          editor = state.BeginEditor(guard,0x50,avatars);
          ticket = state.Reserve(guard,state.CurrentPreview(guard,editor,0,avatars[0]),Identity(0),retired); }
        std::atomic<bool> start{false};
        std::thread publish([&] {
            while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
            EditorLifecycle::Guard guard(state);
            if (state.Publish(guard,ticket,&payload)) state.SetInput(guard,ticket,255,true);
        });
        std::thread reset([&] {
            while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
            EditorLifecycle::Guard guard(state);
            auto token = state.BeginMutation(guard,editor,avatars[0],PreviewChange::Reset,retired);
            state.EndMutation(guard,token);
        });
        start.store(true,std::memory_order_release);
        publish.join(); reset.join();
        EditorLifecycle::Guard guard(state);
        Check(!Select(state,guard,0));
        Check(!state.Publish(guard,ticket,&payload));
        Check(!state.SetInput(guard,ticket,118,true));
        Check(retired.count <= 1);
    }
    EditorLifecycle state;
    RetiredGenerations retired;
    GenerationTicket ticket;
    const int payload = 456;
    { EditorLifecycle::Guard guard(state);
      const auto editor = state.BeginEditor(guard,0x50,avatars);
      ticket = state.Reserve(guard,state.CurrentPreview(guard,editor,0,avatars[0]),Identity(0),retired);
      Check(state.Publish(guard,ticket,&payload)); }
    std::atomic<bool> failed{false};
    std::thread update([&] {
        for (unsigned i=0;i<10000;++i) {
            EditorLifecycle::Guard guard(state);
            if (!state.SetInput(guard,ticket,(i&1) ? 118 : 255,(i%3)!=0)) failed.store(true);
        }
    });
    std::thread draw([&] {
        for (unsigned i=0;i<10000;++i) {
            EditorSelection borrowed;
            { EditorLifecycle::Guard guard(state); borrowed = Select(state,guard,0); }
            if (borrowed && ((borrowed.scalar!=118 && borrowed.scalar!=255) ||
                *static_cast<const int*>(borrowed.generation->payload)!=456)) failed.store(true);
        }
    });
    update.join(); draw.join(); Check(!failed.load());
    // Preparing worker loses to terminal disable; it must retain/discard its own
    // unshared payload, and cannot commit after the registry is disabled.
    { EditorLifecycle::Guard guard(state); state.Disable(guard,retired);
      Check(!state.Publish(guard,ticket,&payload)); Check(!Select(state,guard,0)); }
}
} // namespace
int main() {
    Basics(); Exhaustion(); Races();
    std::printf("PASS: %u editor lifecycle checks; epochs, 4 previews, %zu retained generations, nested mutation, races, no engine calls\n",checks,RetainedEditorGenerations);
}
