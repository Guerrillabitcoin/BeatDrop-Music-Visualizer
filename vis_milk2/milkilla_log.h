// milkilla_log.h — registro de eventos y caidas de VisualizadorDrop para depurar el directo de Milkilla.
// Escribe en  <milkilla>\logs\beatdrop.log  (si el exe esta en milkilla\BeatDrop\<carpeta>\)
//         o   <carpeta del exe>\milkilla-logs\beatdrop.log
// Cada linea: fecha hora [pid N deck D] texto. Las dos decks escriben en el mismo archivo.
// Si el proceso se cae: linea "CAIDA" con el codigo de excepcion, el modulo y el ultimo preset,
// y un minidump (crash-<pid>-<fecha>.dmp) en la misma carpeta.
#pragma once
#include <windows.h>
#include <dbghelp.h>
#include <cstdio>
#include <cstdarg>
#include <cwchar>
#include <exception>
#pragma comment(lib, "dbghelp.lib")

namespace MilkillaLog
{
    inline wchar_t* Dir()
    {
        static wchar_t dir[MAX_PATH] = { 0 };
        if (dir[0]) return dir;
        wchar_t exe[MAX_PATH] = { 0 };
        GetModuleFileNameW(NULL, exe, MAX_PATH);
        wchar_t* slash = wcsrchr(exe, L'\\');
        if (slash) *(slash + 1) = 0;
        // ¿Estamos en milkilla\BeatDrop\<carpeta>\ ? -> milkilla\logs
        wchar_t probe[MAX_PATH] = { 0 };
        swprintf_s(probe, L"%s..\\..\\MilkillaDropVJ-bars", exe);
        if (GetFileAttributesW(probe) != INVALID_FILE_ATTRIBUTES)
            swprintf_s(dir, L"%s..\\..\\logs\\", exe);
        else
            swprintf_s(dir, L"%smilkilla-logs\\", exe);
        CreateDirectoryW(dir, NULL);
        return dir;
    }

    inline int Deck()
    {
        wchar_t buf[8] = { 0 };
        DWORD n = GetEnvironmentVariableW(L"MILKILLA_DECK", buf, 8);
        return (n > 0 && n < 8) ? _wtoi(buf) : 0;
    }

    // Ultimo preset que se intento cargar (se escribe en la linea de CAIDA).
    inline wchar_t* LastPreset()
    {
        static wchar_t last[MAX_PATH] = { 0 };
        return last;
    }

