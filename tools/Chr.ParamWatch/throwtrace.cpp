// Diagnostic only: logs every C++ exception the game throws (first chance, code 0xE06D7363) with its type name, what() text and the
// game-code return addresses on the throwing thread, to find which function fails for the custom hero. Changes nothing.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace {
HMODULE ownModule = nullptr;
uintptr_t imageBase = 0, imageEnd = 0;
volatile LONG logged = 0;

void Log(const char* message) {
    wchar_t path[32768];
    if (!GetModuleFileNameW(ownModule, path, 32768)) return;
    std::wstring file(path);
    file += L".log";
    HANDLE output = CreateFileW(file.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (output == INVALID_HANDLE_VALUE) return;
    DWORD written;
    WriteFile(output, message, static_cast<DWORD>(strlen(message)), &written, nullptr);
    WriteFile(output, "\r\n", 2, &written, nullptr);
    CloseHandle(output);
}

void TypeName(const EXCEPTION_RECORD* r, char* out, size_t size) {
    out[0] = 0;
    __try {
        if (r->NumberParameters < 4) return;
        const uintptr_t throwInfo = r->ExceptionInformation[2], module = r->ExceptionInformation[3];
        if (!throwInfo || !module) return;
        const int32_t arrayRva = *reinterpret_cast<const int32_t*>(throwInfo + 12);
        const auto* array = reinterpret_cast<const int32_t*>(module + arrayRva);
        if (array[0] < 1) return;
        const uintptr_t catchable = module + array[1];
        const int32_t typeRva = *reinterpret_cast<const int32_t*>(catchable + 4);
        const char* name = reinterpret_cast<const char*>(module + typeRva + 16);
        strncpy_s(out, size, name, _TRUNCATE);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void WhatText(const EXCEPTION_RECORD* r, char* out, size_t size) {
    out[0] = 0;
    __try {
        if (r->NumberParameters < 2) return;
        const uintptr_t object = r->ExceptionInformation[1];
        const char* what = *reinterpret_cast<const char* const*>(object + 8);
        if (what) strncpy_s(out, size, what, _TRUNCATE);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

// Walks the faulting thread's stack with the image's unwind data (exact frames, also for code without frame pointers).
int Unwind(const CONTEXT* start, char* out, size_t size) {
    int len = 0;
    __try {
        CONTEXT c = *start;
        for (int depth = 0; depth < 40 && c.Rip && len + 24 < static_cast<int>(size); ++depth) {
            len += sprintf_s(out + len, size - len, (c.Rip >= imageBase && c.Rip < imageEnd) ? " 0x%llx" : " ext:%llx",
                static_cast<unsigned long long>((c.Rip >= imageBase && c.Rip < imageEnd) ? c.Rip - imageBase : c.Rip));
            DWORD64 moduleBase = 0;
            auto* entry = RtlLookupFunctionEntry(c.Rip, &moduleBase, nullptr);
            if (!entry) { c.Rip = *reinterpret_cast<DWORD64*>(c.Rsp); c.Rsp += 8; continue; }
            void* handlerData = nullptr; DWORD64 frame = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, moduleBase, c.Rip, entry, &c, &handlerData, &frame, nullptr);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { len += sprintf_s(out + len, size - len, " (fault)"); }
    return len;
}

LONG CALLBACK Handler(EXCEPTION_POINTERS* info) {
    const auto* r = info->ExceptionRecord;
    if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && info->ContextRecord->Rip >= imageBase && info->ContextRecord->Rip < imageEnd) {
        if (InterlockedIncrement(&logged) > 40) return EXCEPTION_CONTINUE_SEARCH;
        char text[1400];
        int len = sprintf_s(text, "FAULT tid=%lu tick=%llu rip=0x%llx addr=0x%llx rcx=0x%llx rdx=0x%llx r8=0x%llx unwind:", GetCurrentThreadId(), GetTickCount64(),
            static_cast<unsigned long long>(info->ContextRecord->Rip - imageBase), static_cast<unsigned long long>(r->ExceptionInformation[1]),
            static_cast<unsigned long long>(info->ContextRecord->Rcx), static_cast<unsigned long long>(info->ContextRecord->Rdx), static_cast<unsigned long long>(info->ContextRecord->R8));
        Unwind(info->ContextRecord, text + len, sizeof text - len);
        Log(text);
        return EXCEPTION_CONTINUE_SEARCH;
    }
    if (r->ExceptionCode != 0xE06D7363u) return EXCEPTION_CONTINUE_SEARCH;
    if (InterlockedIncrement(&logged) > 40) return EXCEPTION_CONTINUE_SEARCH;
    char type[128], what[160];
    TypeName(r, type, sizeof type);
    WhatText(r, what, sizeof what);
    void* frames[48]{};
    const USHORT n = RtlCaptureStackBackTrace(0, 48, frames, nullptr);
    char text[1200];
    int len = sprintf_s(text, "THROW tid=%lu tick=%llu type=%s what=%s frames:", GetCurrentThreadId(), GetTickCount64(), type, what);
    for (USHORT i = 0; i < n && len < 1150; ++i) {
        const uintptr_t a = reinterpret_cast<uintptr_t>(frames[i]);
        if (a >= imageBase && a < imageEnd) len += sprintf_s(text + len, sizeof text - len, " 0x%llx", static_cast<unsigned long long>(a - imageBase));
    }
    // Also the raw stack of the throw context, which survives frame-pointer-less code.
    __try {
        const auto* stack = reinterpret_cast<const uintptr_t*>(info->ContextRecord->Rsp);
        len += sprintf_s(text + len, sizeof text - len, " | raw:");
        int shown = 0;
        for (int i = 0; i < 400 && shown < 24 && len < 1150; ++i)
            if (stack[i] >= imageBase && stack[i] < imageEnd) { len += sprintf_s(text + len, sizeof text - len, " 0x%llx", static_cast<unsigned long long>(stack[i] - imageBase)); ++shown; }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    Log(text);
    return EXCEPTION_CONTINUE_SEARCH;
}

DWORD WINAPI Initialize(void*) {
    HMODULE pinned;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(&Initialize), &pinned);
    imageBase = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    auto dos = reinterpret_cast<IMAGE_DOS_HEADER*>(imageBase);
    auto nt = reinterpret_cast<IMAGE_NT_HEADERS*>(imageBase + dos->e_lfanew);
    imageEnd = imageBase + nt->OptionalHeader.SizeOfImage;
    AddVectoredExceptionHandler(1, Handler);
    Log("Throw trace started");
    return 0;
}
}  // namespace

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        ownModule = instance;
        DisableThreadLibraryCalls(instance);
        HANDLE worker = CreateThread(nullptr, 0, Initialize, nullptr, 0, nullptr);
        if (worker) CloseHandle(worker);
    }
    return TRUE;
}
