/* A DLL that only exists as a file at run time: the first run cannot load it (no runtime loader),
 * and a relink with --bundle makes the same LoadLibrary succeed. See tests/k32_dll_unbundled.sh. */
#include <windows.h>
#include <stdio.h>

int main(void)
{
    char tmp[MAX_PATH], path[MAX_PATH * 2];
    GetTempPathA(sizeof tmp, tmp);
    snprintf(path, sizeof path, "%saw_unbundled_%lu", tmp, GetCurrentProcessId());
    CreateDirectoryA(path, NULL);
    char file[MAX_PATH * 3];
    snprintf(file, sizeof file, "%s\\late.dll", path);
    if (!CopyFileA("payload.bin", file, FALSE)) {
        printf("copy failed %lu\n", GetLastError());
        return 2;
    }
    HMODULE h = LoadLibraryA(file);
    DWORD err = GetLastError();
    if (h) {
        int (*value)(void) = (int (*)(void))(void *)GetProcAddress(h, "late_value");
        printf("loaded value=%d\n", value ? value() : -1);
        FreeLibrary(h);
    } else {
        printf("not loaded error=%lu\n", err);
    }
    DeleteFileA(file);
    RemoveDirectoryA(path);
    return 0;
}
