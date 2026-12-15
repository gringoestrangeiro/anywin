/* BeginUpdateResource / UpdateResource / EndUpdateResource on PE32 and PE32+ files: adding resources
 * by id, by name ("name" is stored as "NAME", "#300" as the id 300) and under a string type, replacing
 * and deleting one, keeping or dropping the existing resources, EndUpdateResource(fDiscard) leaving
 * the file alone, the A variants, the errors; the rewritten file is checked by parsing it: resources
 * readable, directory order, section layout, base relocations moved intact after the resources, the
 * overlay (data appended after the last section) still at the end, the checksum.
 * Usage: probe TEMPLATE.exe...   (each template is copied and rewritten in the current directory;
 *        the last state of the first one is left as updated.exe, holding RT_RCDATA 1)
 *        probe --child           prints its own RT_RCDATA 1 (run on updated.exe) */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static int fails;
#define CHECK(c, ...) do { if (c) printf("ok   "); else { printf("FAIL "); fails++; } printf(__VA_ARGS__); printf("\n"); } while (0)

static const char overlay_magic[] = "OVERLAY-MAGIC-k32_resupdate";

static unsigned char *load(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *b = malloc(n > 0 ? (size_t)n : 1);
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) {
        free(b);
        b = NULL;
    }
    fclose(f);
    *size = (size_t)n;
    return b;
}

static int save(const char *path, const void *b, size_t n)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        return 0;
    int ok = fwrite(b, 1, n, f) == n;
    return fclose(f) == 0 && ok;
}

static unsigned rd16(const unsigned char *p) { return p[0] | p[1] << 8; }
static unsigned rd32(const unsigned char *p) { return rd16(p) | rd16(p + 2) << 16; }

/* ------------------------------------------------------------------ a small PE reader */
typedef struct {
    const unsigned char *b;
    size_t size;
    unsigned pe, opt, sects, nsects, dirs, ndirs, pe32p, salign, falign;
} pe_t;

static int pe_open(pe_t *p, const unsigned char *b, size_t size)
{
    memset(p, 0, sizeof *p);
    p->b = b;
    p->size = size;
    if (size < 0x40 || rd16(b) != 0x5a4d)
        return 0;
    p->pe = rd32(b + 0x3c);
    if (p->pe + 24 > size || rd32(b + p->pe) != 0x4550)
        return 0;
    p->nsects = rd16(b + p->pe + 6);
    p->opt = p->pe + 24;
    p->sects = p->opt + rd16(b + p->pe + 20);
    p->pe32p = rd16(b + p->opt) == 0x20b;
    p->dirs = p->opt + (p->pe32p ? 112 : 96);
    p->ndirs = rd32(b + p->opt + (p->pe32p ? 108 : 92));
    p->salign = rd32(b + p->opt + 32);
    p->falign = rd32(b + p->opt + 36);
    return p->sects + p->nsects * 40 <= size;
}

static const unsigned char *sect(const pe_t *p, unsigned i) { return p->b + p->sects + i * 40; }
static unsigned dir_rva(const pe_t *p, unsigned i) { return i < p->ndirs ? rd32(p->b + p->dirs + i * 8) : 0; }
static unsigned dir_size(const pe_t *p, unsigned i) { return i < p->ndirs ? rd32(p->b + p->dirs + i * 8 + 4) : 0; }

static int sect_of(const pe_t *p, unsigned rva)
{
    for (unsigned i = 0; i < p->nsects; i++) {
        const unsigned char *s = sect(p, i);
        unsigned va = rd32(s + 12), vs = rd32(s + 8) ? rd32(s + 8) : rd32(s + 16);
        if (rva >= va && rva - va < vs)
            return (int)i;
    }
    return -1;
}

static const unsigned char *rva_ptr(const pe_t *p, unsigned rva, unsigned len)
{
    int i = sect_of(p, rva);
    if (i < 0)
        return NULL;
    const unsigned char *s = sect(p, (unsigned)i);
    unsigned d = rva - rd32(s + 12);
    if (d + len > rd32(s + 16) || rd32(s + 20) + d + len > p->size)
        return NULL;
    return p->b + rd32(s + 20) + d;
}

