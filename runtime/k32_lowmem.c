/* kernel32: low addresses for 64-bit programs without ASLR.
 *
 * Windows places the heap, stacks and VirtualAlloc'd memory of an image without
 * IMAGE_DLLCHARACTERISTICS_DYNAMIC_BASE at low addresses, bottom-up. Programs built that way often
 * rely on it without knowing: they keep a pointer in a 32-bit integer and sign-extend it back. Linux
 * would place the same memory above 4 GB (the brk heap after the image) or near 128 TB (mmap).
 *
 * For such an image, before anything is handed to the program: a page right after the brk heap
 * stops it growing (glibc then allocates with mmap), and every free range above 2 GB is reserved
 * PROT_NONE, so the kernel finds room only below 2 GB. The reservations cost address space, not
 * memory. They are not part of the program's address space: VirtualQuery reports them free,
 * VirtualAlloc at an address inside one takes it back, and when low memory runs out the allocators
 * take a piece back and try again (aw_lowmem_more), as Windows goes on above 4 GB. */
#include "aw.h"

#if !AW_X86
#include <fcntl.h>
#include <malloc.h>
#include <pthread.h>
#include <sys/mman.h>
#include <unistd.h>

#define LOW_END ((uintptr_t)0x80000000u)
#define HIGH_END ((uintptr_t)0x7ffffffff000u)
#define STACK_ROOM ((uintptr_t)64 << 20) /* left free below the main stack, for its growth */
#define CHUNK ((uintptr_t)64 << 20)
#define DYNAMIC_BASE 0x40u

#define MAXR 256
static struct range {
    uintptr_t lo, hi;
} res[MAXR];
static int nres;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int active;

static int wants_low_memory(void)
{
    const uint8_t *base = (const uint8_t *)__aw_image_base;
    uint32_t nt;
    memcpy(&nt, base + 0x3c, 4);
    if (nt > 0x1000)
        return 0;
    const uint8_t *opt = base + nt + 24;
    uint16_t magic, chars;
    memcpy(&magic, opt, 2);
    memcpy(&chars, opt + 70, 2);
    return magic == 0x20b && !(chars & DYNAMIC_BASE);
}

static void reserve(uintptr_t lo, uintptr_t hi)
{
    if (hi <= lo || nres == MAXR)
        return;
    void *r = mmap((void *)lo, hi - lo, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1,
                   0);
    if (r == MAP_FAILED)
        return;
    if ((uintptr_t)r != lo) {
        munmap(r, hi - lo);
        return;
    }
    res[nres].lo = lo;
    res[nres++].hi = hi;
}

static void reserve_high(void)
{
    static char maps[1 << 16];
    int fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return;
    size_t len = 0;
    ssize_t n;
    while (len < sizeof maps - 1 && (n = read(fd, maps + len, sizeof maps - 1 - len)) > 0)
        len += (size_t)n;
    close(fd);
    maps[len] = 0;
    uintptr_t cur = LOW_END;
    for (char *line = maps; *line;) {
        char *nl = strchr(line, '\n');
        if (!nl)
            break;
        *nl = 0;
        char *p;
        uintptr_t lo = strtoull(line, &p, 16), hi = strtoull(p + 1, NULL, 16);
        int stack = strstr(line, "[stack]") != NULL;
        line = nl + 1;
        if (lo >= HIGH_END)
            break;
        uintptr_t end = lo;
        if (stack)
            end = lo > STACK_ROOM ? lo - STACK_ROOM : 0;
        if (end > cur)
            reserve(cur, end);
        if (hi > cur)
            cur = hi;
    }
    if (cur < HIGH_END)
        reserve(cur, HIGH_END);
}

/* What the C library already has of the brk heap would still be handed out: use it up. The pages of
 * these blocks are never written beyond the allocator's headers. */
static void drain_high_heap(void)
{
    for (size_t size = 96 * 1024; size >= 24; size = size > 1024 ? size / 2 : size - 8) {
        for (int i = 0; i < 4096; i++) {
            void *p = malloc(size);
            if (!p)
                return;
            if ((uintptr_t)p < LOW_END) {
                free(p);
                break;
            }
        }
    }
}

/* first among the constructors: nothing the program will see has been allocated yet */
__attribute__((constructor(101))) static void lowmem_init(void)
{
    if (!wants_low_memory())
        return;
    uintptr_t brk = ((uintptr_t)sbrk(0) + 4095) & ~(uintptr_t)4095;
    if (brk >= LOW_END)
        mmap((void *)brk, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
    mallopt(M_ARENA_MAX, 4); /* every arena reserves 64 MB of the little space there is */
    reserve_high();
    if (!nres)
        return;
    active = 1;
    drain_high_heap();
}

/* under lock: removes [lo, hi) from reservation i and unmaps it */
static void take(int i, uintptr_t lo, uintptr_t hi)
{
    struct range r = res[i];
    if (munmap((void *)lo, hi - lo))
        return;
    if (lo > r.lo && hi < r.hi) {
        res[i].hi = lo;
        if (nres < MAXR) {
            res[nres].lo = hi;
            res[nres++].hi = r.hi;
        }
    } else if (lo > r.lo) {
        res[i].hi = lo;
    } else if (hi < r.hi) {
        res[i].lo = hi;
    } else {
        res[i] = res[--nres];
    }
}

int aw_lowmem_more(size_t size)
{
    if (!active || size > HIGH_END / 4)
        return 0;
    uintptr_t want = ((uintptr_t)size + 2 * CHUNK) & ~(CHUNK - 1);
    int ok = 0;
    pthread_mutex_lock(&lock);
    for (int i = 0; i < nres && !ok; i++)
        if (res[i].hi - res[i].lo >= want) {
            take(i, res[i].hi - want, res[i].hi);
            ok = 1;
        }
    pthread_mutex_unlock(&lock);
    return ok;
}

void aw_lowmem_release(uintptr_t addr, size_t size)
{
    if (!active)
        return;
    uintptr_t lo = addr & ~(uintptr_t)4095, hi = (addr + size + 4095) & ~(uintptr_t)4095;
    pthread_mutex_lock(&lock);
    for (int i = nres - 1; i >= 0; i--) {
        uintptr_t a = lo > res[i].lo ? lo : res[i].lo, b = hi < res[i].hi ? hi : res[i].hi;
        if (a < b)
            take(i, a, b);
    }
    pthread_mutex_unlock(&lock);
}

int aw_lowmem_reserved_range(uintptr_t addr, uintptr_t *end)
{
    int found = 0;
    if (!active)
        return 0;
    pthread_mutex_lock(&lock);
    for (int i = 0; i < nres; i++)
        if (addr >= res[i].lo && addr < res[i].hi) {
            *end = res[i].hi;
            found = 1;
            break;
        }
    pthread_mutex_unlock(&lock);
    return found;
}

uint64_t aw_lowmem_reserved_bytes(void)
{
    uint64_t total = 0;
    pthread_mutex_lock(&lock);
    for (int i = 0; i < nres; i++)
        total += res[i].hi - res[i].lo;
    pthread_mutex_unlock(&lock);
    return total;
}

#else
/* x86: everything is below 4 GB already (k32_mem.c keeps VirtualAlloc below 2 GB) */
int aw_lowmem_more(size_t size) { (void)size; return 0; }
void aw_lowmem_release(uintptr_t addr, size_t size) { (void)addr; (void)size; }
int aw_lowmem_reserved_range(uintptr_t addr, uintptr_t *end) { (void)addr; (void)end; return 0; }
uint64_t aw_lowmem_reserved_bytes(void) { return 0; }
#endif
