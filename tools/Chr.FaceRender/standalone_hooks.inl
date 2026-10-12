// Original startup installer; no recovered game implementation.
// Include inside runtime's anonymous namespace after InstallBothCalls.
// The five typed originalStandalone* globals and wrappers are declared earlier.
// Install once, before installed=true. All allocated executable storage remains
// owned until process exit, including on a refused/partially installed startup.
enum class StandaloneInstallStage : uint32_t {
    NeverAttempted, ResetEntry, PreFreeEntry, PreviewUpdateEntry, PreFreeTarget,
    QueryExport, EditorUpdateSlot, EditorDestroySlot, PreviewUpdateSlot,
    ResetTrampoline, ResetRelay, PreFreeRelay, InventoryBuffer, PagePlan,
    PageProtect, ThreadFreeze, FrozenTextGuard, FrozenPointerGuard,
    FrozenTextFlush, FrozenPointerCas, RollbackFailed, PageRestore, Installed
#ifdef CHR_FACE_RENDER_THUMBNAILS
    ,ThumbnailInitPlaySlot,ThumbnailGridDestroySlot,ThumbnailDispatchGuard
#endif
};
std::atomic<StandaloneInstallStage> standaloneInstallStage{StandaloneInstallStage::NeverAttempted};
static_assert(std::atomic<StandaloneInstallStage>::is_always_lock_free);
const char* StandaloneInstallStageName() noexcept {
    switch (standaloneInstallStage.load(std::memory_order_relaxed)) {
#define CHR_INSTALL_STAGE_NAME(name) case StandaloneInstallStage::name: return #name
        CHR_INSTALL_STAGE_NAME(NeverAttempted); CHR_INSTALL_STAGE_NAME(ResetEntry);
        CHR_INSTALL_STAGE_NAME(PreFreeEntry); CHR_INSTALL_STAGE_NAME(PreviewUpdateEntry);
        CHR_INSTALL_STAGE_NAME(PreFreeTarget); CHR_INSTALL_STAGE_NAME(QueryExport);
        CHR_INSTALL_STAGE_NAME(EditorUpdateSlot); CHR_INSTALL_STAGE_NAME(EditorDestroySlot);
        CHR_INSTALL_STAGE_NAME(PreviewUpdateSlot); CHR_INSTALL_STAGE_NAME(ResetTrampoline);
        CHR_INSTALL_STAGE_NAME(ResetRelay); CHR_INSTALL_STAGE_NAME(PreFreeRelay);
        CHR_INSTALL_STAGE_NAME(InventoryBuffer); CHR_INSTALL_STAGE_NAME(PagePlan);
        CHR_INSTALL_STAGE_NAME(PageProtect); CHR_INSTALL_STAGE_NAME(ThreadFreeze);
        CHR_INSTALL_STAGE_NAME(FrozenTextGuard); CHR_INSTALL_STAGE_NAME(FrozenPointerGuard);
        CHR_INSTALL_STAGE_NAME(FrozenTextFlush); CHR_INSTALL_STAGE_NAME(FrozenPointerCas);
        CHR_INSTALL_STAGE_NAME(RollbackFailed); CHR_INSTALL_STAGE_NAME(PageRestore);
        CHR_INSTALL_STAGE_NAME(Installed);
#ifdef CHR_FACE_RENDER_THUMBNAILS
        CHR_INSTALL_STAGE_NAME(ThumbnailInitPlaySlot);CHR_INSTALL_STAGE_NAME(ThumbnailGridDestroySlot);CHR_INSTALL_STAGE_NAME(ThumbnailDispatchGuard);
#endif
#undef CHR_INSTALL_STAGE_NAME
    }
    return "Unknown";
}
bool StandaloneUpdateEntryMatches(const unsigned char* bytes, size_t byteCount) noexcept {
    // Exact live+disk entry041: MOV RAX,RCX; MOV RCX,[RCX+20]; JMP [RAX+28].
    // The REX.W prefix before FF belongs to the third instruction. Its omission
    // in the original ten-byte guard rejected an otherwise supported image.
    constexpr unsigned char expected[]{0x48,0x8b,0xc1,0x48,0x8b,0x49,0x20,0x48,0xff,0x60,0x28};
    return bytes && byteCount >= sizeof(expected) && !memcmp(bytes, expected, sizeof(expected));
}
struct StandaloneTextPatch {
    unsigned char* address = nullptr;
    unsigned char before[6]{};
    unsigned char after[6]{};
    size_t size = 0;
};
struct StandalonePointerPatch {
    void* volatile* address = nullptr;
    void* before = nullptr;
    void* after = nullptr;
    bool changed = false;
};
#ifdef CHR_FACE_RENDER_THUMBNAILS
constexpr unsigned char ThumbnailDispatchBytes[]{0x4c,0x63,0x43,0x40,0x4d,0x03,0xc0,0x48,0x8b,0x43,0x08,0x48,0x8b,0xd6,0x48,0x8b,0xcb,0x42,0xff,0x14,0xc0};
constexpr unsigned char ThumbnailWaitBytes[]{0xe9,0x14,0x94,0x0d,0x00};
constexpr unsigned char ThumbnailDestroyBytes[]{0x48,0x89,0x5c,0x24,0x10,0x48,0x89,0x6c,0x24,0x20,0x48,0x89,0x4c,0x24,0x08,0x56};
struct StandaloneCodeGuard {const unsigned char* address=nullptr;const unsigned char* expected=nullptr;size_t count=0;};
bool StandaloneCodeMatches(const StandaloneCodeGuard& value) noexcept {
    return value.address&&value.expected&&value.count&&value.count<=21&&!memcmp(value.address,value.expected,value.count);
}
#endif
struct StandaloneInstallContext {
    // NativeInventory/Open/etc deliberately receive this first subobject.
    FreezeContext native{};
    StandaloneTextPatch text[2]{};
    StandalonePointerPatch pointers[
#ifdef CHR_FACE_RENDER_THUMBNAILS
        5
#else
        3
#endif
    ]{};
#ifdef CHR_FACE_RENDER_THUMBNAILS
    StandaloneCodeGuard thumbnailCode[3]{};
#endif
};
static_assert(offsetof(StandaloneInstallContext, native) == 0);

