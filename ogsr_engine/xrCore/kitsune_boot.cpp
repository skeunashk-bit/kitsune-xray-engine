// Kitsune X-Ray Engine: early boot log (bin_kxr\kxr_boot.log), written before the engine log exists.
#include "stdafx.h"
#include <cstdio>

XRCORE_API void kxr_boot_log(const char* fmt, ...)
{
    static char path[MAX_PATH] = {};
    static bool first = true;
    if (!path[0])
    {
        GetModuleFileNameA(nullptr, path, MAX_PATH);
        char* s = strrchr(path, '\\');
        if (s)
            strcpy_s(s + 1, MAX_PATH - (s + 1 - path), "kxr_boot.log");
        else
            strcpy_s(path, "kxr_boot.log");
    }
    FILE* f = nullptr;
    if (fopen_s(&f, path, first ? "wb" : "ab") != 0 || !f)
        return;
    first = false;
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(f, "[%02d:%02d:%02d.%03d] ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list a;
    va_start(a, fmt);
    vfprintf(f, fmt, a);
    va_end(a);
    fputs("\r\n", f);
    fclose(f);
}
