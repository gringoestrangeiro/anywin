/* Heap block sizes, and where memory lands in a program without ASLR. See tests/k32_memlayout.sh. */
#include <windows.h>
#include <malloc.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails, checks;
#define CHECK(name, cond)                                        \
    do {                                                         \
        checks++;                                                \
        if (!(cond)) {                                           \
            printf("FAIL %s (err %lu)\n", name, GetLastError()); \
            fails++;                                             \
        }                                                        \
    } while (0)

static void size_checks(void)
{
    static const size_t sizes[] = {0, 1, 7, 8, 9, 13, 100, 4095, 4096, 70000, 1 << 20};
    HANDLE heap = GetProcessHeap();
    int exact = 1, grown = 1, crt = 1, global = 1, local = 1;
    for (unsigned i = 0; i < sizeof sizes / sizeof *sizes; i++) {
        size_t n = sizes[i];
        char *p = HeapAlloc(heap, HEAP_ZERO_MEMORY, n);
        exact &= p && HeapSize(heap, 0, p) == n;
        p = HeapReAlloc(heap, 0, p, n + 5);
        grown &= p && HeapSize(heap, 0, p) == n + 5;
        HeapFree(heap, 0, p);
        void *m = malloc(n);
        crt &= m && _msize(m) == n;
        free(m);
        if (n) {
            HGLOBAL g = GlobalAlloc(GMEM_FIXED, n);
            global &= g && GlobalSize(g) == n;
            GlobalFree(g);
            HLOCAL l = LocalAlloc(LMEM_FIXED, n);
            local &= l && LocalSize(l) == n;
            LocalFree(l);
        }
    }
    CHECK("HeapSize is the size asked for", exact);
    CHECK("HeapSize after HeapReAlloc", grown);
    CHECK("_msize is the size asked for", crt);
    CHECK("GlobalSize is the size asked for", global);
    CHECK("LocalSize is the size asked for", local);
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, 33);
    CHECK("GlobalSize of a moveable block", g && GlobalSize(g) == 33);
    GlobalFree(g);
}

#ifdef LOW
#define IS_LOW(p) ((uintptr_t)(p) < 0x80000000u)

static DWORD WINAPI on_thread(void *arg)
{
    int local = 0;
    void *m = malloc(100000), *h = HeapAlloc(GetProcessHeap(), 0, 64);
    *(int *)arg = IS_LOW(&local) && IS_LOW(m) && IS_LOW(h);
    free(m);
    HeapFree(GetProcessHeap(), 0, h);
    return 0;
}

static void low_checks(void)
{
    int local = 0, small = 1;
    for (int i = 0; i < 2000; i++) {
        void *p = malloc((size_t)(i % 700) + 1);
        small &= IS_LOW(p);
    }
    CHECK("main stack is low", IS_LOW(&local));
    CHECK("small heap blocks are low", small);
    void *big = HeapAlloc(GetProcessHeap(), 0, 32 << 20);
    CHECK("a large heap block is low", big && IS_LOW(big));
    void *v = VirtualAlloc(NULL, 1 << 20, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    CHECK("VirtualAlloc is low", v && IS_LOW(v));
    int ok = 0;
    HANDLE t = CreateThread(NULL, 0, on_thread, &ok, 0, NULL);
    WaitForSingleObject(t, 20000);
    CHECK("a thread's stack and heap are low", ok);

    MEMORY_BASIC_INFORMATION mbi;
    void *high = (void *)0x200000000ull;
    CHECK("the high range reads as free", VirtualQuery(high, &mbi, sizeof mbi) && mbi.State == MEM_FREE);
    void *at = VirtualAlloc(high, 1 << 16, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    CHECK("VirtualAlloc at a high address", at == high);
    if (at)
        memset(at, 1, 1 << 16);
    int all = 1; /* more than fits below 2 GB */
    for (int i = 0; i < 8; i++)
        all &= VirtualAlloc(NULL, 512u << 20, MEM_RESERVE, PAGE_NOACCESS) != NULL;
    CHECK("allocation goes on above when low memory runs out", all);
}
#endif

int main(void)
{
    size_checks();
#ifdef LOW
    low_checks();
#endif
    printf("checks=%d fails=%d\n", checks, fails);
    return fails != 0;
}
