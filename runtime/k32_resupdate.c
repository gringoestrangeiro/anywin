/* anywin runtime - kernel32 BeginUpdateResource / UpdateResource / EndUpdateResource
 *
 * BeginUpdateResource checks that the file is a PE image (PE32 or PE32+) that can be opened for
 * writing and, unless the existing resources are to be deleted, reads its resource directory into a
 * tree type -> name -> language -> data held in memory (the data is copied). UpdateResource adds,
 * replaces (same type, name and language) or, with no data and a zero size, deletes one entry. String
 * types and names are stored upper-cased, as FindResource upper-cases what it looks up, and "#123"
 * means the id 123.
 *
 * EndUpdateResource reads the file again and writes it back with a new resource section built from
 * the tree, in the order the linkers use: the directory tables (the root, then every type's, then
 * every name's), the directory strings, the data entries, then the data (8-byte aligned). Within a
 * directory the named entries come first, sorted by their UTF-16 code units, then the ids ascending.
 * Where the section goes:
 *   - the resource section is the last one, or only movable sections follow it (a section that
 *     holds only the base relocations, whose position nothing but the BASERELOC directory refers
 *     to): it is rewritten in place, grown or shrunk, and the sections that follow are moved after
 *     it, as Windows does with .reloc;
 *   - it sits between sections that cannot move and the new directory fits in its virtual slot:
 *     rewritten in place;
 *   - otherwise (no resource section, or one that cannot grow): a new ".rsrc" section is inserted
 *     before the movable tail (or appended) and the resource directory points at it.
 * Raw data of the sections that follow a changed one is moved in the file as needed; the data past
 * the last section (an overlay: appended payloads, a COFF symbol table, a certificate table) is kept
 * and moved with it, and the file pointers into it (PointerToSymbolTable, the SECURITY directory,
 * debug directory entries) follow. The data directories that point into a moved section, the
 * section table, SizeOfImage, SizeOfInitializedData and SizeOfHeaders are updated, and the checksum
 * is recomputed when the file had one. A bound import table in the header that a new section
 * header would overwrite is dropped (it is only a load-time optimization). */
#include "aw.h"
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#define ERR_INVALID_HANDLE 6
#define ERR_NOT_ENOUGH_MEMORY 8
#define ERR_INVALID_DATA 13
#define ERR_INVALID_PARAMETER 87
#define ERR_BAD_EXE_FORMAT 193

#define SCN_CNT_CODE 0x00000020u
#define SCN_CNT_INIT_DATA 0x00000040u
#define SCN_MEM_DISCARDABLE 0x02000000u
#define SCN_MEM_EXECUTE 0x20000000u
#define SCN_MEM_READ 0x40000000u
#define DIR_SECURITY 4
#define DIR_RESOURCE 2
#define DIR_BASERELOC 5
#define DIR_DEBUG 6
#define DIR_BOUND_IMPORT 11
#define RESUPD_MAGIC 0x44505552u /* "RUPD" */

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)rd16(p) | (uint32_t)rd16(p + 2) << 16; }
static void wr16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void wr32(uint8_t *p, uint32_t v) { wr16(p, v); wr16(p + 2, v >> 16); }
static uint32_t align_up(uint32_t v, uint32_t a) { return a ? (v + a - 1) / a * a : v; }

/* ------------------------------------------------------------------ the resource tree */
/* one node type for the three levels; a language node holds the data */
struct rnode {
    struct rnode *next;
    WCHAR *name; /* NULL: the entry is an id */
    WORD id;
    struct rnode *kids;
    uint8_t *data;
    DWORD size, codepage;
    uint32_t dir_off, str_off, entry_off, data_off; /* layout of the section being written */
};

struct resupd {
    uint32_t magic;
    char *path;
    struct rnode *types;
};

static int wcmp(const WCHAR *a, const WCHAR *b)
{
    for (;; a++, b++) {
        if (*a != *b)
            return *a < *b ? -1 : 1;
        if (!*a)
            return 0;
    }
}

/* named entries before ids; names by code unit, ids ascending */
static int key_cmp(const WCHAR *an, WORD aid, const WCHAR *bn, WORD bid)
{
    if (an && bn)
        return wcmp(an, bn);
    if (an)
        return -1;
    if (bn)
        return 1;
    return aid < bid ? -1 : aid > bid;
}

static void node_free(struct rnode *n)
{
    while (n) {
        struct rnode *next = n->next;
        node_free(n->kids);
        free(n->name);
        free(n->data);
        free(n);
        n = next;
    }
}

