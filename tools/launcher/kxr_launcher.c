// Kitsune X-Ray Engine launcher. Takes the place of bin\XR_3DA.exe, so Steam and old shortcuts
// start bin_kxr\xrEngine.exe. Hold Shift while starting (or pass -original) to run the original
// engine (bin\XR_3DA_original.exe).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlwapi.h>
#include <wchar.h>

static int run(const wchar_t* exe, const wchar_t* args, const wchar_t* cwd)
{
    static wchar_t cmd[8192];
    _snwprintf(cmd, 8191, L"\"%s\" %s", exe, args);
    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(exe, cmd, NULL, NULL, FALSE, 0, NULL, cwd, &si, &pi))
        return -1;
    // stay alive while the game runs, so Steam counts the play time and the overlay works
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (int)code;
}

int WINAPI wWinMain(HINSTANCE h, HINSTANCE p, LPWSTR args, int show)
{
    (void)h; (void)p; (void)show;
    wchar_t self[MAX_PATH], bin[MAX_PATH], root[MAX_PATH], exe[MAX_PATH], full[8192];
    GetModuleFileNameW(NULL, self, MAX_PATH);
    wcscpy(bin, self);
    PathRemoveFileSpecW(bin);   // ...\bin
    wcscpy(root, bin);
    PathRemoveFileSpecW(root);  // game folder

    const int original = (GetAsyncKeyState(VK_SHIFT) & 0x8000) || wcsstr(args, L"-original");
    _snwprintf(exe, MAX_PATH, L"%s\\bin_kxr\\xrEngine.exe", root);
    if (!original && GetFileAttributesW(exe) != INVALID_FILE_ATTRIBUTES)
    {
        _snwprintf(full, 8191, L"-fsltx fsgame_kxr.ltx %s", args);
        int r = run(exe, full, root);
        if (r != -1)
            return r;
        MessageBoxW(NULL, L"Kitsune X-Ray Engine could not be started (bin_kxr\\xrEngine.exe).\nStarting the original engine.", L"Kitsune X-Ray Engine", MB_OK | MB_ICONWARNING);
    }
    _snwprintf(exe, MAX_PATH, L"%s\\XR_3DA_original.exe", bin);
    if (GetFileAttributesW(exe) == INVALID_FILE_ATTRIBUTES)
    {
        MessageBoxW(NULL, L"bin\\XR_3DA_original.exe not found.", L"Kitsune X-Ray Engine", MB_OK | MB_ICONERROR);
        return 1;
    }
    return run(exe, args, root);
}
