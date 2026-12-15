/* VirtualAlloc(MEM_RESET) on three kinds of memory, as Chromium's discardable memory uses it:
 *   1. a view of a file mapping (MapViewOfFile): accepted, the view stays usable (it was a NULL result
 *      here that aborted the renderer process: a CHECK after the call)
 *   2. a block of VirtualAlloc: accepted
 *   3. a range that was released: ERROR_INVALID_ADDRESS (487), NULL
 * Prints one "ok"/"FAIL" line per check and exits 0 when all pass. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

#define VIEW_BYTES (1u << 20)

static int fails;

static void check(const char *what, int cond)
{
    printf("%s %s\n", cond ? "ok  " : "FAIL", what);
    if (!cond)
        fails++;
}

int main(void)
{
    /* 1. a file view */
    HANDLE f = CreateFileA("k32_memreset_probe.dat", GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    check("create the backing file", f != INVALID_HANDLE_VALUE);
    if (f == INVALID_HANDLE_VALUE)
        return 1;
    static char zeros[4096];
    memset(zeros, 0x5a, sizeof zeros);
    for (unsigned i = 0; i < VIEW_BYTES / sizeof zeros; i++) {
        DWORD wrote = 0;
        WriteFile(f, zeros, sizeof zeros, &wrote, NULL);
    }
    HANDLE map = CreateFileMappingA(f, NULL, PAGE_READWRITE, 0, VIEW_BYTES, NULL);
    check("create the file mapping", map != NULL);
    unsigned char *view = map ? MapViewOfFile(map, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, VIEW_BYTES) : NULL;
    check("map a view", view != NULL);
    if (view) {
        SetLastError(0);
        void *r = VirtualAlloc(view, VIEW_BYTES, MEM_RESET, PAGE_READWRITE);
        check("MEM_RESET on a file view succeeds", r != NULL && GetLastError() == 0);
        /* the contents after a reset are not defined by Windows: the read only has to work */
        volatile unsigned char last = view[VIEW_BYTES - 1];
        check("the view is still readable after the reset", last <= 0xff);
        UnmapViewOfFile(view);
    }
    if (map)
        CloseHandle(map);
    CloseHandle(f);
    DeleteFileA("k32_memreset_probe.dat");

    /* 2. a VirtualAlloc block */
    SIZE_T blk = 1u << 16;
    unsigned char *p = VirtualAlloc(NULL, blk, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    check("reserve and commit a block", p != NULL);
    if (p) {
        memset(p, 1, blk);
        SetLastError(0);
        void *r = VirtualAlloc(p, blk, MEM_RESET, PAGE_READWRITE);
        check("MEM_RESET on a block succeeds", r != NULL && GetLastError() == 0);
        VirtualFree(p, 0, MEM_RELEASE);
    }

    /* 3. a released range is not mapped any more */
    unsigned char *q = VirtualAlloc(NULL, blk, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (q)
        VirtualFree(q, 0, MEM_RELEASE);
    if (q) {
        SetLastError(0);
        void *r = VirtualAlloc(q, blk, MEM_RESET, PAGE_READWRITE);
        check("MEM_RESET on a released range fails", r == NULL);
        check("... with ERROR_INVALID_ADDRESS", GetLastError() == 487);
    }

    printf("k32_memreset: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
