// Original off-process tests. Include in the runtime test namespace after Check.
unsigned standaloneHookMode = 0, standaloneHookFlushes = 0, standaloneHookFatals = 0;
StandaloneInstallContext* standaloneHookContext = nullptr;
void StandaloneHookTestFatal(void*) { ++standaloneHookFatals; }
BOOL WINAPI StandaloneHookTestFlush(HANDLE, LPCVOID, SIZE_T) {
    ++standaloneHookFlushes;
    // Simulate a third pointer changing after validation, so the two successful
    // CAS publications must be rolled back when the third one refuses.
    if (standaloneHookMode == 6 && standaloneHookFlushes == 2)
        *standaloneHookContext->pointers[2].address = reinterpret_cast<void*>(uintptr_t{77});
#ifdef CHR_FACE_RENDER_THUMBNAILS
    if(standaloneHookMode==7&&standaloneHookFlushes==2)
        *standaloneHookContext->pointers[4].address=reinterpret_cast<void*>(uintptr_t{77});
#endif
    return !((standaloneHookMode == 1 && standaloneHookFlushes == 1)
        || (standaloneHookMode == 2 && standaloneHookFlushes == 2)
        || (standaloneHookMode == 3 && (standaloneHookFlushes == 1 || standaloneHookFlushes == 2)));
}
void TestStandaloneHooks() {
    // Captured 041 live and disk bytes match; the previous ten-byte guard
    // omitted the REX prefix at offset7 and refused this supported executable.
    constexpr unsigned char recorded[]{0x48,0x8b,0xc1,0x48,0x8b,0x49,0x20,0x48,
        0xff,0x60,0x28,0x90,0xb6,0x6c,0x63,0xb1};
    Check(StandaloneUpdateEntryMatches(recorded, sizeof(recorded)));
    Check(StandaloneUpdateEntryMatches(recorded, 11));
    Check(!StandaloneUpdateEntryMatches(recorded, 10));
    Check(!StandaloneUpdateEntryMatches(nullptr, sizeof(recorded)));
    constexpr unsigned char oldWrongGuard[]{0x48,0x8b,0xc1,0x48,0x8b,0x49,0x20,0xff,0x60,0x28};
    Check(!StandaloneUpdateEntryMatches(oldWrongGuard, sizeof(oldWrongGuard)));
    for (size_t i = 0; i < sizeof(recorded); ++i) {
        unsigned char changed[sizeof(recorded)];
        memcpy(changed, recorded, sizeof(recorded)); changed[i] ^= 1;
        // Bytes after the unconditional jump are deliberately not fallthrough.
        Check(StandaloneUpdateEntryMatches(changed, sizeof(changed)) == (i >= 11));
    }
    for (standaloneHookMode = 0; standaloneHookMode <
#ifdef CHR_FACE_RENDER_THUMBNAILS
        8
#else
        7
#endif
        ; ++standaloneHookMode) {
        StandaloneInstallContext c{};
        standaloneHookContext = &c;
        c.native.flush = StandaloneHookTestFlush; c.native.fatal = StandaloneHookTestFatal;
        unsigned char code[2][6]{};
        void* words[std::size(c.pointers)]{};
#ifdef CHR_FACE_RENDER_THUMBNAILS
        c.thumbnailCode[0]={ThumbnailDispatchBytes,ThumbnailDispatchBytes,sizeof(ThumbnailDispatchBytes)};
        c.thumbnailCode[1]={ThumbnailWaitBytes,ThumbnailWaitBytes,sizeof(ThumbnailWaitBytes)};
        c.thumbnailCode[2]={ThumbnailDestroyBytes,ThumbnailDestroyBytes,sizeof(ThumbnailDestroyBytes)};
#endif
        standaloneHookFlushes = standaloneHookFatals = 0;
        for (size_t i = 0; i < 2; ++i) {
            c.text[i].address = code[i]; c.text[i].size = i ? 5 : 6;
            for (size_t j = 0; j < c.text[i].size; ++j) {
                code[i][j] = c.text[i].before[j] = static_cast<unsigned char>(10 + i + j);
                c.text[i].after[j] = static_cast<unsigned char>(40 + i + j);
            }
        }
        for (size_t i = 0; i < std::size(c.pointers); ++i) {
            words[i] = reinterpret_cast<void*>(uintptr_t{100} + i);
            c.pointers[i] = {&words[i], words[i], reinterpret_cast<void*>(uintptr_t{200} + i), false};
        }
        if (standaloneHookMode == 4) words[1] = reinterpret_cast<void*>(uintptr_t{99});
        if (standaloneHookMode == 5) code[0][0] = 99;
        standaloneInstallStage.store(StandaloneInstallStage::ThreadFreeze, std::memory_order_relaxed);
        Check(StandaloneWriteFrozen(&c) == (standaloneHookMode == 0));
        constexpr StandaloneInstallStage expectedStages[]{StandaloneInstallStage::ThreadFreeze,
            StandaloneInstallStage::FrozenTextFlush, StandaloneInstallStage::FrozenTextFlush,
            StandaloneInstallStage::RollbackFailed, StandaloneInstallStage::FrozenPointerGuard,
            StandaloneInstallStage::FrozenTextGuard, StandaloneInstallStage::FrozenPointerCas,
            StandaloneInstallStage::FrozenPointerCas};
        constexpr const char* expectedNames[]{"ThreadFreeze", "FrozenTextFlush", "FrozenTextFlush",
            "RollbackFailed", "FrozenPointerGuard", "FrozenTextGuard", "FrozenPointerCas", "FrozenPointerCas"};
        Check(standaloneInstallStage.load(std::memory_order_relaxed) == expectedStages[standaloneHookMode]);
        Check(strcmp(StandaloneInstallStageName(), expectedNames[standaloneHookMode]) == 0);
        Check(standaloneHookFatals == (standaloneHookMode == 3 ? 1u : 0u));
        const unsigned expectedFlushes = standaloneHookMode == 0 ? 2 :
            standaloneHookMode == 1 || standaloneHookMode == 3 ? 3 :
            standaloneHookMode == 2 || standaloneHookMode == 6 || standaloneHookMode==7 ? 4 : 0;
        Check(standaloneHookFlushes == expectedFlushes);
        for (size_t i = 0; i < 2; ++i) for (size_t j = 0; j < c.text[i].size; ++j)
            Check(code[i][j] == (standaloneHookMode == 0 ? c.text[i].after[j] :
                standaloneHookMode == 5 && i == 0 && j == 0 ? 99 : c.text[i].before[j]));
        for (size_t i = 0; i < std::size(c.pointers); ++i) {
            const auto expected = standaloneHookMode == 0 ? c.pointers[i].after :
                standaloneHookMode == 4 && i == 1 ? reinterpret_cast<void*>(uintptr_t{99}) :
                ((standaloneHookMode == 6 && i == 2)||(standaloneHookMode==7&&i==4)) ? reinterpret_cast<void*>(uintptr_t{77}) : c.pointers[i].before;
            Check(words[i] == expected);
        }
    }
#ifdef CHR_FACE_RENDER_THUMBNAILS
    const unsigned char* originals[]{ThumbnailDispatchBytes,ThumbnailWaitBytes,ThumbnailDestroyBytes};
    const size_t sizes[]{sizeof(ThumbnailDispatchBytes),sizeof(ThumbnailWaitBytes),sizeof(ThumbnailDestroyBytes)};
    for(size_t which=0;which<3;++which)for(size_t byte=0;byte<sizes[which];++byte){
        StandaloneInstallContext c{};unsigned char changed[21]{};memcpy(changed,originals[which],sizes[which]);changed[byte]^=1;
        for(size_t i=0;i<3;++i)c.thumbnailCode[i]={originals[i],originals[i],sizes[i]};
        c.thumbnailCode[which].address=changed;standaloneHookFlushes=0;
        c.native.flush=StandaloneHookTestFlush;c.native.fatal=StandaloneHookTestFatal;
        Check(!StandaloneWriteFrozen(&c));Check(standaloneHookFlushes==0);
        Check(standaloneInstallStage.load()==StandaloneInstallStage::ThumbnailDispatchGuard);
    }
#endif
    standaloneHookContext = nullptr;
    // This creates private test memory only; it is never installed or executed.
    auto trampoline = static_cast<unsigned char*>(StandaloneResetTrampoline(0x12345678));
    Check(trampoline != nullptr);
    constexpr unsigned char expected[]{0x40,0x53,0x48,0x83,0xec,0x20,0xff,0x25,0,0,0,0};
    Check(memcmp(trampoline, expected, sizeof(expected)) == 0);
    uintptr_t target;
    memcpy(&target, trampoline + 12, sizeof(target));
    Check(target == 0x12345678);
    VirtualFree(trampoline, 0, MEM_RELEASE);
}