bool StandaloneRestoreFrozen(StandaloneInstallContext& c) noexcept {
    bool restored = true;
    for (auto& p : c.pointers) if (p.changed) {
        if (InterlockedCompareExchangePointer(p.address, p.before, p.after) != p.after)
            restored = false;
        else p.changed = false;
    }
    for (const auto& p : c.text) memcpy(p.address, p.before, p.size);
    for (const auto& p : c.text)
        if (!c.native.flush(c.native.process, p.address, p.size)) restored = false;
    if (!restored) {
        standaloneInstallStage.store(StandaloneInstallStage::RollbackFailed, std::memory_order_relaxed);
        c.native.fatal(&c.native);
    }
    return restored;
}

bool StandaloneWriteFrozen(void* opaque) noexcept {
    auto& c = *static_cast<StandaloneInstallContext*>(opaque);
#ifdef CHR_FACE_RENDER_THUMBNAILS
    // Repeat exact thumbnail ABI/entry guards after the stable thread inventory.
    for(const auto& guard:c.thumbnailCode)if(!StandaloneCodeMatches(guard)){
        standaloneInstallStage.store(StandaloneInstallStage::ThumbnailDispatchGuard,std::memory_order_relaxed);return false;
    }
#endif
    // All byte/pointer guards are repeated after the stable thread inventory.
    for (const auto& p : c.text)
        if (!p.address || p.size < 5 || p.size > sizeof(p.before)
            || memcmp(p.address, p.before, p.size)) {
            standaloneInstallStage.store(StandaloneInstallStage::FrozenTextGuard, std::memory_order_relaxed);
            return false;
        }
    for (const auto& p : c.pointers)
        if (!p.address || InterlockedCompareExchangePointer(p.address, p.before, p.before) != p.before)
        {
            standaloneInstallStage.store(StandaloneInstallStage::FrozenPointerGuard, std::memory_order_relaxed);
            return false;
        }
    for (const auto& p : c.text) {
        memcpy(p.address, p.after, p.size);
        if (!c.native.flush(c.native.process, p.address, p.size)) {
            standaloneInstallStage.store(StandaloneInstallStage::FrozenTextFlush, std::memory_order_relaxed);
            StandaloneRestoreFrozen(c);
            return false;
        }
    }
    for (auto& p : c.pointers) {
        if (InterlockedCompareExchangePointer(p.address, p.after, p.before) != p.before) {
            standaloneInstallStage.store(StandaloneInstallStage::FrozenPointerCas, std::memory_order_relaxed);
            StandaloneRestoreFrozen(c);
            return false;
        }
        p.changed = true;
    }
    return true;
}