    inline void WriteRaw(const wchar_t* text)
    {
        wchar_t path[MAX_PATH];
        swprintf_s(path, L"%sbeatdrop.log", Dir());
        // Rotacion simple: a partir de 4 MB se guarda como beatdrop.old.log
        WIN32_FILE_ATTRIBUTE_DATA fa;
        if (GetFileAttributesExW(path, GetFileExInfoStandard, &fa) && fa.nFileSizeHigh == 0 && fa.nFileSizeLow > 4u * 1024u * 1024u)
        {
            wchar_t old[MAX_PATH];
            swprintf_s(old, L"%sbeatdrop.old.log", Dir());
            MoveFileExW(path, old, MOVEFILE_REPLACE_EXISTING);
        }
        SYSTEMTIME st;
        GetLocalTime(&st);
        wchar_t line[2048];
        swprintf_s(line, L"%04d-%02d-%02d %02d:%02d:%02d.%03d [pid %lu deck %d] %s\r\n",
            st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
            GetCurrentProcessId(), Deck(), text);
        char utf8[4096];
        int len = WideCharToMultiByte(CP_UTF8, 0, line, -1, utf8, sizeof(utf8), NULL, NULL);
        if (len <= 1) return;
        HANDLE h = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE) return;
        DWORD written = 0;
        WriteFile(h, utf8, (DWORD)(len - 1), &written, NULL);
        CloseHandle(h);
    }

    inline void Write(const wchar_t* fmt, ...)
    {
        wchar_t buf[1800];
        va_list ap;
        va_start(ap, fmt);
        _vsnwprintf_s(buf, _TRUNCATE, fmt, ap);
        va_end(ap);
        WriteRaw(buf);
    }

    inline void SetLastPreset(const wchar_t* file)
    {
        if (!file) return;
        wcsncpy_s(LastPreset(), MAX_PATH, file, _TRUNCATE);
    }

    inline void WriteDump(EXCEPTION_POINTERS* ep, wchar_t* outPath, size_t outLen)
    {
        SYSTEMTIME st;
        GetLocalTime(&st);
        swprintf_s(outPath, outLen, L"%scrash-%lu-%04d%02d%02d-%02d%02d%02d.dmp", Dir(), GetCurrentProcessId(),
            st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        HANDLE f = CreateFileW(outPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f == INVALID_HANDLE_VALUE) { outPath[0] = 0; return; }
        MINIDUMP_EXCEPTION_INFORMATION mei;
        mei.ThreadId = GetCurrentThreadId();
        mei.ExceptionPointers = ep;
        mei.ClientPointers = FALSE;
        MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), f,
            (MINIDUMP_TYPE)(MiniDumpWithIndirectlyReferencedMemory | MiniDumpScanMemory | MiniDumpWithThreadInfo),
            ep ? &mei : NULL, NULL, NULL);
        CloseHandle(f);
    }

    inline LONG WINAPI CrashFilter(EXCEPTION_POINTERS* ep)
    {
        static volatile LONG once = 0;
        if (InterlockedExchange(&once, 1) != 0) return EXCEPTION_CONTINUE_SEARCH;
        DWORD code = ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionCode : 0;
        void* addr = ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionAddress : NULL;
        wchar_t mod[MAX_PATH] = L"?";
        HMODULE hm = NULL;
        unsigned long long off = 0;
        if (addr && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                (LPCWSTR)addr, &hm))
        {
            GetModuleFileNameW(hm, mod, MAX_PATH);
            off = (unsigned long long)((char*)addr - (char*)hm);
        }
        const wchar_t* modName = wcsrchr(mod, L'\\') ? wcsrchr(mod, L'\\') + 1 : mod;
        const wchar_t* kind = code == 0xE06D7363 ? L"excepcion C++ sin capturar"
                            : code == 0xC0000005 ? L"acceso a memoria invalido"
                            : code == 0xC00000FD ? L"desbordamiento de pila"
                            : code == 0xC0000374 ? L"memoria (heap) corrupta"
                            : L"excepcion";
        wchar_t dump[MAX_PATH] = { 0 };
        WriteDump(ep, dump, MAX_PATH);
        Write(L"CAIDA %s: codigo 0x%08lX en %s+0x%llX, hilo %lu, ultimo preset: %s, volcado: %s",
            kind, code, modName, off, GetCurrentThreadId(),
            LastPreset()[0] ? LastPreset() : L"(ninguno)", dump[0] ? dump : L"(no se pudo escribir)");
        return EXCEPTION_CONTINUE_SEARCH; // que Windows siga con su informe de error normal
    }

    inline void TerminateHandler()
    {
        Write(L"CAIDA std::terminate (excepcion C++ que nadie capturo), ultimo preset: %s",
            LastPreset()[0] ? LastPreset() : L"(ninguno)");
        wchar_t dump[MAX_PATH] = { 0 };
        WriteDump(NULL, dump, MAX_PATH);
        abort();
    }

    inline void Install()
    {
        SetUnhandledExceptionFilter(CrashFilter);
        std::set_terminate(TerminateHandler);
        wchar_t exe[MAX_PATH] = { 0 };
        GetModuleFileNameW(NULL, exe, MAX_PATH);
        Write(L"inicio %s", wcsrchr(exe, L'\\') ? wcsrchr(exe, L'\\') + 1 : exe);
    }
}