/* key: an id (IS_INTRESOURCE) or a UTF-16 name compared exactly */
static const unsigned char *res_entry(const pe_t *p, const unsigned char *root, unsigned rlen, unsigned off,
                                      const WCHAR *key, unsigned *to)
{
    if (off + 16 > rlen)
        return NULL;
    const unsigned char *d = root + off;
    unsigned n = rd16(d + 12) + rd16(d + 14);
    for (unsigned i = 0; i < n && off + 16 + i * 8 + 8 <= rlen; i++) {
        const unsigned char *e = d + 16 + i * 8;
        unsigned nm = rd32(e);
        int match;
        if (nm & 0x80000000u) {
            if (IS_INTRESOURCE(key))
                continue;
            const unsigned char *s = root + (nm & 0x7FFFFFFF);
            unsigned len = rd16(s);
            match = len == wcslen(key);
            for (unsigned k = 0; match && k < len; k++)
                match = rd16(s + 2 + 2 * k) == key[k];
        } else {
            match = IS_INTRESOURCE(key) && (WORD)(ULONG_PTR)key == (WORD)nm;
        }
        if (match) {
            *to = rd32(e + 4);
            return e;
        }
    }
    return NULL;
}

/* data of type/name/lang (lang 0xFFFF: the first) or NULL */
static const unsigned char *res_find(const pe_t *p, const WCHAR *type, const WCHAR *name, int lang, unsigned *size)
{
    unsigned rva = dir_rva(p, 2), to;
    if (!rva)
        return NULL;
    int si = sect_of(p, rva);
    if (si < 0)
        return NULL;
    const unsigned char *s = sect(p, (unsigned)si);
    unsigned rlen = rd32(s + 16) - (rva - rd32(s + 12));
    const unsigned char *root = rva_ptr(p, rva, 16);
    if (!root || !res_entry(p, root, rlen, 0, type, &to) || !(to & 0x80000000u))
        return NULL;
    if (!res_entry(p, root, rlen, to & 0x7FFFFFFF, name, &to) || !(to & 0x80000000u))
        return NULL;
    unsigned ld = to & 0x7FFFFFFF;
    if (lang == 0xFFFF) {
        if (ld + 24 > rlen || rd16(root + ld + 12) + rd16(root + ld + 14) == 0)
            return NULL;
        to = rd32(root + ld + 16 + 4);
    } else if (!res_entry(p, root, rlen, ld, (const WCHAR *)(ULONG_PTR)(WORD)lang, &to)) {
        return NULL;
    }
    if (to & 0x80000000u || to + 16 > rlen)
        return NULL;
    *size = rd32(root + to + 4);
    return rva_ptr(p, rd32(root + to), *size);
}

static int res_has(const pe_t *p, const WCHAR *type, const WCHAR *name, int lang, const void *data, unsigned len)
{
    unsigned size;
    const unsigned char *d = res_find(p, type, name, lang, &size);
    return d && size == len && !memcmp(d, data, len);
}

/* every directory: named entries first, names ascending, then ids ascending; returns 1 if sorted */
static int dir_sorted(const unsigned char *root, unsigned rlen, unsigned off, int level)
{
    if (off + 16 > rlen)
        return 0;
    const unsigned char *d = root + off;
    unsigned named = rd16(d + 12), n = named + rd16(d + 14);
    for (unsigned i = 0; i < n; i++) {
        const unsigned char *e = d + 16 + i * 8;
        unsigned nm = rd32(e), to = rd32(e + 4);
        if (((nm & 0x80000000u) != 0) != (i < named))
            return 0;
        if (i > 0) {
            unsigned pnm = rd32(e - 8);
            if (i < named) {
                const unsigned char *a = root + (pnm & 0x7FFFFFFF), *b = root + (nm & 0x7FFFFFFF);
                unsigned la = rd16(a), lb = rd16(b), k = 0, c = 0;
                for (; k < la && k < lb && !c; k++)
                    c = rd16(a + 2 + 2 * k) != rd16(b + 2 + 2 * k) ? (rd16(a + 2 + 2 * k) < rd16(b + 2 + 2 * k) ? 1 : 2) : 0;
                if (c == 2 || (!c && la >= lb))
                    return 0;
            } else if (i > named && (pnm & 0xFFFF) >= (nm & 0xFFFF)) {
                return 0;
            }
        }
        if (level < 2 && !((to & 0x80000000u) && dir_sorted(root, rlen, to & 0x7FFFFFFF, level + 1)))
            return 0;
    }
    return 1;
}