/* the node with this key in *list, created (in order) when `create` */
static struct rnode *node_get(struct rnode **list, const WCHAR *name, WORD id, int create)
{
    struct rnode **pp = list;
    while (*pp) {
        int c = key_cmp((*pp)->name, (*pp)->id, name, id);
        if (c == 0)
            return *pp;
        if (c > 0)
            break;
        pp = &(*pp)->next;
    }
    if (!create)
        return NULL;
    struct rnode *n = calloc(1, sizeof *n);
    if (!n)
        return NULL;
    if (name) {
        size_t len = aw_wcslen(name);
        n->name = malloc((len + 1) * sizeof(WCHAR));
        if (!n->name) {
            free(n);
            return NULL;
        }
        memcpy(n->name, name, (len + 1) * sizeof(WCHAR));
    } else {
        n->id = id;
    }
    n->next = *pp;
    *pp = n;
    return n;
}

static void node_unlink(struct rnode **list, struct rnode *n)
{
    for (struct rnode **pp = list; *pp; pp = &(*pp)->next)
        if (*pp == n) {
            *pp = n->next;
            n->next = NULL;
            node_free(n);
            return;
        }
}

static WCHAR upcase(WCHAR c)
{
    if ((c >= 'a' && c <= 'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7) || (c >= 0x3B1 && c <= 0x3CB && c != 0x3C2) ||
        (c >= 0x430 && c <= 0x44F))
        return (WCHAR)(c - 0x20);
    if (c == 0xFF)
        return 0x178;
    if (c >= 0x450 && c <= 0x45F)
        return (WCHAR)(c - 0x50);
    return c;
}

/* a type or name argument: an id (MAKEINTRESOURCE or "#123") or an upper-cased copy in *owned */
static int res_key(const WCHAR *s, WCHAR **owned, WORD *id)
{
    *owned = NULL;
    if (IS_INTRESOURCE(s)) {
        *id = (WORD)(uintptr_t)s;
        return 1;
    }
    if (s[0] == '#' && s[1]) {
        uint32_t v = 0;
        const WCHAR *p = s + 1;
        while (*p >= '0' && *p <= '9' && v <= 0xFFFF)
            v = v * 10 + (uint32_t)(*p++ - '0');
        if (!*p && v <= 0xFFFF) {
            *id = (WORD)v;
            return 1;
        }
    }
    size_t len = aw_wcslen(s);
    WCHAR *u = malloc((len + 1) * sizeof(WCHAR));
    if (!u)
        return 0;
    for (size_t i = 0; i <= len; i++)
        u[i] = upcase(s[i]);
    *owned = u;
    *id = 0;
    return 1;
}

/* ------------------------------------------------------------------ PE headers */
struct pe {
    const uint8_t *buf;
    size_t size;
    uint32_t pe, opt, sects, dirs, ndirs;
    uint16_t nsects, optsize;
    int pe32p;
    uint32_t salign, falign, hdrsize;
};

static int pe_parse(const uint8_t *buf, size_t size, struct pe *p)
{
    memset(p, 0, sizeof *p);
    p->buf = buf;
    p->size = size;
    if (size < 0x40 || rd16(buf) != 0x5a4d)
        return 0;
    p->pe = rd32(buf + 0x3c);
    if ((uint64_t)p->pe + 24 > size || rd32(buf + p->pe) != 0x4550)
        return 0;
    p->nsects = rd16(buf + p->pe + 6);
    p->optsize = rd16(buf + p->pe + 20);
    p->opt = p->pe + 24;
    if ((uint64_t)p->opt + p->optsize > size || p->optsize < 2)
        return 0;
    uint16_t magic = rd16(buf + p->opt);
    if (magic != 0x10b && magic != 0x20b)
        return 0;
    p->pe32p = magic == 0x20b;
    uint32_t ndoff = p->pe32p ? 108 : 92;
    p->dirs = p->opt + (p->pe32p ? 112 : 96);
    if (p->optsize < ndoff + 4)
        return 0;
    p->ndirs = rd32(buf + p->opt + ndoff);
    if (p->ndirs > (uint32_t)(p->optsize - (p->dirs - p->opt)) / 8)
        p->ndirs = (uint32_t)(p->optsize - (p->dirs - p->opt)) / 8;
    p->sects = p->opt + p->optsize;
    if ((uint64_t)p->sects + (uint64_t)p->nsects * 40 > size)
        return 0;
    p->salign = rd32(buf + p->opt + 32);
    p->falign = rd32(buf + p->opt + 36);
    p->hdrsize = rd32(buf + p->opt + 60);
    if (!p->salign || (p->salign & (p->salign - 1)) || !p->falign || (p->falign & (p->falign - 1)))
        return 0;
    return 1;
}

static const uint8_t *sect_hdr(const struct pe *p, int i) { return p->buf + p->sects + (uint32_t)i * 40; }

static uint32_t sect_span(uint32_t vsize, uint32_t rawsize) { return vsize ? vsize : rawsize; }

static int dir_get(const struct pe *p, uint32_t i, uint32_t *rva, uint32_t *size)
{
    if (i >= p->ndirs)
        return 0;
    *rva = rd32(p->buf + p->dirs + i * 8);
    *size = rd32(p->buf + p->dirs + i * 8 + 4);
    return *rva != 0;
}

/* file offset of `len` bytes at `rva`; 0 when they are not all in a section's raw data */
static uint32_t rva_off(const struct pe *p, uint32_t rva, uint32_t len)
{
    for (int i = 0; i < p->nsects; i++) {
        const uint8_t *s = sect_hdr(p, i);
        uint32_t va = rd32(s + 12), raw = rd32(s + 20), rawsize = rd32(s + 16);
        uint32_t span = sect_span(rd32(s + 8), rawsize);
        if (rva < va || rva - va >= span)
            continue;
        uint32_t d = rva - va;
        if ((uint64_t)d + len > rawsize || (uint64_t)raw + d + len > p->size)
            return 0;
        return raw + d;
    }
    return 0;
}

/* ------------------------------------------------------------------ reading a resource directory */
struct rsrc_in {
    const struct pe *p;
    uint32_t base, len; /* file offset and length of the directory's raw bytes */
    int budget;         /* entries left to read: a looping directory cannot run forever */
};

static WCHAR *read_dir_string(const struct rsrc_in *in, uint32_t off)
{
    if ((uint64_t)off + 2 > in->len)
        return NULL;
    uint32_t n = rd16(in->p->buf + in->base + off);
    if ((uint64_t)off + 2 + (uint64_t)n * 2 > in->len)
        return NULL;
    WCHAR *w = malloc(((size_t)n + 1) * sizeof(WCHAR));
    if (!w)
        return NULL;
    for (uint32_t i = 0; i < n; i++)
        w[i] = rd16(in->p->buf + in->base + off + 2 + i * 2);
    w[n] = 0;
    return w;
}

static int read_dir(struct rsrc_in *in, uint32_t off, int level, struct rnode **list)
{
    if ((uint64_t)off + 16 > in->len)
        return 1;
    const uint8_t *d = in->p->buf + in->base + off;
    uint32_t n = (uint32_t)rd16(d + 12) + rd16(d + 14);
    for (uint32_t i = 0; i < n; i++) {
        if (--in->budget < 0 || (uint64_t)off + 16 + (uint64_t)(i + 1) * 8 > in->len)
            return 1;
        const uint8_t *e = d + 16 + i * 8;
        uint32_t nm = rd32(e), to = rd32(e + 4);
        WCHAR *name = NULL;
        WORD id = 0;
        if (nm & 0x80000000u) {
            name = read_dir_string(in, nm & 0x7FFFFFFFu);
            if (!name)
                continue;
        } else {
            id = (WORD)nm;
        }
        struct rnode *node = node_get(list, name, id, 1);
        free(name);
        if (!node)
            return 0;
        if (level < 2) {
            if (to & 0x80000000u) {
                if (!read_dir(in, to & 0x7FFFFFFFu, level + 1, &node->kids))
                    return 0;
            }
            if (!node->kids)
                node_unlink(list, node);
            continue;
        }
        if ((to & 0x80000000u) || (uint64_t)to + 16 > in->len) {
            node_unlink(list, node);
            continue;
        }
        const uint8_t *de = in->p->buf + in->base + to;
        uint32_t rva = rd32(de), size = rd32(de + 4);
        uint32_t src = size ? rva_off(in->p, rva, size) : 0;
        if (size && !src) {
            node_unlink(list, node);
            continue;
        }
        free(node->data);
        node->data = malloc(size ? size : 1);
        if (!node->data)
            return 0;
        if (size)
            memcpy(node->data, in->p->buf + src, size);
        node->size = size;
        node->codepage = rd32(de + 8);
    }
    return 1;
}

static int read_resources(const struct pe *p, struct rnode **types)
{
    uint32_t rva, size;
    if (!dir_get(p, DIR_RESOURCE, &rva, &size))
        return 1;
    struct rsrc_in in = {p, 0, 0, 1 << 20};
    /* the directory's bytes: from its start to the end of its section's raw data */
    for (int i = 0; i < p->nsects; i++) {
        const uint8_t *s = sect_hdr(p, i);
        uint32_t va = rd32(s + 12), raw = rd32(s + 20), rawsize = rd32(s + 16);
        if (rva < va || rva - va >= sect_span(rd32(s + 8), rawsize) || rva - va >= rawsize)
            continue;
        if ((uint64_t)raw + rawsize > p->size)
            rawsize = p->size > raw ? (uint32_t)(p->size - raw) : 0;
        if (rva - va >= rawsize)
            return 1;
        in.base = raw + (rva - va);
        in.len = rawsize - (rva - va);
        break;
    }
    if (!in.len)
        return 1;
    return read_dir(&in, 0, 0, types);
}

/* ------------------------------------------------------------------ writing a resource directory */
static uint32_t count(const struct rnode *n)
{
    uint32_t c = 0;
    for (; n; n = n->next)
        c++;
    return c;
}

static uint32_t str_size(const struct rnode *n) { return n->name ? 2 + 2 * (uint32_t)aw_wcslen(n->name) : 0; }

/* assigns the offsets of every part; returns the size of the section's contents */
static uint32_t rsrc_layout(struct rnode *types)
{
    uint32_t off = 16 + 8 * count(types);
    for (struct rnode *t = types; t; t = t->next) {
        t->dir_off = off;
        off += 16 + 8 * count(t->kids);
    }
    for (struct rnode *t = types; t; t = t->next)
        for (struct rnode *n = t->kids; n; n = n->next) {
            n->dir_off = off;
            off += 16 + 8 * count(n->kids);
        }
    for (struct rnode *t = types; t; t = t->next) {
        t->str_off = off;
        off += str_size(t);
    }
    for (struct rnode *t = types; t; t = t->next)
        for (struct rnode *n = t->kids; n; n = n->next) {
            n->str_off = off;
            off += str_size(n);
            for (struct rnode *l = n->kids; l; l = l->next) {
                l->str_off = off;
                off += str_size(l);
            }
        }
    off = align_up(off, 4);
    for (struct rnode *t = types; t; t = t->next)
        for (struct rnode *n = t->kids; n; n = n->next)
            for (struct rnode *l = n->kids; l; l = l->next) {
                l->entry_off = off;
                off += 16;
            }
    for (struct rnode *t = types; t; t = t->next)
        for (struct rnode *n = t->kids; n; n = n->next)
            for (struct rnode *l = n->kids; l; l = l->next) {
                off = align_up(off, 8);
                l->data_off = off;
                off += l->size;
            }
    return align_up(off, 8);
}

static void write_string(uint8_t *out, const struct rnode *n)
{
    if (!n->name)
        return;
    uint32_t len = (uint32_t)aw_wcslen(n->name);
    wr16(out + n->str_off, len);
    for (uint32_t i = 0; i < len; i++)
        wr16(out + n->str_off + 2 + i * 2, n->name[i]);
}

static void write_dir(uint8_t *out, uint32_t off, const struct rnode *list, int level)
{
    uint32_t named = 0, ids = 0, i = 0;
    for (const struct rnode *n = list; n; n = n->next)
        if (n->name)
            named++;
        else
            ids++;
    wr16(out + off + 12, named);
    wr16(out + off + 14, ids);
    for (const struct rnode *n = list; n; n = n->next, i++) {
        uint8_t *e = out + off + 16 + i * 8;
        wr32(e, n->name ? 0x80000000u | n->str_off : n->id);
        wr32(e + 4, level < 2 ? 0x80000000u | n->dir_off : n->entry_off);
    }
}

static void rsrc_write(uint8_t *out, const struct rnode *types, uint32_t va)
{
    write_dir(out, 0, types, 0);
    for (const struct rnode *t = types; t; t = t->next) {
        write_dir(out, t->dir_off, t->kids, 1);
        write_string(out, t);
        for (const struct rnode *n = t->kids; n; n = n->next) {
            write_dir(out, n->dir_off, n->kids, 2);
            write_string(out, n);
            for (const struct rnode *l = n->kids; l; l = l->next) {
                write_string(out, l);
                wr32(out + l->entry_off, va + l->data_off);
                wr32(out + l->entry_off + 4, l->size);
                wr32(out + l->entry_off + 8, l->codepage);
                if (l->size)
                    memcpy(out + l->data_off, l->data, l->size);
            }
        }
    }
}

/* ------------------------------------------------------------------ files */
static uint8_t *read_file(const char *path, size_t *size, int for_write)
{
    int fd = open(path, (for_write ? O_RDWR : O_RDONLY) | O_CLOEXEC);
    if (fd < 0) {
        aw_set_last_error(aw_errno_to_win(errno));
        return NULL;
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || (uint64_t)st.st_size > 0x7FFFFFFFu) {
        close(fd);
        aw_set_last_error(ERR_BAD_EXE_FORMAT);
        return NULL;
    }
    size_t n = (size_t)st.st_size, got = 0;
    uint8_t *buf = malloc(n ? n : 1);
    if (!buf) {
        close(fd);
        aw_set_last_error(ERR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    while (got < n) {
        ssize_t r = read(fd, buf + got, n - got);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            break;
        got += (size_t)r;
    }
    close(fd);
    *size = got;
    return buf;
}

static int write_file(const char *path, const uint8_t *buf, size_t size)
{
    int fd = open(path, O_WRONLY | O_TRUNC | O_CLOEXEC);
    if (fd < 0) {
        aw_set_last_error(aw_errno_to_win(errno));
        return 0;
    }
    size_t done = 0;
    while (done < size) {
        ssize_t r = write(fd, buf + done, size - done);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0) {
            aw_set_last_error(aw_errno_to_win(r < 0 ? errno : ENOSPC));
            close(fd);
            return 0;
        }
        done += (size_t)r;
    }
    if (close(fd) != 0) {
        aw_set_last_error(aw_errno_to_win(errno));
        return 0;
    }
    return 1;
}

/* CheckSumMappedFile: 16-bit one's complement style sum of the file with the field as zero, plus the
 * file length */
static uint32_t pe_checksum(const uint8_t *buf, size_t size, uint32_t field)
{
    uint64_t sum = 0;
    for (size_t i = 0; i + 1 < size; i += 2) {
        if (i == field || i == field + 2)
            continue;
        sum += rd16(buf + i);
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    if (size & 1) {
        sum += buf[size - 1];
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    sum = (sum & 0xFFFF) + (sum >> 16);
    return (uint32_t)(sum + size);
}

/* ------------------------------------------------------------------ rebuilding the image */
struct sect {
    uint8_t hdr[40];
    uint32_t va, vsize, raw, rawsize, chars;   /* as in the file read */
    uint32_t nva, nraw, nrawsize, nvsize;      /* as written */
    int is_rsrc;                               /* holds the new resource directory */
    int old;                                   /* index in the file read, -1 for a new section */
};

/* section index holding rva in the file read, -1 if none */
static int sect_of(const struct sect *s, int n, uint32_t rva)
{
    for (int i = 0; i < n; i++)
        if (s[i].old >= 0 && rva >= s[i].va && rva - s[i].va < sect_span(s[i].vsize, s[i].rawsize))
            return i;
    return -1;
}

/* a section whose address nothing depends on but the directories fixed here: the base relocations,
 * or a discardable non-code section (debug information) that only the debug directory may point to */
static int movable(const struct pe *p, const struct sect *s, int n, int i)
{
    if (s[i].chars & (SCN_CNT_CODE | SCN_MEM_EXECUTE))
        return 0;
    int reloc = 0;
    for (uint32_t d = 0; d < p->ndirs; d++) {
        uint32_t rva, size;
        if (d == DIR_SECURITY || !dir_get(p, d, &rva, &size) || sect_of(s, n, rva) != i)
            continue;
        if (d == DIR_BASERELOC)
            reloc = 1;
        else if (d != DIR_DEBUG)
            return 0;
    }
    return reloc || !memcmp(s[i].hdr, ".reloc\0", 8) || (s[i].chars & SCN_MEM_DISCARDABLE);
}

/* old file offset -> new file offset: inside a section's raw data or in the overlay */
static uint32_t map_off(const struct sect *s, int n, uint32_t off, uint32_t old_end, uint32_t new_end)
{
    if (off >= old_end)
        return off - old_end + new_end;
    for (int i = 0; i < n; i++)
        if (s[i].old >= 0 && !s[i].is_rsrc && s[i].rawsize && off >= s[i].raw && off - s[i].raw < s[i].rawsize)
            return s[i].nraw + (off - s[i].raw);
    return off;
}

static int rebuild(struct resupd *u)
{
    size_t size;
    uint8_t *buf = read_file(u->path, &size, 1);
    if (!buf)
        return 0;
    struct pe p;
    if (!pe_parse(buf, size, &p)) {
        free(buf);
        aw_set_last_error(ERR_BAD_EXE_FORMAT);
        return 0;
    }
    int n = p.nsects, ok = 0;
    struct sect *s = calloc((size_t)n + 1, sizeof *s);
    uint8_t *out = NULL;
    if (!s) {
        aw_set_last_error(ERR_NOT_ENOUGH_MEMORY);
        goto done;
    }
    uint32_t old_end = p.hdrsize < size ? p.hdrsize : (uint32_t)size;
    for (int i = 0; i < n; i++) {
        memcpy(s[i].hdr, sect_hdr(&p, i), 40);
        s[i].vsize = rd32(s[i].hdr + 8);
        s[i].va = rd32(s[i].hdr + 12);
        s[i].rawsize = rd32(s[i].hdr + 16);
        s[i].raw = rd32(s[i].hdr + 20);
        s[i].chars = rd32(s[i].hdr + 36);
        s[i].old = i;
        if (!s[i].rawsize)
            s[i].raw = 0;
        if (s[i].rawsize && (uint64_t)s[i].raw + s[i].rawsize > size) { /* truncated file */
            aw_set_last_error(ERR_BAD_EXE_FORMAT);
            goto done;
        }
        if (i && s[i].va < s[i - 1].va + sect_span(s[i - 1].vsize, s[i - 1].rawsize)) {
            aw_set_last_error(ERR_BAD_EXE_FORMAT);
            goto done;
        }
        if (s[i].rawsize && s[i].raw + s[i].rawsize > old_end)
            old_end = s[i].raw + s[i].rawsize;
    }

    /* the current resource section: the directory starts it and nothing else lives there */
    int r = -1;
    uint32_t drva, dsize;
    if (dir_get(&p, DIR_RESOURCE, &drva, &dsize)) {
        r = sect_of(s, n, drva);
        if (r >= 0 && s[r].va != drva)
            r = -1;
        for (uint32_t d = 0; r >= 0 && d < p.ndirs; d++) {
            uint32_t rva, sz;
            if (d != DIR_RESOURCE && d != DIR_SECURITY && dir_get(&p, d, &rva, &sz) && sect_of(s, n, rva) == r)
                r = -1;
        }
        if (r >= 0 && (s[r].chars & (SCN_CNT_CODE | SCN_MEM_EXECUTE)))
            r = -1;
    }
    int tail = n;
    while (tail > 0 && tail - 1 != r && movable(&p, s, n, tail - 1))
        tail--;

    uint32_t rsz = rsrc_layout(u->types);
    int at; /* index of the resource section in the new table */
    if (r >= 0 && r + 1 == tail) {
        at = r; /* rewritten in place, the movable tail follows it */
    } else if (r >= 0 && r + 1 < n && align_up(rsz, p.salign) <= s[r + 1].va - s[r].va) {
        at = r; /* fits in its slot */
        tail = n;
    } else {
        at = tail; /* a new section */
        memmove(s + at + 1, s + at, (size_t)(n - at) * sizeof *s);
        memset(&s[at], 0, sizeof s[at]);
        memcpy(s[at].hdr, ".rsrc\0\0", 8);
        s[at].chars = SCN_CNT_INIT_DATA | SCN_MEM_READ;
        wr32(s[at].hdr + 36, s[at].chars);
        s[at].old = -1;
        n++;
    }
    s[at].is_rsrc = 1;

    /* virtual layout */
    for (int i = 0; i < n; i++) {
        s[i].nvsize = s[i].is_rsrc ? rsz : s[i].vsize;
        s[i].nrawsize = s[i].is_rsrc ? align_up(rsz, p.falign) : s[i].rawsize;
        /* before the resource section, the old resource section itself and, when it is rewritten in
         * its slot, the sections after it keep their address; the rest follow one another */
        if (i < at || (i == at && s[i].old >= 0) || (i > at && i < tail)) {
            s[i].nva = s[i].va;
            continue;
        }
        uint32_t prev_end = i ? s[i - 1].nva + sect_span(s[i - 1].nvsize, s[i - 1].nrawsize) : p.hdrsize;
        s[i].nva = align_up(prev_end, p.salign);
    }

    /* header room for the section table */
    uint32_t table_end = p.sects + (uint32_t)n * 40, hdrsize = p.hdrsize;
    if (table_end > hdrsize) {
        hdrsize = align_up(table_end, p.falign);
        if (n && hdrsize > s[0].nva) {
            aw_set_last_error(ERR_NOT_ENOUGH_MEMORY);
            goto done;
        }
    }

    /* file layout: sections keep their raw offset until one has to move */
    uint32_t cursor = hdrsize;
    int moved = 0;
    for (int i = 0; i < n; i++) {
        if (!s[i].nrawsize) {
            s[i].nraw = 0;
            continue;
        }
        if (s[i].old >= 0 && !s[i].is_rsrc && !moved && s[i].raw >= cursor) {
            s[i].nraw = s[i].raw;
        } else {
            s[i].nraw = align_up(cursor, p.falign);
            if (s[i].old < 0 || s[i].is_rsrc || s[i].nraw != s[i].raw || s[i].nrawsize != s[i].rawsize)
                moved = 1;
        }
        if (s[i].is_rsrc && s[i].old >= 0 && s[i].nrawsize != s[i].rawsize)
            moved = 1;
        cursor = s[i].nraw + s[i].nrawsize;
    }
    uint32_t new_end = hdrsize;
    for (int i = 0; i < n; i++)
        if (s[i].nrawsize && s[i].nraw + s[i].nrawsize > new_end)
            new_end = s[i].nraw + s[i].nrawsize;
    size_t overlay = size > old_end ? size - old_end : 0;
    size_t out_size = (size_t)new_end + overlay;
    out = calloc(out_size ? out_size : 1, 1);
    if (!out) {
        aw_set_last_error(ERR_NOT_ENOUGH_MEMORY);
        goto done;
    }
    memcpy(out, buf, p.hdrsize < size ? p.hdrsize : size);
    if (overlay)
        memcpy(out + new_end, buf + old_end, overlay);

    /* contents and the section table */
    uint32_t init_delta_add = 0, init_delta_sub = 0;
    for (int i = 0; i < n; i++) {
        if (s[i].is_rsrc) {
            rsrc_write(out + s[i].nraw, u->types, s[i].nva);
            init_delta_add += s[i].nrawsize;
            if (s[i].old >= 0 && (s[i].chars & SCN_CNT_INIT_DATA))
                init_delta_sub += s[i].rawsize;
        } else if (s[i].nrawsize) {
            memcpy(out + s[i].nraw, buf + s[i].raw, s[i].rawsize);
        }
        uint8_t *h = out + p.sects + (uint32_t)i * 40;
        memcpy(h, s[i].hdr, 40);
        wr32(h + 8, s[i].nvsize);
        wr32(h + 12, s[i].nva);
        wr32(h + 16, s[i].nrawsize);
        wr32(h + 20, s[i].nraw);
        if (s[i].is_rsrc) {
            wr32(h + 24, 0); /* no COFF relocations or line numbers */
            wr32(h + 28, 0);
            wr16(h + 32, 0);
            wr16(h + 34, 0);
        } else {
            uint32_t pr = rd32(h + 24), pl = rd32(h + 28);
            if (pr)
                wr32(h + 24, map_off(s, n, pr, old_end, new_end));
            if (pl)
                wr32(h + 28, map_off(s, n, pl, old_end, new_end));
        }
    }
    wr16(out + p.pe + 6, (uint32_t)n);
    uint32_t symtab = rd32(out + p.pe + 12);
    if (symtab)
        wr32(out + p.pe + 12, map_off(s, n, symtab, old_end, new_end));

    /* data directories */
    for (uint32_t d = 0; d < p.ndirs; d++) {
        uint8_t *e = out + p.dirs + d * 8;
        uint32_t rva = rd32(e);
        if (d == DIR_RESOURCE) {
            wr32(e, s[at].nva);
            wr32(e + 4, rsz);
            continue;
        }
        if (!rva)
            continue;
        if (d == DIR_SECURITY) { /* a file offset */
            wr32(e, map_off(s, n, rva, old_end, new_end));
            continue;
        }
        if (d == DIR_BOUND_IMPORT && rva < table_end && rva + rd32(e + 4) > p.sects + (uint32_t)p.nsects * 40) {
            wr32(e, 0); /* overwritten by the grown section table */
            wr32(e + 4, 0);
            continue;
        }
        int i = sect_of(s, n, rva);
        if (i >= 0)
            wr32(e, rva - s[i].va + s[i].nva);
    }
    /* debug directory entries: AddressOfRawData (RVA) and PointerToRawData (file offset) */
    uint32_t dbg_rva, dbg_size;
    if (dir_get(&p, DIR_DEBUG, &dbg_rva, &dbg_size)) {
        int i = sect_of(s, n, dbg_rva);
        if (i >= 0 && s[i].nrawsize && dbg_rva - s[i].va + dbg_size <= s[i].nrawsize) {
            uint8_t *de = out + s[i].nraw + (dbg_rva - s[i].va);
            for (uint32_t k = 0; k + 28 <= dbg_size; k += 28) {
                uint32_t a = rd32(de + k + 20), po = rd32(de + k + 24);
                int j = a ? sect_of(s, n, a) : -1;
                if (j >= 0)
                    wr32(de + k + 20, a - s[j].va + s[j].nva);
                if (po)
                    wr32(de + k + 24, map_off(s, n, po, old_end, new_end));
            }
        }
    }

    /* optional header */
    uint8_t *opt = out + p.opt;
    uint32_t initd = rd32(opt + 8);
    initd = initd + init_delta_add >= init_delta_sub ? initd + init_delta_add - init_delta_sub : 0;
    wr32(opt + 8, initd);
    uint32_t image_end = hdrsize;
    for (int i = 0; i < n; i++) {
        uint32_t e = s[i].nva + sect_span(s[i].nvsize, s[i].nrawsize);
        if (e > image_end)
            image_end = e;
    }
    wr32(opt + 56, align_up(image_end, p.salign));
    wr32(opt + 60, hdrsize);
    if (rd32(opt + 64))
        wr32(opt + 64, pe_checksum(out, out_size, p.opt + 64));

    ok = write_file(u->path, out, out_size);
done:
    free(out);
    free(s);
    free(buf);
    return ok;
}

/* ------------------------------------------------------------------ API */
static struct resupd *resupd_from(HANDLE h)
{
    struct resupd *u = h;
    if (!u || u == INVALID_HANDLE_VALUE || u->magic != RESUPD_MAGIC) {
        aw_set_last_error(ERR_INVALID_HANDLE);
        return NULL;
    }
    return u;
}

static HANDLE begin_update(char *path, BOOL delete_existing)
{
    if (!path) {
        aw_set_last_error(ERR_INVALID_PARAMETER);
        return NULL;
    }
    size_t size;
    uint8_t *buf = read_file(path, &size, 1);
    if (!buf) {
        free(path);
        return NULL;
    }
    struct pe p;
    struct resupd *u = NULL;
    if (!pe_parse(buf, size, &p)) {
        aw_set_last_error(ERR_BAD_EXE_FORMAT);
        goto fail;
    }
    u = calloc(1, sizeof *u);
    if (!u) {
        aw_set_last_error(ERR_NOT_ENOUGH_MEMORY);
        goto fail;
    }
    u->magic = RESUPD_MAGIC;
    u->path = path;
    if (!delete_existing && !read_resources(&p, &u->types)) {
        node_free(u->types);
        free(u);
        u = NULL;
        aw_set_last_error(ERR_NOT_ENOUGH_MEMORY);
        goto fail;
    }
    free(buf);
    return u;
fail:
    free(buf);
    free(path);
    return NULL;
}

API(kernel32, HANDLE, BeginUpdateResourceW, (LPCWSTR file, BOOL delete_existing))
{
    if (!file || !file[0]) {
        aw_set_last_error(ERR_INVALID_PARAMETER);
        return NULL;
    }
    return begin_update(aw_unix_pathW(file), delete_existing);
}

API(kernel32, HANDLE, BeginUpdateResourceA, (LPCSTR file, BOOL delete_existing))
{
    if (!file || !file[0]) {
        aw_set_last_error(ERR_INVALID_PARAMETER);
        return NULL;
    }
    return begin_update(aw_unix_path(file), delete_existing);
}

API(kernel32, BOOL, UpdateResourceW, (HANDLE h, LPCWSTR type, LPCWSTR name, WORD lang, LPVOID data, DWORD cb))
{
    struct resupd *u = resupd_from(h);
    if (!u)
        return FALSE;
    if (!type || !name || (!data && cb)) {
        aw_set_last_error(ERR_INVALID_PARAMETER);
        return FALSE;
    }
    WCHAR *tn, *nn;
    WORD tid, nid;
    if (!res_key(type, &tn, &tid)) {
        aw_set_last_error(ERR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    if (!res_key(name, &nn, &nid)) {
        free(tn);
        aw_set_last_error(ERR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    BOOL ok = TRUE;
    if (!data) { /* delete; deleting what is not there succeeds */
        struct rnode *t = node_get(&u->types, tn, tid, 0);
        struct rnode *nm = t ? node_get(&t->kids, nn, nid, 0) : NULL;
        struct rnode *l = nm ? node_get(&nm->kids, NULL, lang, 0) : NULL;
        if (l) {
            node_unlink(&nm->kids, l);
            if (!nm->kids)
                node_unlink(&t->kids, nm);
            if (!t->kids)
                node_unlink(&u->types, t);
        }
    } else {
        uint8_t *copy = malloc(cb ? cb : 1);
        struct rnode *t = copy ? node_get(&u->types, tn, tid, 1) : NULL;
        struct rnode *nm = t ? node_get(&t->kids, nn, nid, 1) : NULL;
        struct rnode *l = nm ? node_get(&nm->kids, NULL, lang, 1) : NULL;
        if (!l) {
            free(copy);
            if (nm && !nm->kids)
                node_unlink(&t->kids, nm);
            if (t && !t->kids)
                node_unlink(&u->types, t);
            aw_set_last_error(ERR_NOT_ENOUGH_MEMORY);
            ok = FALSE;
        } else {
            if (cb)
                memcpy(copy, data, cb);
            free(l->data);
            l->data = copy;
            l->size = cb;
            l->codepage = 0;
        }
    }
    free(tn);
    free(nn);
    return ok;
}

static const void *ansi_key(LPCSTR s, WCHAR **owned)
{
    *owned = NULL;
    if (!s || IS_INTRESOURCE(s))
        return s;
    *owned = aw_u2w(s, -1);
    return *owned;
}

API(kernel32, BOOL, UpdateResourceA, (HANDLE h, LPCSTR type, LPCSTR name, WORD lang, LPVOID data, DWORD cb))
{
    WCHAR *wt, *wn;
    const void *t = ansi_key(type, &wt), *nm = ansi_key(name, &wn);
    if ((type && !t) || (name && !nm)) {
        free(wt);
        free(wn);
        aw_set_last_error(ERR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    BOOL r = __aw_kernel32_UpdateResourceW(h, t, nm, lang, data, cb);
    free(wt);
    free(wn);
    return r;
}

API(kernel32, BOOL, EndUpdateResourceW, (HANDLE h, BOOL discard))
{
    struct resupd *u = resupd_from(h);
    if (!u)
        return FALSE;
    BOOL ok = discard ? TRUE : rebuild(u);
    u->magic = 0;
    node_free(u->types);
    free(u->path);
    free(u);
    return ok;
}

API(kernel32, BOOL, EndUpdateResourceA, (HANDLE h, BOOL discard))
{
    return __aw_kernel32_EndUpdateResourceW(h, discard);
}
