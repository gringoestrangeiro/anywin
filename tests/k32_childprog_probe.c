/* Child programs relinked into the parent (anywin --program) and the console helpers' imports.
 * Built twice: the parent, and with -DCHILD the program it writes out and runs.
 * See tests/k32_childprog.sh. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

#ifdef CHILD
int main(int argc, char **argv)
{
    char self[MAX_PATH];
    GetModuleFileNameA(NULL, self, sizeof self);
    const char *base = strrchr(self, '\\');
    printf("child file=%s arg=%s\n", base ? base + 1 : self, argc > 1 ? argv[1] : "-");
    fflush(stdout);
    if (argc > 1 && !strcmp(argv[1], "again")) { /* a bundled program running its own file */
        char cmd[MAX_PATH + 32];
        snprintf(cmd, sizeof cmd, "\"%s\" nested", self);
        STARTUPINFOA si = {sizeof si};
        PROCESS_INFORMATION pi;
        if (!CreateProcessA(NULL, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi))
            return 3;
        WaitForSingleObject(pi.hProcess, 20000);
    }
    return 7;
}
#else
static int fails, checks;
#define CHECK(name, cond)                                     \
    do {                                                      \
        checks++;                                             \
        if (!(cond)) {                                        \
            printf("FAIL %s (err %lu)\n", name, GetLastError()); \
            fails++;                                          \
        }                                                     \
    } while (0)

static DWORD run(const char *app, char *cmd, const char *dir)
{
    STARTUPINFOA si = {sizeof si};
    PROCESS_INFORMATION pi;
    DWORD code = 0;
    fflush(stdout);
    if (!CreateProcessA(app, cmd, NULL, NULL, TRUE, 0, NULL, dir, &si, &pi))
        return 1000 + GetLastError();
    WaitForSingleObject(pi.hProcess, 20000);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code;
}

static void api_checks(void)
{
    ATOM a = AddAtomA("anywin-Atom");
    char name[64];
    CHECK("AddAtom", a >= 0xC000);
    CHECK("FindAtom ignores case", FindAtomA("ANYWIN-atom") == a);
    CHECK("GetAtomName", GetAtomNameA(a, name, sizeof name) == 11 && !strcmp(name, "anywin-Atom"));
    CHECK("integer atom", AddAtomA("#17") == 17 && AddAtomA((const char *)MAKEINTATOM(18)) == 18);
    AddAtomA("anywin-atom");
    CHECK("DeleteAtom counts references", !DeleteAtom(a) && FindAtomA("anywin-atom") == a);
    CHECK("DeleteAtom removes", !DeleteAtom(a) && !FindAtomA("anywin-atom"));

    HMODULE k = GetModuleHandleA("kernel32.dll");
    int(WINAPI * len)(const char *) = (void *)GetProcAddress(k, "lstrlen");
    CHECK("lstrlen", len && len("four") == 4);

    SYSTEMTIME st = {2024, 1, 1, 1, 13, 5, 9, 0};
    CHECK("GetTimeFormatA", GetTimeFormatA(LOCALE_INVARIANT, 0, &st, "HH:mm:ss", name, sizeof name) == 9 &&
                                !strcmp(name, "13:05:09"));
    char found[MAX_PATH], *part = NULL;
    FILE *f = fopen("searched.txt", "w");
    fclose(f);
    CHECK("SearchPathA", SearchPathA(".", "searched", ".txt", sizeof found, found, &part) && part &&
                             !lstrcmpiA(part, "searched.txt"));

    HMODULE c = LoadLibraryA("msvcrt.dll");
#ifdef _WIN64
    struct { long long a, m; } t = {1000000000, 1000000000};
#else
    struct { long a, m; } t = {1000000000, 1000000000};
#endif
    int(__cdecl * ut)(const char *, void *) = (void *)GetProcAddress(c, "_utime");
    CHECK("_utime", ut && !ut("searched.txt", &t));
    WIN32_FILE_ATTRIBUTE_DATA fa;
    CHECK("_utime set the time", GetFileAttributesExA("searched.txt", GetFileExInfoStandard, &fa) &&
                                     fa.ftLastWriteTime.dwHighDateTime == 0x01C138D1);
    const unsigned short **pc = (void *)GetProcAddress(c, "_pctype");
    CHECK("_pctype", pc && ((*pc)['A'] & 0x0001) && ((*pc)['7'] & 0x0004) && !((*pc)['7'] & 0x0100));
}

int main(void)
{
    char dir[MAX_PATH * 2], exe[MAX_PATH * 2 + 32], cmd[MAX_PATH * 3], tmp[MAX_PATH];
    api_checks();
    GetTempPathA(sizeof tmp, tmp);
    snprintf(dir, sizeof dir, "%saw_child_%lu", tmp, GetCurrentProcessId());
    CreateDirectoryA(dir, NULL);
    snprintf(exe, sizeof exe, "%s\\renamed.exe", dir);
    CHECK("copy the child out", CopyFileA("payload.bin", exe, FALSE));

    snprintf(cmd, sizeof cmd, "\"%s\" quoted", exe);
    printf("command line only: %lu\n", run(NULL, cmd, NULL));
    snprintf(cmd, sizeof cmd, "renamed.exe app");
    printf("application name: %lu\n", run(exe, cmd, NULL));
    snprintf(cmd, sizeof cmd, "renamed.exe relative");
    printf("relative to the new folder: %lu\n", run(NULL, cmd, dir));
    snprintf(cmd, sizeof cmd, "\"%s\" again", exe);
    printf("again: %lu\n", run(NULL, cmd, NULL));

    DeleteFileA(exe);
    RemoveDirectoryA(dir);
    printf("checks=%d fails=%d\n", checks, fails);
    return fails != 0;
}
#endif