static unsigned checksum(const unsigned char *b, size_t size, unsigned field)
{
    unsigned long long sum = 0;
    for (size_t i = 0; i + 1 < size; i += 2) {
        if (i == field || i == field + 2)
            continue;
        sum += rd16(b + i);
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    if (size & 1)
        sum = ((sum + b[size - 1]) & 0xFFFF) + ((sum + b[size - 1]) >> 16);
    sum = (sum & 0xFFFF) + (sum >> 16);
    return (unsigned)(sum + size);
}

/* structure of a rewritten file: section order, alignment, raw data in the file, SizeOfImage, the
 * resource directory sorted, the checksum, base relocations equal to `reloc` (when given) and after
 * the resources, the overlay at the end */
static void check_layout(const char *tag, const pe_t *p, const unsigned char *reloc, unsigned reloc_len,
                         const unsigned char *overlay, size_t overlay_len, unsigned sym_in_overlay)
{
    int ok = p->nsects > 0;
    unsigned end_va = 0, raw_end = 0;
    for (unsigned i = 0; i < p->nsects && ok; i++) {
        const unsigned char *s = sect(p, i);
        unsigned va = rd32(s + 12), vs = rd32(s + 8) ? rd32(s + 8) : rd32(s + 16);
        unsigned raw = rd32(s + 20), rs = rd32(s + 16);
        ok = va % p->salign == 0 && va >= end_va && raw % p->falign == 0 && rs % p->falign == 0 &&
             (!rs || raw + rs <= p->size);
        end_va = va + vs;
        if (rs && raw + rs > raw_end)
            raw_end = raw + rs;
    }
    unsigned image = rd32(p->b + p->opt + 56);
    CHECK(ok && image == (end_va + p->salign - 1) / p->salign * p->salign, "%s: sections ordered and aligned, SizeOfImage %#x", tag, image);
    unsigned rva = dir_rva(p, 2);
    int rs = sect_of(p, rva);
    CHECK(rs >= 0 && rd32(sect(p, (unsigned)rs) + 12) == rva && !memcmp(sect(p, (unsigned)rs), ".rsrc", 6) &&
          dir_size(p, 2) <= rd32(sect(p, (unsigned)rs) + 8),
          "%s: resource directory starts the .rsrc section", tag);
    if (rs >= 0) {
        const unsigned char *s = sect(p, (unsigned)rs);
        CHECK(dir_sorted(p->b + rd32(s + 20), rd32(s + 16), 0, 0), "%s: resource directories sorted", tag);
    }
    unsigned cs = rd32(p->b + p->opt + 64);
    CHECK(!cs || cs == checksum(p->b, p->size, p->opt + 64), "%s: checksum %#x", tag, cs);
    if (reloc) {
        unsigned rr = dir_rva(p, 5);
        int ri = sect_of(p, rr);
        const unsigned char *data = rva_ptr(p, rr, reloc_len);
        CHECK(ri > rs && dir_size(p, 5) == reloc_len && data && !memcmp(data, reloc, reloc_len),
              "%s: base relocations intact in section %d, after the resources (%d)", tag, ri, rs);
    }
    if (overlay)
        CHECK(p->size == raw_end + overlay_len && !memcmp(p->b + raw_end, overlay, overlay_len),
              "%s: overlay of %u bytes kept after the last section", tag, (unsigned)overlay_len);
    if (sym_in_overlay)
        CHECK(rd32(p->b + p->pe + 12) == raw_end + sym_in_overlay, "%s: PointerToSymbolTable follows the overlay", tag);
}

#define RTW(x) ((const WCHAR *)(ULONG_PTR)(x))

static void run_template(const char *tmpl, int first)
{
    size_t tsize, size;
    unsigned char *t = load(tmpl, &tsize);
    pe_t p;
    if (!t || !pe_open(&p, t, tsize)) {
        CHECK(0, "%s: template readable", tmpl);
        return;
    }
    char tag[64];
    snprintf(tag, sizeof tag, "%s %s", tmpl, p.pe32p ? "PE32+" : "PE32");
    int had_rc = res_has(&p, RTW(10), L"RCKEEP", 0xFFFF, "kept-resource-data", 19);
    printf("%s: template has the .rc resources: %d, %u sections\n", tag, had_rc, p.nsects);

    /* the template's base relocations, to find them again moved */
    unsigned reloc_len = dir_size(&p, 5);
    unsigned char *reloc = NULL;
    if (dir_rva(&p, 5) && rva_ptr(&p, dir_rva(&p, 5), reloc_len)) {
        reloc = malloc(reloc_len);
        memcpy(reloc, rva_ptr(&p, dir_rva(&p, 5), reloc_len), reloc_len);
    }

    /* a copy with an overlay: what the template has past its last section (a COFF symbol and string
     * table) and a block appended here */
    unsigned traw_end = 0, tsym = rd32(t + p.pe + 12);
    for (unsigned i = 0; i < p.nsects; i++) {
        const unsigned char *s = sect(&p, i);
        if (rd32(s + 16) && rd32(s + 20) + rd32(s + 16) > traw_end)
            traw_end = rd32(s + 20) + rd32(s + 16);
    }
    size_t overlay_len = tsize - traw_end + 333;
    unsigned char *overlay = malloc(overlay_len);
    memcpy(overlay, t + traw_end, tsize - traw_end);
    unsigned char *mine = overlay + (tsize - traw_end);
    memcpy(mine, overlay_magic, sizeof overlay_magic);
    for (unsigned i = sizeof overlay_magic; i < 333; i++)
        mine[i] = (unsigned char)(i * 7);
    printf("%s: overlay of %u bytes, %u from the template\n", tag, (unsigned)overlay_len, (unsigned)(tsize - traw_end));
    const char *work = "work.exe";
    unsigned char *w = malloc(tsize + 333);
    memcpy(w, t, tsize);
    memcpy(w + tsize, mine, 333);
    save(work, w, tsize + 333);
    free(w);

    /* 1: add by id, by name, "#300", a string type with large data, keep what is there */
    static unsigned char big[70000];
    for (unsigned i = 0; i < sizeof big; i++)
        big[i] = (unsigned char)(i * 13 + 1);
    HANDLE h = BeginUpdateResourceW(L"work.exe", FALSE);
    CHECK(h != NULL, "%s: BeginUpdateResourceW", tag);
    CHECK(UpdateResourceW(h, RTW(10), RTW(1), 0x409, "hello-resource-one", 18), "%s: add RCDATA 1", tag);
    CHECK(UpdateResourceW(h, RTW(10), L"MyData", 0, "named-data", 10), "%s: add RCDATA MyData", tag);
    CHECK(UpdateResourceW(h, RTW(10), L"#300", 0, "three-hundred", 13), "%s: add RCDATA #300", tag);
    CHECK(UpdateResourceW(h, L"custom", RTW(5), 0x407, big, sizeof big), "%s: add CUSTOM 5 (70000 bytes)", tag);
    CHECK(UpdateResourceW(h, L"Zeta", L"b", 0, "zb", 2) && UpdateResourceW(h, L"Zeta", L"a", 0, "za", 2) &&
          UpdateResourceW(h, L"Alpha", RTW(2), 0, "a2", 2) && UpdateResourceW(h, RTW(10), RTW(2), 0x409, "two", 3) &&
          UpdateResourceW(h, RTW(10), RTW(2), 0x407, "zwei", 4),
          "%s: add more entries out of order", tag);
    CHECK(EndUpdateResourceW(h, FALSE), "%s: EndUpdateResourceW (error %lu)", tag, GetLastError());
    unsigned char *b = load(work, &size);
    if (!b || !pe_open(&p, b, size)) {
        CHECK(0, "%s: rewritten file is a PE", tag);
        return;
    }
    check_layout(tag, &p, reloc, reloc_len, overlay, overlay_len, tsym ? tsym - traw_end : 0);
    CHECK(res_has(&p, RTW(10), RTW(1), 0x409, "hello-resource-one", 18), "%s: RCDATA 1 readable", tag);
    CHECK(res_has(&p, RTW(10), L"MYDATA", 0, "named-data", 10) && !res_has(&p, RTW(10), L"MyData", 0, "named-data", 10),
          "%s: name stored upper-cased", tag);
    CHECK(res_has(&p, RTW(10), RTW(300), 0, "three-hundred", 13), "%s: #300 stored as the id 300", tag);
    CHECK(res_has(&p, L"CUSTOM", RTW(5), 0x407, big, sizeof big), "%s: CUSTOM 5 readable", tag);
    CHECK(res_has(&p, L"ZETA", L"A", 0, "za", 2) && res_has(&p, L"ZETA", L"B", 0, "zb", 2) &&
          res_has(&p, L"ALPHA", RTW(2), 0, "a2", 2) && res_has(&p, RTW(10), RTW(2), 0x407, "zwei", 4) &&
          res_has(&p, RTW(10), RTW(2), 0x409, "two", 3),
          "%s: the other entries readable", tag);
    if (had_rc)
        CHECK(res_has(&p, RTW(10), L"RCKEEP", 0xFFFF, "kept-resource-data", 19) &&
              res_has(&p, RTW(10), RTW(7), 0xFFFF, "seven", 6) && res_find(&p, RTW(6), RTW(1), 0xFFFF, &(unsigned){0}),
              "%s: existing resources kept", tag);
    free(b);

    /* 2: replace, delete, the A calls */
    h = BeginUpdateResourceA("work.exe", FALSE);
    CHECK(h != NULL, "%s: BeginUpdateResourceA", tag);
    CHECK(UpdateResourceW(h, RTW(10), RTW(1), 0x409, NULL, 0), "%s: delete RCDATA 1", tag);
    CHECK(UpdateResourceW(h, RTW(10), RTW(999), 0, NULL, 0), "%s: deleting a missing entry succeeds", tag);
    CHECK(UpdateResourceW(h, RTW(10), L"mydata", 0, "short", 5), "%s: replace MYDATA", tag);
    CHECK(UpdateResourceA(h, (LPCSTR)RT_RCDATA, "AnsiName", 0, "ansi", 4), "%s: UpdateResourceA", tag);
    CHECK(UpdateResourceW(h, L"custom", RTW(5), 0x407, NULL, 0), "%s: delete CUSTOM 5 (its type goes)", tag);
    CHECK(EndUpdateResourceA(h, FALSE), "%s: EndUpdateResourceA", tag);
    b = load(work, &size);
    if (!b || !pe_open(&p, b, size)) {
        CHECK(0, "%s: rewritten file is a PE", tag);
        return;
    }
    check_layout(tag, &p, reloc, reloc_len, overlay, overlay_len, tsym ? tsym - traw_end : 0);
    unsigned dummy;
    CHECK(!res_find(&p, RTW(10), RTW(1), 0x409, &dummy), "%s: RCDATA 1 deleted", tag);
    CHECK(!res_find(&p, L"CUSTOM", RTW(5), 0xFFFF, &dummy), "%s: CUSTOM deleted", tag);
    CHECK(res_has(&p, RTW(10), L"MYDATA", 0, "short", 5), "%s: MYDATA replaced", tag);
    CHECK(res_has(&p, RTW(10), L"ANSINAME", 0, "ansi", 4), "%s: ANSI name stored upper-cased", tag);
    CHECK(res_has(&p, RTW(10), RTW(300), 0, "three-hundred", 13), "%s: RCDATA 300 still there", tag);

    /* 3: discard leaves the file untouched */
    h = BeginUpdateResourceW(L"work.exe", TRUE);
    CHECK(h && UpdateResourceW(h, RTW(10), RTW(1), 0, "x", 1), "%s: update to discard", tag);
    SetLastError(0xdead);
    BOOL r = UpdateResourceW(h, RTW(10), RTW(1), 0, NULL, 5);
    printf("%s: no data with a size: %d, error %lu\n", tag, r, GetLastError());
    CHECK(EndUpdateResourceW(h, TRUE), "%s: discarded update", tag);
    size_t size2;
    unsigned char *b2 = load(work, &size2);
    CHECK(b2 && size2 == size && !memcmp(b, b2, size), "%s: discarded update leaves the file unchanged", tag);
    free(b);
    free(b2);

    /* 4: delete the existing resources */
    h = BeginUpdateResourceW(L"work.exe", TRUE);
    CHECK(h && UpdateResourceW(h, RTW(10), RTW(1), MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL), "child-payload", 13) &&
          EndUpdateResourceW(h, FALSE),
          "%s: update with bDeleteExisting", tag);
    b = load(work, &size);
    if (!b || !pe_open(&p, b, size)) {
        CHECK(0, "%s: rewritten file is a PE", tag);
        return;
    }
    check_layout(tag, &p, reloc, reloc_len, overlay, overlay_len, tsym ? tsym - traw_end : 0);
    CHECK(res_has(&p, RTW(10), RTW(1), 0, "child-payload", 13) && !res_find(&p, RTW(10), L"MYDATA", 0xFFFF, &dummy) &&
          !res_find(&p, RTW(10), L"RCKEEP", 0xFFFF, &dummy) && !res_find(&p, RTW(6), RTW(1), 0xFFFF, &dummy),
          "%s: only the new resource is left", tag);
    if (first)
        save("updated.exe", b, size);
    free(b);

    /* 5: everything deleted: an empty directory */
    h = BeginUpdateResourceW(L"work.exe", TRUE);
    CHECK(h && EndUpdateResourceW(h, FALSE), "%s: update to no resources", tag);
    b = load(work, &size);
    if (b && pe_open(&p, b, size)) {
        check_layout(tag, &p, reloc, reloc_len, overlay, overlay_len, tsym ? tsym - traw_end : 0);
        CHECK(!res_find(&p, RTW(10), RTW(1), 0xFFFF, &dummy), "%s: no resources left", tag);
    }
    free(b);
    free(reloc);
    free(overlay);
    free(t);
    DeleteFileA(work);
}

