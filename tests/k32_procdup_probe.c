/* kernel32 DuplicateHandle between a parent and a child process: parent -> child with
 * DUPLICATE_CLOSE_SOURCE, and child -> parent through DuplicateHandle with the child as the
 * source process (exporting the descriptor, closing the source handle in the child). Built twice
 * (parent, and with -DCHILD the program it writes out and runs) by tests/k32_procdup.sh.
 * Prints "done fails=N" in the parent. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

#define WAIT_MS 10000

static unsigned long long parse_hex(const char *s)
{
    unsigned long long v = 0;
    for (; *s; s++) {
        int c = *s;
        if (c >= '0' && c <= '9')
            v = v * 16 + (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f')
            v = v * 16 + (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F')
            v = v * 16 + (unsigned)(c - 'A' + 10);
    }
    return v;
}

#ifdef CHILD
static int write_line(HANDLE h, const char *s)
{
    DWORD n = 0;
    return WriteFile(h, s, (DWORD)strlen(s), &n, NULL) && n == strlen(s);
}

int main(int argc, char **argv)
{
    if (argc < 4 || strcmp(argv[1], "child"))
        return 2;
    HANDLE hout = (HANDLE)(uintptr_t)parse_hex(argv[2]);
    HANDLE hin = (HANDLE)(uintptr_t)parse_hex(argv[3]);
    HANDLE hp = NULL;
    int fails = 0;
    char line[128];
    char hbuf[64];
    int hn = 0;
    while (hn + 1 < (int)sizeof hbuf) {
        char c;
        DWORD got = 0;
        if (!ReadFile(hin, &c, 1, &got, NULL) || got != 1)
            break;
        if (c == '\n')
            break;
        if (c != '\r')
            hbuf[hn++] = c;
    }
    hbuf[hn] = 0;
    hp = (HANDLE)(uintptr_t)parse_hex(hbuf);

    unsigned char *v = MapViewOfFile(hp, FILE_MAP_READ, 0, 0, 4096);
    snprintf(line, sizeof line, "child-parentmap=%s\n", v && !strcmp((char *)v, "parent-to-child") ? "ok" : "fail");
    if (!v || strcmp((char *)v, "parent-to-child"))
        fails++;
    if (v)
        UnmapViewOfFile(v);
    CloseHandle(hp);
    write_line(hout, line);

    HANDLE hm = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 4096, NULL);
    void *mv = hm ? MapViewOfFile(hm, FILE_MAP_WRITE, 0, 0, 4096) : NULL;
    if (!mv) {
        fails++;
        write_line(hout, "child-handle=0\n");
        return 1;
    }
    strcpy((char *)mv, "child-to-parent");
    snprintf(line, sizeof line, "child-handle=%llx\n", (unsigned long long)(uintptr_t)hm);
    write_line(hout, line);

    char c;
    DWORD n = 0;
    if (!ReadFile(hin, &c, 1, &n, NULL) || n != 1)
        fails++;
    SetLastError(0);
    int closed = WaitForSingleObject(hm, 0) == WAIT_FAILED && GetLastError() == ERROR_INVALID_HANDLE;
    snprintf(line, sizeof line, "child-closed=%s\n", closed ? "ok" : "fail");
    if (!closed)
        fails++;
    write_line(hout, line);
    return fails ? 1 : 0;
}
#else
static int fails, checks;
#define CHECK(name, cond)                                       \
    do {                                                        \
        checks++;                                               \
        printf("%s %s\n", (cond) ? "ok  " : "FAIL", name);      \
        if (!(cond))                                            \
            fails++;                                            \
    } while (0)

static int read_line(HANDLE h, char *buf, int cap)
{
    int n = 0;
    while (n + 1 < cap) {
        char c;
        DWORD got = 0;
        if (!ReadFile(h, &c, 1, &got, NULL) || got != 1)
            return -1;
        if (c == '\n')
            break;
        if (c != '\r')
            buf[n++] = c;
    }
    buf[n] = 0;
    return n;
}

int main(void)
{
    HANDLE out_r = NULL, out_w = NULL, in_r = NULL, in_w = NULL;
    int ok = CreatePipe(&out_r, &out_w, NULL, 0) && CreatePipe(&in_r, &in_w, NULL, 0);
    CHECK("CreatePipe pair", ok);
    if (!ok)
        return 1;
    SetHandleInformation(out_w, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(in_r, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    SetHandleInformation(in_w, HANDLE_FLAG_INHERIT, 0);

    HANDLE parent_map = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 4096, NULL);
    void *pv = parent_map ? MapViewOfFile(parent_map, FILE_MAP_WRITE, 0, 0, 4096) : NULL;
    CHECK("parent CreateFileMapping/MapViewOfFile", parent_map && pv);
    if (!parent_map || !pv)
        return 1;
    strcpy((char *)pv, "parent-to-child");
    UnmapViewOfFile(pv);

    char cmd[256];
    STARTUPINFOA si;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof pi);
    /* Duplicate the parent's mapping into the child and close the parent's handle. The
     * placeholder child-map value is filled in after CreateProcess? No: DuplicateHandle needs
     * the child process handle, which comes from CreateProcess. First start the child with a
     * command line that it will get updated? Instead duplicate after CreateProcess using the
     * child's inherited pipe to hand over the handle value: start the child, then duplicate the
     * mapping into it and pass the handle value over the pipe. */
    snprintf(cmd, sizeof cmd, "\"payload.bin\" child %llx %llx",
             (unsigned long long)(uintptr_t)out_w, (unsigned long long)(uintptr_t)in_r);
    BOOL cp = CreateProcessA(NULL, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi);
    CHECK("CreateProcessA payload.bin", cp);
    if (!cp)
        return 1;
    CloseHandle(out_w);
    CloseHandle(in_r);

    HANDLE child_map = NULL;
    SetLastError(0);
    ok = DuplicateHandle(GetCurrentProcess(), parent_map, pi.hProcess, &child_map, 0, FALSE,
                         DUPLICATE_SAME_ACCESS | DUPLICATE_CLOSE_SOURCE);
    CHECK("DuplicateHandle parent -> child with DUPLICATE_CLOSE_SOURCE", ok && child_map != NULL);
    CHECK("source handle closed in parent", WaitForSingleObject(parent_map, 0) == WAIT_FAILED &&
                                                GetLastError() == ERROR_INVALID_HANDLE);

    /* tell the child the handle value to map: reuse the same pipe protocol; child expects argv[4]
     * initially 0, so instead pass the value with a small line on the input pipe */
    DWORD wn = 0;
    char hline[64];
    int hl = snprintf(hline, sizeof hline, "%llx\n", (unsigned long long)(uintptr_t)child_map);
    WriteFile(in_w, hline, (DWORD)hl, &wn, NULL);

    char line[128];
    int r = read_line(out_r, line, sizeof line);
    CHECK("child verifies the parent's mapping", r > 0 && !strcmp(line, "child-parentmap=ok"));
    r = read_line(out_r, line, sizeof line);
    unsigned long long ch = 0;
    if (r > 12 && !strncmp(line, "child-handle=", 13))
        ch = parse_hex(line + 13);
    CHECK("child reports its mapping handle", ch != 0);

    HANDLE local = NULL;
    SetLastError(0);
    ok = DuplicateHandle(pi.hProcess, (HANDLE)(uintptr_t)ch, GetCurrentProcess(), &local, 0, FALSE,
                         DUPLICATE_SAME_ACCESS | DUPLICATE_CLOSE_SOURCE);
    CHECK("DuplicateHandle child -> parent with DUPLICATE_CLOSE_SOURCE", ok && local != NULL);
    if (ok && local) {
        unsigned char *cv = MapViewOfFile(local, FILE_MAP_READ, 0, 0, 4096);
        CHECK("imported mapping view reads the child's bytes", cv && !strcmp((char *)cv, "child-to-parent"));
        if (cv)
            UnmapViewOfFile(cv);
        CloseHandle(local);
    }
    char sig = 'x';
    WriteFile(in_w, &sig, 1, &wn, NULL);
    r = read_line(out_r, line, sizeof line);
    CHECK("child's source handle was closed remotely", r > 0 && !strcmp(line, "child-closed=ok"));

    WaitForSingleObject(pi.hProcess, WAIT_MS);
    DWORD code = 99;
    GetExitCodeProcess(pi.hProcess, &code);
    CHECK("child exits 0", code == 0);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(out_r);
    CloseHandle(in_w);
    printf("checks=%d fails=%d\n", checks, fails);
    printf("done fails=%d\n", fails);
    return fails ? 1 : 0;
}
#endif
