/* kernel32: heap blocks that know the size the program asked for.
 *
 * HeapSize, GlobalSize, LocalSize and _msize report that size on Windows, and programs use it as
 * the length of their data (what they write to a file, how much they encrypt). The C allocator
 * rounds up and does not keep it, so it is recorded in the last bytes of the block's usable space,
 * mixed with the block's address. The block stays an ordinary C block: free() and realloc() work
 * on it, and a block without the record (allocated by the runtime) reports its usable size. */
#include "aw.h"
#include "k32.h"
#include <malloc.h>

#define KEY ((size_t)0x9e3779b97f4a7c15ull)

static void record(void *p, size_t n)
{
    size_t u = malloc_usable_size(p), v = n ^ (size_t)(uintptr_t)p ^ KEY;
    memcpy((char *)p + u - sizeof v, &v, sizeof v);
}

size_t aw_heap_size(const void *p)
{
    size_t u = malloc_usable_size((void *)p), v;
    if (u < sizeof v)
        return u;
    memcpy(&v, (const char *)p + u - sizeof v, sizeof v);
    v ^= (size_t)(uintptr_t)p ^ KEY;
    return v <= u - sizeof v ? v : u;
}

void *aw_heap_new(size_t n, int zero)
{
    size_t total = n + sizeof(size_t);
    if (total < n)
        return NULL;
    void *p = zero ? calloc(1, total) : malloc(total);
    if (!p && aw_lowmem_more(total))
        p = zero ? calloc(1, total) : malloc(total);
    if (p)
        record(p, n);
    return p;
}

int aw_heap_resize_in_place(void *p, size_t n, int zero)
{
    size_t u = malloc_usable_size(p), old = aw_heap_size(p);
    if (n > u || u - n < sizeof(size_t))
        return 0;
    if (zero && n > old)
        memset((char *)p + old, 0, n - old);
    record(p, n);
    return 1;
}

void *aw_heap_resize(void *p, size_t n, int zero)
{
    size_t old = aw_heap_size(p), total = n + sizeof(size_t);
    if (total < n)
        return NULL;
    void *q = realloc(p, total);
    if (!q && aw_lowmem_more(total))
        q = realloc(p, total);
    if (!q)
        return NULL;
    if (zero && n > old)
        memset((char *)q + old, 0, n - old);
    record(q, n);
    return q;
}