static int child(void)
{
    HRSRC r = FindResourceW(NULL, MAKEINTRESOURCEW(1), (LPCWSTR)RT_RCDATA);
    if (!r) {
        printf("child: no RCDATA 1 (error %lu)\n", GetLastError());
        return 1;
    }
    DWORD n = SizeofResource(NULL, r);
    const char *d = LockResource(LoadResource(NULL, r));
    printf("child: %.*s\n", (int)n, d ? d : "");
    return 0;
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "--child"))
        return child();

    /* errors */
    SetLastError(0);
    CHECK(!BeginUpdateResourceW(L"no-such-file.exe", FALSE) && GetLastError() == ERROR_FILE_NOT_FOUND,
          "missing file: ERROR_FILE_NOT_FOUND (%lu)", GetLastError());
    save("text.txt", "this is not a PE file at all, just some text", 44);
    SetLastError(0);
    CHECK(!BeginUpdateResourceW(L"text.txt", FALSE), "not a PE: fails (error %lu)", GetLastError());
    DeleteFileA("text.txt");
    CHECK(!UpdateResourceW(NULL, RTW(10), RTW(1), 0, "x", 1), "UpdateResource with no handle fails");
    CHECK(!EndUpdateResourceW(NULL, FALSE), "EndUpdateResource with no handle fails");

    for (int i = 1; i < argc; i++)
        run_template(argv[i], i == 1);
    printf("done fails=%d\n", fails);
    return fails != 0;
}