void* StandaloneResetTrampoline(uintptr_t continuation) noexcept {
    // Displaced instructions: REX PUSH RBX; SUB RSP,20. Neither is relative.
    // RIP-indirect jump preserves every register, including the incoming RAX.
    constexpr unsigned char prologue[]{0x40,0x53,0x48,0x83,0xec,0x20};
    auto memory = static_cast<unsigned char*>(VirtualAlloc(nullptr, 4096,
        MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (!memory) return nullptr;
    memcpy(memory, prologue, sizeof(prologue));
    constexpr unsigned char jump[]{0xff,0x25,0,0,0,0};
    memcpy(memory + sizeof(prologue), jump, sizeof(jump));
    memcpy(memory + sizeof(prologue) + sizeof(jump), &continuation, sizeof(continuation));
    DWORD previous;
    if (!VirtualProtect(memory, 4096, PAGE_EXECUTE_READ, &previous)
        || !FlushInstructionCache(GetCurrentProcess(), memory, 20)) {
        VirtualFree(memory, 0, MEM_RELEASE);
        return nullptr;
    }
    return memory;
}

bool InstallLifecycleHooks() noexcept {
    constexpr unsigned char resetBytes[]{0x40,0x53,0x48,0x83,0xec,0x20};
    constexpr unsigned char freeBytes[]{0xe9,0xfe,0x6b,0xa4,0x00};
    auto reset = reinterpret_cast<unsigned char*>(base + 0xcfadf0);
    auto preFree = reinterpret_cast<unsigned char*>(base + 0xcfc560);
    standaloneInstallStage.store(StandaloneInstallStage::ResetEntry, std::memory_order_relaxed);
    if (memcmp(reset, resetBytes, sizeof(resetBytes))) return false;
    standaloneInstallStage.store(StandaloneInstallStage::PreFreeEntry, std::memory_order_relaxed);
    if (memcmp(preFree, freeBytes, sizeof(freeBytes))) return false;
    standaloneInstallStage.store(StandaloneInstallStage::PreviewUpdateEntry, std::memory_order_relaxed);
    if (!StandaloneUpdateEntryMatches(reinterpret_cast<const unsigned char*>(base + 0xcfa480), 11)) return false;
    standaloneInstallStage.store(StandaloneInstallStage::PreFreeTarget, std::memory_order_relaxed);
    int32_t oldJump;
    memcpy(&oldJump, preFree + 1, sizeof(oldJump));
    if (reinterpret_cast<uintptr_t>(preFree + 5) + static_cast<intptr_t>(oldJump) != base + 0x1743163)
        return false;

    StandaloneInstallContext c{};
    c.native.process = GetCurrentProcess();
    c.native.processId = GetCurrentProcessId();
    c.native.threadId = GetCurrentThreadId();
    const auto ntdll = GetModuleHandleW(L"ntdll.dll");
    const auto query = ntdll ? GetProcAddress(ntdll, "NtQuerySystemInformation") : nullptr;
    standaloneInstallStage.store(StandaloneInstallStage::QueryExport, std::memory_order_relaxed);
    if (!query) return false;
    memcpy(&c.native.query, &query, sizeof(query));
    c.pointers[0] = {reinterpret_cast<void* volatile*>(base + 0x2c52eb8),
        reinterpret_cast<void*>(base + 0x9680d0), reinterpret_cast<void*>(&StandaloneEditorUpdate), false};
    c.pointers[1] = {reinterpret_cast<void* volatile*>(base + 0x2c52eb0),
        reinterpret_cast<void*>(base + 0x967190), reinterpret_cast<void*>(&StandaloneEditorDestroy), false};
    c.pointers[2] = {reinterpret_cast<void* volatile*>(base + 0x2c977a0),
        reinterpret_cast<void*>(base + 0xcfa480), reinterpret_cast<void*>(&StandalonePreviewUpdate), false};
#ifdef CHR_FACE_RENDER_THUMBNAILS
    c.thumbnailCode[0]={reinterpret_cast<const unsigned char*>(base+0xcfa310),ThumbnailDispatchBytes,sizeof(ThumbnailDispatchBytes)};
    c.thumbnailCode[1]={reinterpret_cast<const unsigned char*>(base+0xcfb0f0),ThumbnailWaitBytes,sizeof(ThumbnailWaitBytes)};
    c.thumbnailCode[2]={reinterpret_cast<const unsigned char*>(base+0x971c70),ThumbnailDestroyBytes,sizeof(ThumbnailDestroyBytes)};
    standaloneInstallStage.store(StandaloneInstallStage::ThumbnailDispatchGuard,std::memory_order_relaxed);
    for(const auto& guard:c.thumbnailCode)if(!StandaloneCodeMatches(guard))return false;
    c.pointers[3]={reinterpret_cast<void* volatile*>(base+0x39b0980),reinterpret_cast<void*>(base+0xcfb0f0),reinterpret_cast<void*>(&ThumbnailInitPlay),false};
    c.pointers[4]={reinterpret_cast<void* volatile*>(base+0x2c54178),reinterpret_cast<void*>(base+0x971c70),reinterpret_cast<void*>(&ThumbnailGridDestroy),false};
#endif
    constexpr StandaloneInstallStage pointerStages[]{StandaloneInstallStage::EditorUpdateSlot,
        StandaloneInstallStage::EditorDestroySlot, StandaloneInstallStage::PreviewUpdateSlot
#ifdef CHR_FACE_RENDER_THUMBNAILS
        ,StandaloneInstallStage::ThumbnailInitPlaySlot,StandaloneInstallStage::ThumbnailGridDestroySlot
#endif
    };
    for (size_t i = 0; i < std::size(c.pointers); ++i) {
        const auto& p = c.pointers[i];
        standaloneInstallStage.store(pointerStages[i], std::memory_order_relaxed);
        if ((reinterpret_cast<uintptr_t>(p.address) & 7) || *p.address != p.before) return false;
    }

    standaloneInstallStage.store(StandaloneInstallStage::ResetTrampoline, std::memory_order_relaxed);
    auto trampoline = StandaloneResetTrampoline(base + 0xcfadf6);
    if (!trampoline) return false;
    originalStandaloneEditorUpdate = reinterpret_cast<StandaloneEditorUpdateFn>(c.pointers[0].before);
    originalStandaloneEditorDestroy = reinterpret_cast<StandaloneEditorDestroyFn>(c.pointers[1].before);
    originalStandalonePreviewUpdate = reinterpret_cast<StandalonePreviewUpdateFn>(c.pointers[2].before);
#ifdef CHR_FACE_RENDER_THUMBNAILS
    originalThumbnailInitPlay=reinterpret_cast<ThumbnailInitPlayFn>(c.pointers[3].before);
    originalThumbnailGridDestroy=reinterpret_cast<ThumbnailGridDestroyFn>(c.pointers[4].before);
#endif
    originalStandaloneReset = reinterpret_cast<StandalonePreviewMutationFn>(trampoline);
    originalStandalonePreFree = reinterpret_cast<StandalonePreviewMutationFn>(base + 0x1743163);

    c.text[0].address = reset; c.text[0].size = sizeof(resetBytes);
    c.text[1].address = preFree; c.text[1].size = sizeof(freeBytes);
    memcpy(c.text[0].before, resetBytes, sizeof(resetBytes));
    memcpy(c.text[1].before, freeBytes, sizeof(freeBytes));
    void* replacements[]{reinterpret_cast<void*>(&StandaloneReset), reinterpret_cast<void*>(&StandalonePreFree)};
    for (size_t i = 0; i < 2; ++i) {
        standaloneInstallStage.store(i ? StandaloneInstallStage::PreFreeRelay : StandaloneInstallStage::ResetRelay,
            std::memory_order_relaxed);
        auto& p = c.text[i];
        const auto relay = NearbyRelay(reinterpret_cast<uintptr_t>(p.address), replacements[i]);
        int32_t displacement;
        if (!relay || !RelativeOffset(reinterpret_cast<uintptr_t>(p.address + 5),
            reinterpret_cast<uintptr_t>(relay), displacement)) return false;
        p.after[0] = 0xe9; memcpy(p.after + 1, &displacement, sizeof(displacement));
        if (p.size == 6) p.after[5] = 0x90;
    }

    c.native.bufferBytes = 8 * 1024 * 1024;
    standaloneInstallStage.store(StandaloneInstallStage::InventoryBuffer, std::memory_order_relaxed);
    c.native.buffer = VirtualAlloc(nullptr, c.native.bufferBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!c.native.buffer) return false;
    memset(c.native.buffer, 0, c.native.bufferBytes);
    // Protect unique pages once. The two creator slots share a page; protecting
    // each independently would accidentally restore the second one as writable.
    struct Page { uintptr_t address; DWORD protection; bool writable; } pages[
#ifdef CHR_FACE_RENDER_THUMBNAILS
        7
#else
        5
#endif
    ]{};
    SYSTEM_INFO info{}; GetSystemInfo(&info);
    size_t pageCount = 0;
    auto addPage = [&](uintptr_t address, size_t bytes) {
        if (!info.dwPageSize) return false;
        const auto start = address - address % info.dwPageSize;
        if (bytes > info.dwPageSize || address - start > info.dwPageSize - bytes) return false;
        for (size_t i = 0; i < pageCount; ++i) if (pages[i].address == start) return true;
        if (pageCount == std::size(pages)) return false;
        pages[pageCount++].address = start;
        return true;
    };
    bool prepared = true;
    standaloneInstallStage.store(StandaloneInstallStage::PagePlan, std::memory_order_relaxed);
    for (const auto& p : c.text) prepared = addPage(reinterpret_cast<uintptr_t>(p.address), p.size) && prepared;
    for (const auto& p : c.pointers) prepared = addPage(reinterpret_cast<uintptr_t>(p.address), sizeof(void*)) && prepared;
    if (prepared) for (size_t i = 0; i < pageCount; ++i) {
        standaloneInstallStage.store(StandaloneInstallStage::PageProtect, std::memory_order_relaxed);
        auto& page = pages[i];
        if (!VirtualProtect(reinterpret_cast<void*>(page.address), info.dwPageSize,
            PAGE_EXECUTE_READWRITE, &page.protection)) { prepared = false; break; }
        page.writable = true;
    }
    const FreezeOps ops{&c, NativeInventory, NativeOpen, NativeSuspend, NativeInstruction,
        NativeResume, NativeClose, StandaloneWriteFrozen, NativeFatal};
    if (prepared) standaloneInstallStage.store(StandaloneInstallStage::ThreadFreeze, std::memory_order_relaxed);
    FreezeReport report{};
#ifdef CHR_FACE_RENDER_APPEARANCE_VARIANTS
    uint32_t attempts=0;
    const FreezeRetryCallbacks retry{nullptr,
        [](void*,uint32_t milliseconds) { Sleep(milliseconds); },
        [](void*,uint32_t attempt,const FreezeReport& previous) {
            char message[128];sprintf_s(message,"Lifecycle startup freeze refused; retry after thaw (attempt%u of4)",attempt);
            Log(message);LogFreezeFailure("lifecycle startup retry",previous);
        }};
    const bool patched=prepared && FreezeStartupRetry(ops,reinterpret_cast<uintptr_t>(reset),
        reinterpret_cast<uintptr_t>(preFree),sizeof(resetBytes),sizeof(freeBytes),report,attempts,retry,4);
#else
    const bool patched = prepared && FreezeAndWrite(ops, reinterpret_cast<uintptr_t>(reset),
        reinterpret_cast<uintptr_t>(preFree), sizeof(resetBytes), sizeof(freeBytes),&report);
#endif
    if(prepared && !patched) LogFreezeFailure("lifecycle",report);
    bool protectedAgain = true;
    for (size_t i = 0; i < pageCount; ++i) if (pages[i].writable) {
        DWORD unused;
        if (!VirtualProtect(reinterpret_cast<void*>(pages[i].address), info.dwPageSize,
            pages[i].protection, &unused)) protectedAgain = false;
    }
    VirtualFree(c.native.buffer, 0, MEM_RELEASE);
    // A page-protection failure leaves wrappers pass-through because the caller
    // must keep installed=false. Never attempt a running-thread unpatch.
    if (!protectedAgain) standaloneInstallStage.store(StandaloneInstallStage::PageRestore, std::memory_order_relaxed);
    else if (patched) standaloneInstallStage.store(StandaloneInstallStage::Installed, std::memory_order_relaxed);
    return patched && protectedAgain;
}
