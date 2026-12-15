/* anywin runtime - DirectWrite (dwrite.dll), the subset Windows programs use for font management
 * and glyph outlines: the factory, system font collection and families, fonts, faces with metrics,
 * cmap and outlines, font files, and the simple text/rendering helper objects.
 *
 * The fonts are the same installed faces the rest of the runtime sees (font_list.c / font.c): the
 * collection groups them by family, style matching picks the closest weight/style, and glyph
 * metrics and outlines come from the TrueType/OpenType file itself (aw_ft_* in font.c). */
#include "aw.h"
#include <stdarg.h>
#include <pthread.h>
#include <sys/stat.h>
int aw_font_list(const char *const **names, const char *const **paths);

#define S_OK 0
#define E_NOTIMPL ((HRESULT)0x80004001u)
#define E_NOINTERFACE ((HRESULT)0x80004002u)
#define E_POINTER ((HRESULT)0x80004003u)
#define E_FAIL ((HRESULT)0x80004005u)
#define E_INVALIDARG ((HRESULT)0x80070057u)
#define E_OUTOFMEMORY ((HRESULT)0x8007000Eu)
#define E_NOT_SUFFICIENT_BUFFER ((HRESULT)0x8007007Au)

typedef struct {
    uint32_t d1;
    uint16_t d2, d3;
    uint8_t d4[8];
} dw_guid;

typedef struct {
    const void *vtbl;
    long ref;
} dw_obj;

typedef struct {
    float x, y;
} dw_point2f;
typedef struct {
    dw_point2f p1, p2, p3;
} dw_bezier;
typedef struct {
    int32_t left, top, right, bottom;
} dw_rect;
typedef struct {
    float m11, m12, m21, m22, dx, dy;
} dw_matrix;
typedef struct {
    uint16_t design_units_per_em;
    uint16_t ascent, descent;
    int16_t line_gap;
    uint16_t cap_height, x_height;
    int16_t underline_position;
    uint16_t underline_thickness;
    int16_t strikethrough_position;
    uint16_t strikethrough_thickness;
} dw_font_metrics;
typedef struct {
    int32_t left_side_bearing;
    uint32_t advance_width;
    int32_t right_side_bearing;
    int32_t top_side_bearing;
    uint32_t advance_height;
    int32_t bottom_side_bearing;
    int32_t vertical_origin_y;
} dw_glyph_metrics;
typedef struct {
    float advance_offset, ascender_offset;
} dw_glyph_offset;

/* ID2D1SimplifiedGeometrySink (IDWriteGeometrySink) */
typedef struct {
    HRESULT(WINAPI *QueryInterface)(void *, const dw_guid *, void **);
    ULONG(WINAPI *AddRef)(void *);
    ULONG(WINAPI *Release)(void *);
    void(WINAPI *SetFillMode)(void *, int);
    void(WINAPI *SetSegmentFlags)(void *, int);
    void(WINAPI *BeginFigure)(void *, dw_point2f, int);
    void(WINAPI *AddLines)(void *, const dw_point2f *, uint32_t);
    void(WINAPI *AddBeziers)(void *, const dw_bezier *, uint32_t);
    void(WINAPI *EndFigure)(void *, int);
    HRESULT(WINAPI *Close)(void *);
} dw_geo_vtbl;
typedef struct {
    const dw_geo_vtbl *vtbl;
} dw_geo_sink;

static const dw_guid IID_UNKNOWN = {0, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
static const dw_guid IID_FACTORY = {0xb859ee5a, 0xd838, 0x4b5b, {0xa2, 0xe8, 0x1a, 0xdc, 0x7d, 0x93, 0xdb, 0x48}};
static const dw_guid IID_FACTORY1 = {0x30572f99, 0xdac6, 0x41db, {0xa1, 0x6e, 0x04, 0x86, 0x30, 0x7e, 0x60, 0x6a}};
static const dw_guid IID_LOCALIZED = {0x08256209, 0x099a, 0x4b34, {0xb8, 0x6d, 0xc2, 0x2b, 0x11, 0x0e, 0x77, 0x71}};
static const dw_guid IID_COLLECTION = {0xa84cee02, 0x3eea, 0x4eee, {0xa8, 0x27, 0x87, 0xc1, 0xa0, 0x2a, 0x0f, 0xcc}};
static const dw_guid IID_FONTLIST = {0x1a0d8438, 0x1d97, 0x4ec1, {0xae, 0xf9, 0xa2, 0xfb, 0x86, 0xed, 0x6a, 0xcb}};
static const dw_guid IID_FONTFAMILY = {0xda20d8ef, 0x812a, 0x4c43, {0x98, 0x02, 0x62, 0xec, 0x4a, 0xbd, 0x7a, 0xdd}};
static const dw_guid IID_FONT = {0xacd16696, 0x8c14, 0x4f5d, {0x87, 0x7e, 0xfe, 0x3f, 0xc1, 0xd3, 0x27, 0x37}};
static const dw_guid IID_FONTFACE = {0x5f49804d, 0x7024, 0x4d43, {0xbf, 0xa9, 0xd2, 0x59, 0x84, 0xf5, 0x38, 0x49}};
static const dw_guid IID_FONTFILE = {0x739d886a, 0xcef5, 0x47dc, {0x87, 0x69, 0x1a, 0x8b, 0x41, 0xbe, 0xbb, 0xb0}};
static const dw_guid IID_FONTFILELOADER = {0x727cad4e, 0xd6af, 0x4c9e, {0x8a, 0x08, 0xd6, 0x95, 0xb1, 0x1c, 0xaa, 0x49}};
static const dw_guid IID_LOCALFONTLOADER = {0xb2d9f3ec, 0xc9fe, 0x4a11, {0xa2, 0xec, 0xd8, 0x62, 0x08, 0xf7, 0xc0, 0xa2}};
static const dw_guid IID_FONTFILESTREAM = {0x6d4865fe, 0x0ab8, 0x4d91, {0x8f, 0x62, 0x5d, 0xd6, 0xbe, 0x34, 0xa3, 0xe0}};
static const dw_guid IID_RENDERINGPARAMS = {0x2f0da53a, 0x2add, 0x47cd, {0x82, 0xee, 0xd9, 0xec, 0x34, 0x68, 0x8e, 0x75}};
static const dw_guid IID_TEXTFORMAT = {0x9c906818, 0x31d7, 0x4fd3, {0xa1, 0x51, 0x7c, 0x5f, 0x9b, 0x0d, 0x3d, 0x56}};
static const dw_guid IID_TEXTRACTLAYOUT = {0x53737037, 0x6d14, 0x4a6e, {0x9b, 0x5f, 0x21, 0x9a, 0x5a, 0x4c, 0x1a, 0x8a}};
static const dw_guid IID_GLYPHRUNANALYSIS = {0x7d97dbf7, 0xe085, 0x42d4, {0x81, 0xe3, 0x6a, 0x88, 0x3b, 0xde, 0xd1, 0x18}};
static const dw_guid IID_GDIINTEROP = {0x1edd9491, 0x9853, 0x4299, {0x89, 0x8f, 0x64, 0x32, 0x98, 0x3b, 0x6f, 0x3a}};

static const WCHAR SEGOE_UI[] = {'S','e','g','o','e',' ','U','I',0};
static const WCHAR EN_US[] = {'e','n','-','u','s',0};
extern const void *const aw_dw_file_vtbl[];
static int dw_trace_on;
static void dwtrace(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void dwtrace(const char *fmt, ...)
{
    if (!dw_trace_on)
        return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    aw_log("dwrite: %s", buf);
}

static int guid_eq(const dw_guid *a, const dw_guid *b) { return memcmp(a, b, sizeof *a) == 0; }

static ULONG obj_addref(dw_obj *o) { return (ULONG)__atomic_add_fetch(&o->ref, 1, __ATOMIC_RELAXED); }
static ULONG obj_release(dw_obj *o)
{
    long r = __atomic_sub_fetch(&o->ref, 1, __ATOMIC_ACQ_REL);
    if (r == 0) {
        free(o);
        return 0;
    }
    return (ULONG)r;
}

/* COM vtable helpers for interface objects implemented elsewhere (font loaders/streams/enumerators
 * supplied by the program to CreateCustomFontFileReference / CreateCustomFontCollection). */
static void *com_vtbl(void *p) { return p ? *(void *const *)p : NULL; }
static ULONG WINAPI com_addref(void *p)
{
    void *const *v = com_vtbl(p);
    return v ? ((ULONG(WINAPI *)(void *))v[1])(p) : 0;
}
static ULONG WINAPI com_release(void *p)
{
    void *const *v = com_vtbl(p);
    return v ? ((ULONG(WINAPI *)(void *))v[2])(p) : 0;
}

/* ---- UTF-16 helpers ---- */
static size_t u16_len(const WCHAR *s)
{
    size_t n = 0;
    if (s)
        while (s[n])
            n++;
    return n;
}
static WCHAR *u16_dup(const WCHAR *s)
{
    size_t n = u16_len(s);
    WCHAR *d = malloc((n + 1) * sizeof(WCHAR));
    if (!d)
        return NULL;
    memcpy(d, s, (n + 1) * sizeof(WCHAR));
    return d;
}
static int u16_casecmp(const WCHAR *a, const WCHAR *b)
{
    for (;; a++, b++) {
        WCHAR ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z')
            ca = (WCHAR)(ca + 32);
        if (cb >= 'A' && cb <= 'Z')
            cb = (WCHAR)(cb + 32);
        if (ca != cb)
            return ca < cb ? -1 : 1;
        if (!ca)
            return 0;
    }
}

/* ======================================================================== */
/* IDWriteLocalizedStrings                                                    */
/* ======================================================================== */
typedef struct {
    dw_obj o;
    int count;
    WCHAR **locales;
    WCHAR **strings;
} dw_loc;

static HRESULT WINAPI loc_qi(void *this_, const dw_guid *riid, void **out)
{
    if (!out)
        return E_POINTER;
    if (guid_eq(riid, &IID_UNKNOWN) || guid_eq(riid, &IID_LOCALIZED)) {
        *out = this_;
        obj_addref(this_);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI loc_addref(void *t) { return obj_addref(t); }
static ULONG WINAPI loc_release(void *t)
{
    dw_loc *l = t;
    if (__atomic_sub_fetch(&l->o.ref, 1, __ATOMIC_ACQ_REL) == 0) {
        for (int i = 0; i < l->count; i++) {
            free(l->locales[i]);
            free(l->strings[i]);
        }
        free(l->locales);
        free(l->strings);
        free(l);
        return 0;
    }
    return (ULONG)l->o.ref;
}
static uint32_t WINAPI loc_count(void *t) { return (uint32_t)((dw_loc *)t)->count; }
static HRESULT WINAPI loc_find(void *t, const WCHAR *locale, uint32_t *index, BOOL *exists)
{
    dw_loc *l = t;
    if (!index || !exists)
        return E_POINTER;
    *index = 0;
    *exists = FALSE;
    if (!locale || !*locale) {
        /* the user default locale (any region => en-us entry here) */
        if (l->count) {
            *exists = TRUE;
            return S_OK;
        }
        return S_OK;
    }
    for (int i = 0; i < l->count; i++)
        if (!u16_casecmp(l->locales[i], locale)) {
            *index = (uint32_t)i;
            *exists = TRUE;
            break;
        }
    return S_OK;
}
static HRESULT WINAPI loc_loc_len(void *t, uint32_t idx, uint32_t *len)
{
    dw_loc *l = t;
    if (!len)
        return E_POINTER;
    if (idx >= (uint32_t)l->count)
        return E_INVALIDARG;
    *len = (uint32_t)u16_len(l->locales[idx]);
    return S_OK;
}
static HRESULT WINAPI loc_loc(void *t, uint32_t idx, WCHAR *buf, uint32_t size)
{
    dw_loc *l = t;
    if (idx >= (uint32_t)l->count)
        return E_INVALIDARG;
    size_t n = u16_len(l->locales[idx]);
    if (!buf || size < n + 1)
        return E_NOT_SUFFICIENT_BUFFER;
    memcpy(buf, l->locales[idx], (n + 1) * sizeof(WCHAR));
    return S_OK;
}
static HRESULT WINAPI loc_str_len(void *t, uint32_t idx, uint32_t *len)
{
    dw_loc *l = t;
    if (!len)
        return E_POINTER;
    if (idx >= (uint32_t)l->count)
        return E_INVALIDARG;
    *len = (uint32_t)u16_len(l->strings[idx]);
    return S_OK;
}
static HRESULT WINAPI loc_str(void *t, uint32_t idx, WCHAR *buf, uint32_t size)
{
    dw_loc *l = t;
    if (idx >= (uint32_t)l->count)
        return E_INVALIDARG;
    size_t n = u16_len(l->strings[idx]);
    if (!buf || size < n + 1)
        return E_NOT_SUFFICIENT_BUFFER;
    memcpy(buf, l->strings[idx], (n + 1) * sizeof(WCHAR));
    return S_OK;
}

static const void *const loc_vtbl[] = {loc_qi, loc_addref, loc_release, loc_count, loc_find,
                                       loc_loc_len, loc_loc, loc_str_len, loc_str};

/* localized strings with one "en-us" entry (UTF-8 text; NULL is empty) */
static dw_loc *loc_new(const char *utf8)
{
    dw_loc *l = calloc(1, sizeof *l);
    if (!l)
        return NULL;
    l->o.vtbl = loc_vtbl;
    l->o.ref = 1;
    l->count = 1;
    l->locales = calloc(1, sizeof *l->locales);
    l->strings = calloc(1, sizeof *l->strings);
    if (!l->locales || !l->strings) {
        free(l->locales);
        free(l->strings);
        free(l);
        return NULL;
    }
    l->locales[0] = aw_u2w("en-us", -1);
    l->strings[0] = aw_u2w(utf8 ? utf8 : "", -1);
    if (!l->locales[0] || !l->strings[0]) {
        free(l->locales[0]);
        free(l->strings[0]);
        free(l->locales);
        free(l->strings);
        free(l);
        return NULL;
    }
    return l;
}

/* ======================================================================== */
/* Font table (the installed faces, grouped into families)                  */
/* ======================================================================== */
typedef struct {
    char *family, *style, *path_win, *path_unix;
    int weight, stretch, italic, fixed;
    int upem, ascent, descent;
    aw_ft_face *ft;
    int ft_tried;
    int ft_owned; /* a memory face (aw_ft_open_memory) freed with the collection */
    void *file_loader; /* custom font file loader (IDWriteFontFileLoader*) for custom faces */
    uint8_t *file_key;
    uint32_t file_key_size;
} dw_face_desc;
typedef struct {
    char *name;
    int *faces;
    int n, cap;
} dw_family_desc;

typedef struct dw_collection {
    dw_obj o;
    int custom;
    dw_face_desc *faces;
    int nfaces;
    dw_family_desc *families;
    int nfamilies;
} dw_collection;

static dw_face_desc *g_faces;
static int g_nfaces;
static dw_family_desc *g_families;
static int g_nfamilies;
static dw_collection g_system_collection = {{NULL, 1}, 0, NULL, 0, NULL, 0};
static pthread_once_t g_fonts_once = PTHREAD_ONCE_INIT;
static char g_empty[] = "";

static dw_face_desc *coll_faces(dw_collection *c) { return c && c->custom ? c->faces : g_faces; }
static int coll_nfaces(dw_collection *c) { return c && c->custom ? c->nfaces : g_nfaces; }
static dw_family_desc *coll_families(dw_collection *c) { return c && c->custom ? c->families : g_families; }
static int coll_nfamilies(dw_collection *c) { return c && c->custom ? c->nfamilies : g_nfamilies; }
static dw_face_desc *coll_face(dw_collection *c, int idx)
{
    dw_face_desc *fs = coll_faces(c);
    int n = coll_nfaces(c);
    return fs && idx >= 0 && idx < n ? &fs[idx] : NULL;
}
static dw_family_desc *coll_family(dw_collection *c, int idx)
{
    dw_family_desc *fs = coll_families(c);
    int n = coll_nfamilies(c);
    return fs && idx >= 0 && idx < n ? &fs[idx] : NULL;
}

static int is_condensed_name(const char *s)
{
    return s && (strcasestr(s, "condensed") || strcasestr(s, "compressed") || strcasestr(s, "narrow"));
}
static int stretch_of(const char *family, const char *style)
{
    if (strcasestr(style ? style : "", "semicondensed"))
        return 4;
    if (is_condensed_name(style))
        return 3;
    if (is_condensed_name(family))
        return 3;
    if (style && strcasestr(style, "expanded"))
        return 7;
    return 5;
}
static void build_font_table(void)
{
    g_system_collection.o.ref = 1;
    g_system_collection.custom = 0;
    const char *const *names = NULL, *const *paths = NULL;
    int n = aw_font_list(&names, &paths);
    const aw_font_face *faces = NULL;
    int nf = aw_font_faces(&faces);
    if (nf < n)
        n = nf;
    if (n <= 0)
        return;
    g_faces = calloc((size_t)n, sizeof *g_faces);
    if (!g_faces)
        return;
    g_families = calloc((size_t)n, sizeof *g_families);
    if (!g_families) {
        free(g_faces);
        g_faces = NULL;
        return;
    }
    for (int i = 0; i < n; i++) {
        const aw_font_face *f = &faces[i];
        dw_face_desc *d = &g_faces[g_nfaces];
        d->family = strdup(f->family ? f->family : "Unknown");
        d->style = strdup(f->style && *f->style ? f->style : "Regular");
        d->path_win = strdup(paths ? (paths[i] ? paths[i] : "") : "");
        d->path_unix = aw_unix_path(d->path_win ? d->path_win : "");
        d->weight = f->weight > 0 ? f->weight : 400;
        d->italic = f->italic ? 1 : 0;
        d->fixed = f->fixed;
        d->stretch = stretch_of(d->family, d->style);
        d->upem = f->upem;
        d->ascent = f->ascent;
        d->descent = f->descent;
        int fi = -1;
        for (int k = 0; k < g_nfamilies; k++)
            if (!strcasecmp(g_families[k].name, d->family)) {
                fi = k;
                break;
            }
        if (fi < 0) {
            fi = g_nfamilies++;
            g_families[fi].name = strdup(d->family);
        }
        dw_family_desc *fam = &g_families[fi];
        if (fam->n == fam->cap) {
            fam->cap = fam->cap ? fam->cap * 2 : 8;
            fam->faces = realloc(fam->faces, (size_t)fam->cap * sizeof *fam->faces);
        }
        fam->faces[fam->n++] = g_nfaces++;
    }
}
static void ensure_fonts(void) { pthread_once(&g_fonts_once, build_font_table); }

static void norm_family(const char *s, char *out, size_t cap)
{
    size_t k = 0;
    for (; s && *s && k + 1 < cap; s++) {
        unsigned char c = (unsigned char)*s;
        if (c >= 'A' && c <= 'Z')
            c = (unsigned char)(c + 32);
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
            out[k++] = (char)c;
    }
    out[k] = 0;
}

static int family_index_norm(const char *norm)
{
    for (int i = 0; i < g_nfamilies; i++) {
        char fn[128];
        norm_family(g_families[i].name, fn, sizeof fn);
        if (!strcmp(fn, norm))
            return i;
    }
    return -1;
}

/* the installed families that stand in for the Windows faces programs ask for by name */
static int family_find_utf8(const char *name)
{
    if (!name || !*name)
        return -1;
    char norm[128];
    norm_family(name, norm, sizeof norm);
    int i = family_index_norm(norm);
    if (i >= 0)
        return i;
    static const struct {
        const char *name;
        const char *host[4];
    } aliases[] = {
        {"segoeui", {"notosans", "dejavusans", "liberationsans", NULL}},
        {"segoeuisemibold", {"notosans", "dejavusans", "liberationsans", NULL}},
        {"segoeuibold", {"notosans", "dejavusans", "liberationsans", NULL}},
        {"segoeuiitalic", {"notosans", "dejavusans", "liberationsans", NULL}},
        {"segoeuibolditalic", {"notosans", "dejavusans", "liberationsans", NULL}},
        {"segoeuilight", {"notosans", "dejavusans", "liberationsans", NULL}},
        {"segoeuisemilight", {"notosans", "dejavusans", "liberationsans", NULL}},
        {"talic", {NULL}},
        {"arial", {"liberationsans", "notosans", "dejavusans", NULL}},
        {"helvetica", {"liberationsans", "notosans", "dejavusans", NULL}},
        {"tahoma", {"liberationsans", "notosans", "dejavusans", NULL}},
        {"msshelldlg", {"liberationsans", "notosans", "dejavusans", NULL}},
        {"msshelldlg2", {"liberationsans", "notosans", "dejavusans", NULL}},
        {"microsoftsansserif", {"liberationsans", "notosans", "dejavusans", NULL}},
        {"verdana", {"dejavusans", "notosans", "liberationsans", NULL}},
        {"calibri", {"notosans", "dejavusans", "liberationsans", NULL}},
        {"system", {"liberationsans", "notosans", "dejavusans", NULL}},
        {"couriernew", {"dejavusansmono", "liberationmono", "notosansmono", NULL}},
        {"consolas", {"dejavusansmono", "liberationmono", "notosansmono", NULL}},
        {"lucidaconsole", {"dejavusansmono", "liberationmono", "notosansmono", NULL}},
        {"fixed", {"dejavusansmono", "liberationmono", NULL}},
        {"timesnewroman", {"liberationserif", "dejavuserif", "notoserif", NULL}},
        {"georgia", {"liberationserif", "dejavuserif", "notoserif", NULL}},
        {"cambria", {"liberationserif", "dejavuserif", "notoserif", NULL}},
    };
    for (size_t k = 0; k < sizeof aliases / sizeof *aliases; k++)
        if (!strcmp(aliases[k].name, norm)) {
            for (int h = 0; aliases[k].host[h]; h++) {
                int j = family_index_norm(aliases[k].host[h]);
                if (j >= 0)
                    return j;
            }
            break;
        }
    return -1;
}

static aw_ft_face *desc_ft(dw_face_desc *d)
{
    if (!d)
        return NULL;
    if (!d->ft_tried) {
        d->ft_tried = 1;
        if (d->path_unix && *d->path_unix)
            d->ft = aw_ft_open(d->path_unix);
    }
    return d->ft;
}

/* ======================================================================== */
/* IDWriteFontFace                                                            */
/* ======================================================================== */
typedef struct {
    dw_obj o;
    dw_collection *coll;
    int face_idx; /* index in coll's faces, or -1 for a face made from a single file */
    char *path_unix;
    aw_ft_face *ft;
    int ft_owned;
    uint32_t face_file_index;
    int simulations;
    int weight, stretch, italic;
    char *family, *style;
    void *file_loader;
    uint8_t *file_key;
    uint32_t file_key_size;
} dw_face;

static dw_face_desc *face_desc(dw_face *f)
{
    return f ? coll_face(f->coll, f->face_idx) : NULL;
}
static aw_ft_face *face_ft(dw_face *f)
{
    dw_face_desc *d = face_desc(f);
    return d ? desc_ft(d) : (f ? f->ft : NULL);
}

static void face_fill_metrics(dw_face *f, dw_font_metrics *m)
{
    memset(m, 0, sizeof *m);
    aw_ft_info info;
    dw_face_desc *d = face_desc(f);
    aw_ft_face *ft = d ? desc_ft(d) : f->ft;
    if (d)
        f->ft = ft;
    if (ft && aw_ft_info_get(ft, &info)) {
        m->design_units_per_em = (uint16_t)info.upem;
        m->ascent = (uint16_t)info.ascent;
        m->descent = (uint16_t)info.descent;
        m->line_gap = (int16_t)info.line_gap;
        m->cap_height = (uint16_t)info.cap_height;
        m->x_height = (uint16_t)info.x_height;
        m->underline_position = (int16_t)info.underline_pos;
        m->underline_thickness = (uint16_t)info.underline_thickness;
        m->strikethrough_position = (int16_t)info.strike_pos;
        m->strikethrough_thickness = (uint16_t)info.strike_thickness;
        return;
    }
    int upem = d && d->upem ? d->upem : 2048;
    int asc = d && d->ascent ? d->ascent : upem;
    int desc = d && d->descent ? d->descent : upem / 4;
    m->design_units_per_em = (uint16_t)upem;
    m->ascent = (uint16_t)asc;
    m->descent = (uint16_t)desc;
    m->line_gap = 0;
    m->cap_height = (uint16_t)(asc * 7 / 10);
    m->x_height = (uint16_t)(asc * 5 / 10);
    m->underline_position = (int16_t)(-(int)upem / 10);
    m->underline_thickness = (uint16_t)(upem / 20 ? upem / 20 : 1);
    m->strikethrough_position = (int16_t)(asc / 3);
    m->strikethrough_thickness = (uint16_t)(upem / 20 ? upem / 20 : 1);
}

static HRESULT WINAPI face_qi(void *this_, const dw_guid *riid, void **out);
static ULONG WINAPI face_addref(void *t) { return obj_addref(t); }
static ULONG WINAPI face_release(void *t)
{
    dw_face *f = t;
    if (__atomic_sub_fetch(&f->o.ref, 1, __ATOMIC_ACQ_REL) == 0) {
        if (f->coll)
            obj_release((dw_obj *)f->coll);
        if (f->ft && f->ft_owned)
            aw_ft_close(f->ft);
        free(f->path_unix);
        free(f->family);
        free(f->style);
        if (f->file_loader)
            com_release(f->file_loader);
        free(f->file_key);
        free(f);
        return 0;
    }
    return (ULONG)f->o.ref;
}
static int WINAPI face_type(void *t) { (void)t; return 1; /* DWRITE_FONT_FACE_TYPE_TRUETYPE */ }
static uint32_t WINAPI face_index(void *t) { return ((dw_face *)t)->face_file_index; }
static int WINAPI face_sims(void *t) { return ((dw_face *)t)->simulations; }
static BOOL WINAPI face_symbol(void *t) { (void)t; return FALSE; }
static void WINAPI face_metrics(void *t, dw_font_metrics *m)
{
    if (m)
        face_fill_metrics(t, m);
}
static uint16_t WINAPI face_glyph_count(void *t)
{
    dw_face *f = t;
    aw_ft_face *ft = face_ft(f);
    aw_ft_info info;
    if (ft && aw_ft_info_get(ft, &info))
        return (uint16_t)(info.nglyphs > 65535 ? 65535 : info.nglyphs);
    return 0;
}
static HRESULT WINAPI face_design_metrics(void *t, const uint16_t *gids, uint32_t count, dw_glyph_metrics *out,
                                          BOOL sideways)
{
    dw_face *f = t;
    aw_ft_face *ft = face_ft(f);
    if (!out && count)
        return E_POINTER;
    dw_font_metrics fm;
    face_fill_metrics(f, &fm);
    int upem = fm.design_units_per_em ? fm.design_units_per_em : 2048;
    for (uint32_t i = 0; i < count; i++) {
        dw_glyph_metrics *gm = &out[i];
        memset(gm, 0, sizeof *gm);
        uint32_t gid = gids ? gids[i] : 0;
        if (!ft) {
            gm->advance_width = (uint32_t)upem / 2;
            gm->advance_height = (uint32_t)upem;
            gm->vertical_origin_y = fm.ascent;
            continue;
        }
        int lsb = aw_ft_lsb_units(ft, gid);
        uint32_t adv = aw_ft_advance_units(ft, gid);
        int box[4];
        int has = aw_ft_bbox_units(ft, gid, box);
        int width = has ? box[2] - box[0] : 0;
        gm->left_side_bearing = lsb;
        gm->advance_width = adv;
        gm->right_side_bearing = has ? (int)adv - lsb - width : (int)adv - lsb;
        gm->top_side_bearing = has ? (int)fm.ascent - box[3] : 0;
        gm->advance_height = upem;
        gm->vertical_origin_y = fm.ascent;
        gm->bottom_side_bearing = has ? box[1] + (int)fm.descent : 0;
        if (sideways) {
            int32_t t = gm->left_side_bearing;
            gm->left_side_bearing = gm->top_side_bearing;
            gm->top_side_bearing = t;
        }
    }
    return S_OK;
}
static HRESULT WINAPI face_glyph_indices(void *t, const uint32_t *cps, uint32_t count, uint16_t *gids)
{
    dw_face *f = t;
    aw_ft_face *ft = face_ft(f);
    if (!gids && count)
        return E_POINTER;
    for (uint32_t i = 0; i < count; i++)
        gids[i] = (uint16_t)(ft && cps ? aw_ft_gid(ft, cps[i]) : 0);
    return S_OK;
}
static HRESULT WINAPI face_table(void *t, uint32_t tag, const void **data, uint32_t *size, void **context,
                                 BOOL *exists)
{
    dw_face *f = t;
    aw_ft_face *ft = face_ft(f);
    if (data)
        *data = NULL;
    if (size)
        *size = 0;
    if (context)
        *context = NULL;
    if (exists)
        *exists = FALSE;
    const uint8_t *p = NULL;
    uint32_t n = 0;
    if (ft && aw_ft_table(ft, tag, &p, &n)) {
        if (data)
            *data = p;
        if (size)
            *size = n;
        if (context)
            *context = (void *)p;
        if (exists)
            *exists = TRUE;
    }
    return S_OK;
}
static void WINAPI face_release_table(void *t, void *ctx)
{
    (void)t;
    (void)ctx;
}

/* geometry emission from the font-unit contours of aw_ft_glyph_path */
typedef struct {
    dw_geo_sink *sink;
    double scale;
    double pen_x, pen_y;
    double cur_x, cur_y;
    int open;
} face_path_ctx;

static void emit_begin(void *ctx_, double x, double y)
{
    face_path_ctx *c = ctx_;
    dw_point2f p = {(float)(c->pen_x + x * c->scale), (float)(c->pen_y - y * c->scale)};
    c->cur_x = p.x;
    c->cur_y = p.y;
    c->open = 1;
    c->sink->vtbl->BeginFigure(c->sink, p, 0 /* D2D1_FIGURE_BEGIN_FILLED */);
}
static void emit_line(void *ctx_, double x, double y)
{
    face_path_ctx *c = ctx_;
    dw_point2f p = {(float)(c->pen_x + x * c->scale), (float)(c->pen_y - y * c->scale)};
    c->cur_x = p.x;
    c->cur_y = p.y;
    c->sink->vtbl->AddLines(c->sink, &p, 1);
}
static void emit_quad(void *ctx_, double cx, double cy, double x, double y)
{
    face_path_ctx *c = ctx_;
    dw_point2f ctrl = {(float)(c->pen_x + cx * c->scale), (float)(c->pen_y - cy * c->scale)};
    dw_point2f end = {(float)(c->pen_x + x * c->scale), (float)(c->pen_y - y * c->scale)};
    dw_point2f p0 = {(float)c->cur_x, (float)c->cur_y};
    dw_bezier b;
    b.p1.x = (float)(p0.x + (ctrl.x - p0.x) * 2.0 / 3.0);
    b.p1.y = (float)(p0.y + (ctrl.y - p0.y) * 2.0 / 3.0);
    b.p2.x = (float)(end.x + (ctrl.x - end.x) * 2.0 / 3.0);
    b.p2.y = (float)(end.y + (ctrl.y - end.y) * 2.0 / 3.0);
    b.p3 = end;
    c->cur_x = end.x;
    c->cur_y = end.y;
    c->sink->vtbl->AddBeziers(c->sink, &b, 1);
}
static void emit_end(void *ctx_)
{
    face_path_ctx *c = ctx_;
    if (c->open) {
        c->sink->vtbl->EndFigure(c->sink, 1 /* D2D1_FIGURE_END_CLOSED */);
        c->open = 0;
    }
}

static HRESULT WINAPI face_glyph_outline(void *t, float em_size, const uint16_t *gids, const float *advances,
                                         const dw_glyph_offset *offsets, uint32_t count, BOOL sideways, BOOL rtl,
                                         dw_geo_sink *sink)
{
    (void)sideways;
    (void)rtl;
    dw_face *f = t;
    if (!sink || (!gids && count))
        return E_POINTER;
    aw_ft_face *ft = face_ft(f);
    dw_font_metrics fm;
    face_fill_metrics(f, &fm);
    int upem = fm.design_units_per_em ? fm.design_units_per_em : 2048;
    double scale = (double)em_size / (double)upem;
    double pen_x = 0, pen_y = 0;
    for (uint32_t i = 0; i < count; i++) {
        uint16_t gid = gids[i];
        double adv = 0;
        if (advances)
            adv = advances[i];
        else if (ft)
            adv = (double)aw_ft_advance_units(ft, gid) * scale;
        double ox = offsets ? offsets[i].advance_offset : 0;
        double oy = offsets ? offsets[i].ascender_offset : 0;
        face_path_ctx ctx = {sink, scale, pen_x + ox, pen_y + oy, 0, 0, 0};
        aw_ft_path_sink ps = {&ctx, emit_begin, emit_line, emit_quad, emit_end};
        if (ft)
            aw_ft_glyph_path(ft, gid, &ps);
        pen_x += adv;
    }
    sink->vtbl->Close(sink);
    return S_OK;
}
static HRESULT WINAPI face_rec_mode(void *t, float em_size, float ppd, int measuring, void *params, int *mode)
{
    (void)t;
    (void)ppd;
    (void)params;
    if (!mode)
        return E_POINTER;
    /* Natural symmetric is what DirectWrite picks for typical sizes on a modern display; aliased
     * modes would need ClearType subpixel data, which the glyph outline path does not supply. */
    if (measuring == 1 && em_size < 16.0f)
        *mode = 2; /* DWRITE_RENDERING_MODE_GDI_CLASSIC */
    else
        *mode = 5; /* DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC */
    return S_OK;
}
static HRESULT WINAPI face_gdi_metrics(void *t, float em_size, float ppd, const dw_matrix *transform,
                                       dw_font_metrics *out)
{
    (void)transform;
    if (!out)
        return E_POINTER;
    dw_font_metrics m;
    face_fill_metrics(t, &m);
    if (em_size <= 0)
        return S_OK;
    (void)ppd;
    dw_font_metrics *dst = (dw_font_metrics *)out;
    *dst = m;
    return S_OK;
}
static HRESULT WINAPI face_gdi_glyph_metrics(void *t, float em_size, float ppd, const dw_matrix *transform,
                                             BOOL natural, const uint16_t *gids, uint32_t count,
                                             dw_glyph_metrics *out, BOOL sideways)
{
    (void)em_size;
    (void)ppd;
    (void)transform;
    (void)natural;
    return face_design_metrics(t, gids, count, out, sideways);
}

typedef struct {
    dw_obj o;
    char *path_unix;
    WCHAR *path_win;
    int face_index;
    void *loader;      /* IDWriteFontFileLoader* of a custom font file (owned) */
    uint8_t *key;      /* its reference key */
    uint32_t key_size;
} dw_file;
static HRESULT WINAPI file_qi(void *t, const dw_guid *riid, void **out);

static HRESULT WINAPI face_get_files(void *t, uint32_t *number, void **files)
{
    dw_face *f = t;
    if (!number)
        return E_POINTER;
    if (!files) {
        *number = 1;
        return S_OK;
    }
    if (*number < 1) {
        *number = 1;
        return E_NOT_SUFFICIENT_BUFFER;
    }
    dw_file *file = calloc(1, sizeof *file);
    if (!file)
        return E_OUTOFMEMORY;
    file->o.vtbl = aw_dw_file_vtbl;
    file->o.ref = 1;
    dw_face_desc *d = face_desc(f);
    const void *loader = d ? d->file_loader : f->file_loader;
    const uint8_t *key = d ? d->file_key : f->file_key;
    uint32_t key_size = d ? d->file_key_size : f->file_key_size;
    if (loader && key) {
        file->loader = (void *)loader;
        com_addref(file->loader);
        file->key = malloc(key_size ? key_size : 1);
        if (!file->key) {
            com_release(file->loader);
            free(file);
            return E_OUTOFMEMORY;
        }
        if (key_size)
            memcpy(file->key, key, key_size);
        file->key_size = key_size;
    } else {
        const char *path = d ? d->path_unix : f->path_unix;
        file->path_unix = strdup(path ? path : "");
        file->path_win = aw_u2w(path ? path : "", -1);
    }
    file->face_index = f->face_file_index;
    files[0] = file;
    *number = 1;
    return S_OK;
}

static const void *const face_vtbl[] = {
    face_qi, face_addref, face_release, face_type, face_get_files, face_index, face_sims,
    face_symbol, face_metrics, face_glyph_count, face_design_metrics, face_glyph_indices,
    face_table, face_release_table, face_glyph_outline, face_rec_mode, face_gdi_metrics,
    face_gdi_glyph_metrics,
};

static HRESULT WINAPI face_qi(void *this_, const dw_guid *riid, void **out)
{
    if (!out)
        return E_POINTER;
    if (guid_eq(riid, &IID_UNKNOWN) || guid_eq(riid, &IID_FONTFACE)) {
        *out = this_;
        obj_addref(this_);
        return S_OK;
    }
    dwtrace("fontface QI unsupported\n");
    *out = NULL;
    return E_NOINTERFACE;
}

static dw_face *face_new(dw_collection *coll, int face_idx)
{
    if (!coll)
        coll = &g_system_collection;
    dw_face *f = calloc(1, sizeof *f);
    if (!f)
        return NULL;
    f->o.vtbl = face_vtbl;
    f->o.ref = 1;
    f->coll = coll;
    obj_addref((dw_obj *)coll);
    f->face_idx = face_idx;
    if (face_idx >= 0) {
        dw_face_desc *d = coll_face(coll, face_idx);
        if (d) {
            f->weight = d->weight;
            f->stretch = d->stretch;
            f->italic = d->italic;
            f->family = strdup(d->family ? d->family : "");
            f->style = strdup(d->style ? d->style : "");
        }
    }
    return f;
}

/* ======================================================================== */
/* IDWriteFontFile / loader / stream                                          */
/* ======================================================================== */
typedef struct {
    dw_obj o;
    const uint8_t *data;
    size_t len;
    uint64_t last_write;
} dw_stream;

static HRESULT WINAPI stream_qi(void *this_, const dw_guid *riid, void **out)
{
    if (!out)
        return E_POINTER;
    if (guid_eq(riid, &IID_UNKNOWN) || guid_eq(riid, &IID_FONTFILESTREAM)) {
        *out = this_;
        obj_addref(this_);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI stream_addref(void *t) { return obj_addref(t); }
static ULONG WINAPI stream_release(void *t)
{
    dw_stream *s = t;
    if (__atomic_sub_fetch(&s->o.ref, 1, __ATOMIC_ACQ_REL) == 0) {
        free((void *)s->data);
        free(s);
        return 0;
    }
    return (ULONG)s->o.ref;
}
static HRESULT WINAPI stream_read(void *t, const void **frag, uint64_t off, uint64_t size, void **ctx)
{
    dw_stream *s = t;
    if (!frag || !ctx)
        return E_POINTER;
    if (off > s->len || size > s->len - off)
        return E_FAIL;
    *frag = s->data + off;
    *ctx = NULL;
    return S_OK;
}
static void WINAPI stream_rel(void *t, void *ctx)
{
    (void)t;
    (void)ctx;
}
static HRESULT WINAPI stream_size(void *t, uint64_t *size)
{
    if (!size)
        return E_POINTER;
    *size = ((dw_stream *)t)->len;
    return S_OK;
}
static HRESULT WINAPI stream_mtime(void *t, uint64_t *mt)
{
    if (!mt)
        return E_POINTER;
    *mt = ((dw_stream *)t)->last_write;
    return S_OK;
}
static const void *const stream_vtbl[] = {stream_qi, stream_addref, stream_release, stream_read,
                                          stream_rel, stream_size, stream_mtime};

typedef struct {
    dw_obj o;
    char *path_unix;
    int is_local;
} dw_loader;

static HRESULT WINAPI loader_qi(void *this_, const dw_guid *riid, void **out)
{
    if (!out)
        return E_POINTER;
    if (guid_eq(riid, &IID_UNKNOWN) || guid_eq(riid, &IID_FONTFILELOADER) ||
        (((dw_loader *)this_)->is_local && guid_eq(riid, &IID_LOCALFONTLOADER))) {
        *out = this_;
        obj_addref(this_);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI loader_addref(void *t) { return obj_addref(t); }
static ULONG WINAPI loader_release(void *t) { return obj_release(t); }
static HRESULT WINAPI loader_stream(void *t, const void *key, uint32_t key_size, void **out)
{
    (void)t;
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (!key || key_size < sizeof(WCHAR))
        return E_INVALIDARG;
    const WCHAR *w = key;
    size_t n = key_size / sizeof(WCHAR);
    if (w[n - 1] != 0)
        return E_INVALIDARG;
    char *w2 = aw_w2u(w, -1);
    if (!w2)
        return E_OUTOFMEMORY;
    char *u = aw_unix_path(w2);
    free(w2);
    if (!u)
        return E_OUTOFMEMORY;
    FILE *fp = fopen(u, "rb");
    if (!fp) {
        free(u);
        return E_FAIL;
    }
    fseek(fp, 0, SEEK_END);
    long len = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (len < 0) {
        fclose(fp);
        free(u);
        return E_FAIL;
    }
    uint8_t *data = malloc((size_t)len ? (size_t)len : 1);
    if (!data || (len > 0 && fread(data, 1, (size_t)len, fp) != (size_t)len)) {
        free(data);
        fclose(fp);
        free(u);
        return E_OUTOFMEMORY;
    }
    fclose(fp);
    free(u);
    dw_stream *s = calloc(1, sizeof *s);
    if (!s) {
        free(data);
        return E_OUTOFMEMORY;
    }
    s->o.vtbl = stream_vtbl;
    s->o.ref = 1;
    s->data = data;
    s->len = (size_t)len;
    *out = s;
    return S_OK;
}
/* IDWriteLocalFontFileLoader: the key of a local font file is its Windows path (UTF-16, NUL ended) */
static HRESULT WINAPI loader_key_width(const void *key, uint32_t key_size, const WCHAR **out, uint32_t *width)
{
    if (!out || !width)
        return E_POINTER;
    if (!key || key_size < sizeof(WCHAR))
        return E_INVALIDARG;
    const WCHAR *w = key;
    size_t n = key_size / sizeof(WCHAR);
    if (w[n - 1] != 0)
        return E_INVALIDARG;
    *out = w;
    *width = (uint32_t)u16_len(w);
    return S_OK;
}
static HRESULT WINAPI loader_path_len(void *t, const void *key, uint32_t key_size, uint32_t *length)
{
    (void)t;
    const WCHAR *w;
    uint32_t width;
    HRESULT hr = loader_key_width(key, key_size, &w, &width);
    if (hr < 0)
        return hr;
    if (!length)
        return E_POINTER;
    *length = width;
    return S_OK;
}
static HRESULT WINAPI loader_path(void *t, const void *key, uint32_t key_size, WCHAR *path, uint32_t length)
{
    (void)t;
    const WCHAR *w;
    uint32_t width;
    HRESULT hr = loader_key_width(key, key_size, &w, &width);
    if (hr < 0)
        return hr;
    if (!path)
        return E_POINTER;
    if (length < width + 1)
        return E_NOT_SUFFICIENT_BUFFER;
    memcpy(path, w, ((size_t)width + 1) * sizeof(WCHAR));
    return S_OK;
}
static HRESULT WINAPI loader_mtime(void *t, const void *key, uint32_t key_size, void *writetime)
{
    (void)t;
    const WCHAR *w;
    uint32_t width;
    HRESULT hr = loader_key_width(key, key_size, &w, &width);
    if (hr < 0 || !writetime)
        return hr < 0 ? hr : E_POINTER;
    char *w2 = aw_w2u(w, -1);
    char *u = w2 ? aw_unix_path(w2) : NULL;
    free(w2);
    if (!u)
        return E_OUTOFMEMORY;
    struct stat st;
    int ok = stat(u, &st) == 0;
    free(u);
    if (!ok)
        return E_FAIL;
    uint64_t ft = ((uint64_t)st.st_mtime + 11644473600ull) * 10000000ull;
    memcpy(writetime, &ft, sizeof ft);
    return S_OK;
}
static const void *const loader_vtbl[] = {loader_qi, loader_addref, loader_release, loader_stream,
                                          loader_path_len, loader_path, loader_mtime};
static dw_loader g_local_loader = {{loader_vtbl, 1}, NULL, 1};

/* ---- calls into a program-supplied IDWriteFontFileLoader / IDWriteFontFileStream ---- */
typedef HRESULT(WINAPI *dw_cfs_fn)(void *, const void *, uint32_t, void **);
typedef HRESULT(WINAPI *dw_rff_fn)(void *, const void **, uint64_t, uint64_t, void **);
typedef void(WINAPI *dw_relf_fn)(void *, void *);
typedef HRESULT(WINAPI *dw_gsize_fn)(void *, uint64_t *);
static HRESULT loader_create_stream(void *loader, const void *key, uint32_t key_size, void **out)
{
    void *const *v = com_vtbl(loader);
    if (!v || !out)
        return E_POINTER;
    *out = NULL;
    return ((dw_cfs_fn)v[3])(loader, key, key_size, out);
}
static uint8_t *font_file_bytes(void *loader, const void *key, uint32_t key_size, size_t *out_len)
{
    *out_len = 0;
    void *stream = NULL;
    if (loader_create_stream(loader, key, key_size, &stream) != S_OK || !stream)
        return NULL;
    void *const *sv = com_vtbl(stream);
    uint64_t size = 0;
    if (!sv || ((dw_gsize_fn)sv[5])(stream, &size) != S_OK || size == 0 || size > 64u * 1024 * 1024) {
        com_release(stream);
        return NULL;
    }
    uint8_t *data = malloc((size_t)size);
    if (!data) {
        com_release(stream);
        return NULL;
    }
    uint64_t off = 0;
    while (off < size) {
        uint64_t chunk = size - off;
        if (chunk > (1u << 20))
            chunk = 1u << 20;
        const void *frag = NULL;
        void *ctx = NULL;
        if (((dw_rff_fn)sv[3])(stream, &frag, off, chunk, &ctx) != S_OK || !frag) {
            free(data);
            com_release(stream);
            return NULL;
        }
        memcpy(data + off, frag, (size_t)chunk);
        if (sv[4])
            ((dw_relf_fn)sv[4])(stream, ctx);
        off += chunk;
    }
    com_release(stream);
    *out_len = (size_t)size;
    return data;
}

static HRESULT WINAPI file_qi(void *this_, const dw_guid *riid, void **out)
{
    if (!out)
        return E_POINTER;
    if (guid_eq(riid, &IID_UNKNOWN) || guid_eq(riid, &IID_FONTFILE)) {
        *out = this_;
        obj_addref(this_);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI file_addref(void *t) { return obj_addref(t); }
static ULONG WINAPI file_release(void *t)
{
    dw_file *f = t;
    if (__atomic_sub_fetch(&f->o.ref, 1, __ATOMIC_ACQ_REL) == 0) {
        free(f->path_unix);
        free(f->path_win);
        if (f->loader)
            com_release(f->loader);
        free(f->key);
        free(f);
        return 0;
    }
    return (ULONG)f->o.ref;
}
static HRESULT WINAPI file_key(void *t, const void **key, uint32_t *size)
{
    dw_file *f = t;
    if (!key || !size)
        return E_POINTER;
    if (f->loader) {
        *key = f->key;
        *size = f->key_size;
        return S_OK;
    }
    *key = f->path_win;
    *size = (uint32_t)((u16_len(f->path_win) + 1) * sizeof(WCHAR));
    return S_OK;
}
static HRESULT WINAPI file_loader(void *t, void **out)
{
    dw_file *f = t;
    if (!out)
        return E_POINTER;
    if (f->loader) {
        com_addref(f->loader);
        *out = f->loader;
        return S_OK;
    }
    loader_addref(&g_local_loader);
    *out = &g_local_loader;
    return S_OK;
}
static HRESULT WINAPI file_analyze(void *t, BOOL *supported, int *ftype, int *facetype, uint32_t *nfaces)
{
    dw_file *f = t;
    if (supported)
        *supported = FALSE;
    if (ftype)
        *ftype = 0;
    if (facetype)
        *facetype = 0;
    if (nfaces)
        *nfaces = 0;
    uint8_t *bytes = NULL;
    size_t len = 0;
    if (f->loader)
        bytes = font_file_bytes(f->loader, f->key, f->key_size, &len);
    else if (f->path_unix) {
        FILE *fp = fopen(f->path_unix, "rb");
        if (!fp)
            return E_FAIL;
        fseek(fp, 0, SEEK_END);
        long n = ftell(fp);
        fseek(fp, 0, SEEK_SET);
        if (n > 0 && n < 64L * 1024 * 1024) {
            bytes = malloc((size_t)n);
            if (bytes && fread(bytes, 1, (size_t)n, fp) == (size_t)n)
                len = (size_t)n;
            else {
                free(bytes);
                bytes = NULL;
            }
        }
        fclose(fp);
    }
    if (!bytes || len < 4)
        return E_FAIL;
    uint8_t tag[4];
    memcpy(tag, bytes, 4);
    if (tag[0] == 1 && tag[1] == 0 && tag[2] == 0 && tag[3] == 0) {
        if (supported)
            *supported = TRUE;
        if (ftype)
            *ftype = 2; /* TRUETYPE */
        if (facetype)
            *facetype = 1;
        if (nfaces)
            *nfaces = 1;
    } else if (!memcmp(tag, "OTTO", 4)) {
        if (supported)
            *supported = TRUE;
        if (ftype)
            *ftype = 1; /* CFF */
        if (facetype)
            *facetype = 0;
        if (nfaces)
            *nfaces = 1;
    } else if (!memcmp(tag, "ttcf", 4)) {
        uint32_t n = 0;
        if (len >= 12)
            n = (uint32_t)bytes[8] << 24 | (uint32_t)bytes[9] << 16 | (uint32_t)bytes[10] << 8 | bytes[11];
        if (supported)
            *supported = TRUE;
        if (ftype)
            *ftype = 3; /* OPENTYPE_COLLECTION */
        if (facetype)
            *facetype = 2;
        if (nfaces)
            *nfaces = n ? n : 1;
    }
    free(bytes);
    return S_OK;
}
const void *const aw_dw_file_vtbl[] = {file_qi, file_addref, file_release, file_key,
                                       file_loader, file_analyze};

/* ======================================================================== */
/* IDWriteFont                                                                */
/* ======================================================================== */
struct dw_font {
    dw_obj o;
    dw_collection *coll;
    int face_idx;
};

static HRESULT WINAPI font_qi(void *this_, const dw_guid *riid, void **out)
{
    if (!out)
        return E_POINTER;
    if (guid_eq(riid, &IID_UNKNOWN) || guid_eq(riid, &IID_FONT)) {
        *out = this_;
        obj_addref(this_);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI font_addref(void *t) { return obj_addref(t); }
static ULONG WINAPI font_release(void *t)
{
    struct dw_font *f = t;
    if (__atomic_sub_fetch(&f->o.ref, 1, __ATOMIC_ACQ_REL) == 0) {
        if (f->coll)
            obj_release((dw_obj *)f->coll);
        free(f);
        return 0;
    }
    return (ULONG)f->o.ref;
}

static HRESULT WINAPI family_qi(void *this_, const dw_guid *riid, void **out);

static HRESULT WINAPI font_get_family(void *t, void **out);
static int WINAPI font_weight(void *t)
{
    struct dw_font *f = t;
    dw_face_desc *d = coll_face(f->coll, f->face_idx);
    return d ? d->weight : 400;
}
static int WINAPI font_stretch(void *t)
{
    struct dw_font *f = t;
    dw_face_desc *d = coll_face(f->coll, f->face_idx);
    return d ? d->stretch : 5;
}
static int WINAPI font_style(void *t)
{
    struct dw_font *f = t;
    dw_face_desc *d = coll_face(f->coll, f->face_idx);
    return d && d->italic ? 2 : 0;
}
static BOOL WINAPI font_symbol(void *t) { (void)t; return FALSE; }
static HRESULT WINAPI font_facenames(void *t, void **out)
{
    struct dw_font *f = t;
    if (!out)
        return E_POINTER;
    dw_face_desc *d = coll_face(f->coll, f->face_idx);
    dw_loc *l = loc_new(d ? d->style : "Regular");
    if (!l)
        return E_OUTOFMEMORY;
    *out = l;
    return S_OK;
}
static HRESULT WINAPI font_info_strings(void *t, int id, void **strings, BOOL *exists)
{
    (void)t;
    (void)id;
    if (strings)
        *strings = NULL;
    if (exists)
        *exists = FALSE;
    return S_OK;
}
static int WINAPI font_sims(void *t) { (void)t; return 0; }
static void WINAPI font_metrics(void *t, dw_font_metrics *m)
{
    struct dw_font *f = t;
    if (!m)
        return;
    dw_face *face = face_new(f->coll, f->face_idx);
    if (face) {
        face_fill_metrics(face, m);
        face_release(face);
    } else {
        memset(m, 0, sizeof *m);
    }
}
static HRESULT WINAPI font_has_char(void *t, uint32_t cp, BOOL *exists)
{
    struct dw_font *f = t;
    if (!exists)
        return E_POINTER;
    aw_ft_face *ft = desc_ft(coll_face(f->coll, f->face_idx));
    *exists = ft && aw_ft_gid(ft, cp) != 0;
    return S_OK;
}
static HRESULT WINAPI font_create_face(void *t, void **out)
{
    struct dw_font *f = t;
    if (!out)
        return E_POINTER;
    dw_face *face = face_new(f->coll, f->face_idx);
    if (!face)
        return E_OUTOFMEMORY;
    *out = face;
    return S_OK;
}

static const void *const font_vtbl[] = {
    font_qi,       font_addref,       font_release,  font_get_family,     font_weight,
    font_stretch,  font_style,        font_symbol,   font_facenames,      font_info_strings,
    font_sims,     font_metrics,      font_has_char, font_create_face,
};

static struct dw_font *font_new(dw_collection *coll, int face_idx)
{
    struct dw_font *f = calloc(1, sizeof *f);
    if (!f)
        return NULL;
    if (!coll)
        coll = &g_system_collection;
    f->o.vtbl = font_vtbl;
    f->o.ref = 1;
    f->coll = coll;
    obj_addref((dw_obj *)coll);
    f->face_idx = face_idx;
    return f;
}

/* ======================================================================== */
/* Font collection, family, matching font list                                */
/* ======================================================================== */
typedef struct dw_family {
    dw_obj o;
    dw_collection *coll;
    int fam_idx;
} dw_family;
typedef struct dw_fontlist {
    dw_obj o;
    dw_collection *coll;
    int *faces;
    int n;
    /* family view when fam_idx >= 0 */
    int fam_idx;
} dw_fontlist;

static HRESULT WINAPI list_qi(void *this_, const dw_guid *riid, void **out);
static ULONG WINAPI list_addref(void *t) { return obj_addref(t); }
static ULONG WINAPI list_release(void *t)
{
    dw_fontlist *l = t;
    if (__atomic_sub_fetch(&l->o.ref, 1, __ATOMIC_ACQ_REL) == 0) {
        if (l->coll)
            obj_release((dw_obj *)l->coll);
        free(l->faces);
        free(l);
        return 0;
    }
    return (ULONG)l->o.ref;
}
static HRESULT WINAPI list_get_collection(void *t, void **out)
{
    dw_fontlist *l = t;
    if (!out)
        return E_POINTER;
    *out = l->coll;
    obj_addref((dw_obj *)l->coll);
    return S_OK;
}
static uint32_t WINAPI list_count(void *t) { return (uint32_t)((dw_fontlist *)t)->n; }
static HRESULT WINAPI list_get_font(void *t, uint32_t idx, void **out)
{
    dw_fontlist *l = t;
    if (!out)
        return E_POINTER;
    if (idx >= (uint32_t)l->n)
        return E_INVALIDARG;
    struct dw_font *f = font_new(l->coll, l->faces[idx]);
    if (!f)
        return E_OUTOFMEMORY;
    *out = f;
    return S_OK;
}

static int style_of_italic(int it) { return it ? 2 : 0; } /* italic */
static int match_score(const dw_face_desc *d, int weight, int stretch, int style)
{
    int want_italic = style != 0;
    int s = abs((d->italic ? 1 : 0) - want_italic) * 10000;
    s += abs(d->weight - weight);
    s += abs(d->stretch - stretch) * 256;
    /* prefer regular weight/style names as tie breakers */
    if (!strcasecmp(d->style, "regular") || !strcasecmp(d->style, "normal") || !strcasecmp(d->style, "book"))
        s -= 1;
    return s;
}
static int best_face_of_family(dw_collection *c, int fam_idx, int weight, int stretch, int style)
{
    dw_family_desc *fam = coll_family(c, fam_idx);
    if (!fam)
        return -1;
    int best = -1, best_score = 0x7fffffff;
    for (int i = 0; i < fam->n; i++) {
        dw_face_desc *d = coll_face(c, fam->faces[i]);
        if (!d)
            continue;
        int sc = match_score(d, weight, stretch, style);
        if (sc < best_score) {
            best_score = sc;
            best = fam->faces[i];
        }
    }
    return best;
}

static HRESULT WINAPI list_get_family_names(void *t, void **out);
static HRESULT WINAPI list_first_matching(void *t, int weight, int stretch, int style, void **out);
static HRESULT WINAPI list_matching(void *t, int weight, int stretch, int style, void **out);

static const void *const list_vtbl[] = {list_qi,        list_addref,          list_release,
                                        list_get_collection, list_count,      list_get_font,
                                        list_get_family_names, list_first_matching, list_matching};

static HRESULT WINAPI list_qi(void *this_, const dw_guid *riid, void **out)
{
    if (!out)
        return E_POINTER;
    dw_fontlist *l = this_;
    if (guid_eq(riid, &IID_UNKNOWN) || guid_eq(riid, &IID_FONTLIST) ||
        (l->fam_idx >= 0 && guid_eq(riid, &IID_FONTFAMILY))) {
        *out = this_;
        obj_addref(this_);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static HRESULT WINAPI list_get_family_names(void *t, void **out)
{
    dw_fontlist *l = t;
    if (!out)
        return E_POINTER;
    if (l->fam_idx < 0)
        return E_INVALIDARG;
    dw_family_desc *fam = coll_family(l->coll, l->fam_idx);
    if (!fam)
        return E_INVALIDARG;
    dw_loc *loc = loc_new(fam->name);
    if (!loc)
        return E_OUTOFMEMORY;
    *out = loc;
    return S_OK;
}
static HRESULT WINAPI list_first_matching(void *t, int weight, int stretch, int style, void **out)
{
    dw_fontlist *l = t;
    if (!out)
        return E_POINTER;
    if (l->fam_idx < 0)
        return E_INVALIDARG;
    int best = best_face_of_family(l->coll, l->fam_idx, weight, stretch, style);
    if (best < 0)
        return E_FAIL;
    struct dw_font *f = font_new(l->coll, best);
    if (!f)
        return E_OUTOFMEMORY;
    *out = f;
    return S_OK;
}
static HRESULT WINAPI list_matching(void *t, int weight, int stretch, int style, void **out)
{
    dw_fontlist *l = t;
    if (!out)
        return E_POINTER;
    if (l->fam_idx < 0)
        return E_INVALIDARG;
    dw_family_desc *fam = coll_family(l->coll, l->fam_idx);
    if (!fam)
        return E_INVALIDARG;
    dw_fontlist *m = calloc(1, sizeof *m);
    if (!m)
        return E_OUTOFMEMORY;
    m->o.vtbl = list_vtbl;
    m->o.ref = 1;
    m->coll = l->coll;
    obj_addref((dw_obj *)l->coll);
    m->fam_idx = -1;
    m->faces = malloc((size_t)(fam->n ? fam->n : 1) * sizeof *m->faces);
    if (!m->faces) {
        free(m);
        return E_OUTOFMEMORY;
    }
    int n = 0;
    /* selection sort by score */
    int *used = calloc((size_t)(fam->n ? fam->n : 1), sizeof *used);
    if (!used) {
        free(m->faces);
        free(m);
        return E_OUTOFMEMORY;
    }
    for (int k = 0; k < fam->n; k++) {
        int bi = -1, bs = 0x7fffffff;
        for (int i = 0; i < fam->n; i++)
            if (!used[i]) {
                dw_face_desc *d = coll_face(l->coll, fam->faces[i]);
                int sc = d ? match_score(d, weight, stretch, style) : 0x7ffffff0;
                if (sc < bs) {
                    bs = sc;
                    bi = i;
                }
            }
        used[bi] = 1;
        m->faces[n++] = fam->faces[bi];
    }
    free(used);
    m->n = n;
    *out = m;
    return S_OK;
}

static HRESULT WINAPI coll_qi(void *this_, const dw_guid *riid, void **out);
static ULONG WINAPI coll_addref(void *t) { return obj_addref(t); }
static ULONG WINAPI coll_release(void *t)
{
    dw_collection *c = t;
    if (__atomic_sub_fetch(&c->o.ref, 1, __ATOMIC_ACQ_REL) != 0)
        return (ULONG)c->o.ref;
    if (c == &g_system_collection)
        return 0;
    for (int i = 0; i < c->nfaces; i++) {
        dw_face_desc *d = &c->faces[i];
        free(d->family);
        free(d->style);
        free(d->path_win);
        free(d->path_unix);
        if (d->ft && d->ft_owned)
            aw_ft_close(d->ft);
        if (d->file_loader)
            com_release(d->file_loader);
        free(d->file_key);
    }
    for (int i = 0; i < c->nfamilies; i++) {
        free(c->families[i].name);
        free(c->families[i].faces);
    }
    free(c->faces);
    free(c->families);
    free(c);
    return 0;
}
static uint32_t WINAPI coll_count(void *t) { return (uint32_t)coll_nfamilies(t); }
static HRESULT WINAPI coll_get_family(void *t, uint32_t idx, void **out)
{
    dw_collection *c = t;
    if (!out)
        return E_POINTER;
    if (idx >= (uint32_t)coll_nfamilies(c))
        return E_INVALIDARG;
    dw_fontlist *l = calloc(1, sizeof *l);
    if (!l)
        return E_OUTOFMEMORY;
    l->o.vtbl = list_vtbl;
    l->o.ref = 1;
    l->coll = c;
    obj_addref((dw_obj *)c);
    l->fam_idx = (int)idx;
    dw_family_desc *fam = coll_family(c, (int)idx);
    l->n = fam->n;
    l->faces = malloc((size_t)(fam->n ? fam->n : 1) * sizeof *l->faces);
    if (!l->faces) {
        free(l);
        return E_OUTOFMEMORY;
    }
    memcpy(l->faces, fam->faces, (size_t)fam->n * sizeof *l->faces);
    *out = l;
    return S_OK;
}
static HRESULT WINAPI coll_find_family(void *t, const WCHAR *name, uint32_t *idx, BOOL *exists)
{
    dw_collection *c = t;
    if (!idx || !exists)
        return E_POINTER;
    *idx = 0;
    *exists = FALSE;
    if (!name)
        return E_INVALIDARG;
    char *u = aw_w2u(name, -1);
    if (!u)
        return E_OUTOFMEMORY;
    int n = coll_nfamilies(c);
    dw_family_desc *fams = coll_families(c);
    for (int i = 0; i < n; i++)
        if (!strcasecmp(fams[i].name, u)) {
            *idx = (uint32_t)i;
            *exists = TRUE;
            break;
        }
    if (!*exists && (!c || !c->custom)) {
        int j = family_find_utf8(u);
        if (j >= 0) {
            *idx = (uint32_t)j;
            *exists = TRUE;
        }
    }
    free(u);
    return S_OK;
}
static HRESULT WINAPI coll_from_face(void *t, void *facep, void **out)
{
    dw_collection *c = t;
    dw_face *face = facep;
    if (!out)
        return E_POINTER;
    if (!face || face->face_idx < 0 || face->face_idx >= coll_nfaces(c))
        return E_INVALIDARG;
    struct dw_font *f = font_new(c, face->face_idx);
    if (!f)
        return E_OUTOFMEMORY;
    *out = f;
    return S_OK;
}
static const void *const coll_vtbl[] = {coll_qi, coll_addref, coll_release, coll_count, coll_get_family,
                                        coll_find_family, coll_from_face};


static HRESULT WINAPI coll_qi(void *this_, const dw_guid *riid, void **out)
{
    if (!out)
        return E_POINTER;
    if (guid_eq(riid, &IID_UNKNOWN) || guid_eq(riid, &IID_COLLECTION)) {
        *out = this_;
        obj_addref(this_);
        return S_OK;
    }
    dwtrace("collection QI unsupported\n");
    *out = NULL;
    return E_NOINTERFACE;
}

static HRESULT WINAPI font_get_family(void *t, void **out)
{
    struct dw_font *f = t;
    if (!out)
        return E_POINTER;
    /* the family object is the font list view of f->coll for the face's family */
    int fam_idx = -1;
    dw_face_desc *fd = coll_face(f->coll, f->face_idx);
    const char *famname = fd ? fd->family : "";
    int nfam = coll_nfamilies(f->coll);
    dw_family_desc *fams = coll_families(f->coll);
    for (int i = 0; i < nfam; i++)
        if (!strcasecmp(fams[i].name, famname)) {
            fam_idx = i;
            break;
        }
    if (fam_idx < 0)
        return E_FAIL;
    dw_fontlist *l = calloc(1, sizeof *l);
    if (!l)
        return E_OUTOFMEMORY;
    l->o.vtbl = list_vtbl;
    l->o.ref = 1;
    l->coll = f->coll;
    obj_addref((dw_obj *)f->coll);
    l->fam_idx = fam_idx;
    dw_family_desc *fam = coll_family(f->coll, fam_idx);
    l->n = fam->n;
    l->faces = malloc((size_t)(fam->n ? fam->n : 1) * sizeof *l->faces);
    if (!l->faces) {
        free(l);
        return E_OUTOFMEMORY;
    }
    memcpy(l->faces, fam->faces, (size_t)fam->n * sizeof *l->faces);
    *out = l;
    return S_OK;
}

/* ======================================================================== */
/* Rendering params                                                           */
/* ======================================================================== */
typedef struct {
    dw_obj o;
    float gamma, contrast, cleartype;
    int geometry, mode;
} dw_rparams;

static HRESULT WINAPI rp_qi(void *this_, const dw_guid *riid, void **out)
{
    if (!out)
        return E_POINTER;
    if (guid_eq(riid, &IID_UNKNOWN) || guid_eq(riid, &IID_RENDERINGPARAMS)) {
        *out = this_;
        obj_addref(this_);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI rp_addref(void *t) { return obj_addref(t); }
static ULONG WINAPI rp_release(void *t) { return obj_release(t); }
static float WINAPI rp_gamma(void *t) { return ((dw_rparams *)t)->gamma; }
static float WINAPI rp_contrast(void *t) { return ((dw_rparams *)t)->contrast; }
static float WINAPI rp_cleartype(void *t) { return ((dw_rparams *)t)->cleartype; }
static int WINAPI rp_geometry(void *t) { return ((dw_rparams *)t)->geometry; }
static int WINAPI rp_mode(void *t) { return ((dw_rparams *)t)->mode; }
static const void *const rp_vtbl[] = {rp_qi, rp_addref, rp_release, rp_gamma, rp_contrast, rp_cleartype,
                                      rp_geometry, rp_mode};
static dw_rparams *rp_new(float gamma, float contrast, float ct, int geo, int mode)
{
    dw_rparams *p = calloc(1, sizeof *p);
    if (!p)
        return NULL;
    p->o.vtbl = rp_vtbl;
    p->o.ref = 1;
    p->gamma = gamma;
    p->contrast = contrast;
    p->cleartype = ct;
    p->geometry = geo;
    p->mode = mode;
    return p;
}

/* ======================================================================== */
/* Text format                                                                */
/* ======================================================================== */
typedef struct {
    dw_obj o;
    WCHAR *family;
    dw_collection *coll;
    float size;
    int weight, stretch, style;
    WCHAR *locale;
    int text_align, para_align, wrapping, reading, flow;
    float tabstop;
    int line_method;
    float line_spacing, line_baseline;
    int has_trimming;
    void *trimming_sign;
    int underline, strikethrough;
} dw_textfmt;

static HRESULT WINAPI tf_qi(void *this_, const dw_guid *riid, void **out)
{
    if (!out)
        return E_POINTER;
    if (guid_eq(riid, &IID_UNKNOWN) || guid_eq(riid, &IID_TEXTFORMAT)) {
        *out = this_;
        obj_addref(this_);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI tf_addref(void *t) { return obj_addref(t); }
static ULONG WINAPI tf_release(void *t)
{
    dw_textfmt *f = t;
    if (__atomic_sub_fetch(&f->o.ref, 1, __ATOMIC_ACQ_REL) == 0) {
        free(f->family);
        free(f->locale);
        if (f->coll)
            obj_release((dw_obj *)f->coll);
        free(f);
        return 0;
    }
    return (ULONG)f->o.ref;
}
static HRESULT WINAPI tf_set_text_align(void *t, int a) { ((dw_textfmt *)t)->text_align = a; return S_OK; }
static HRESULT WINAPI tf_set_para_align(void *t, int a) { ((dw_textfmt *)t)->para_align = a; return S_OK; }
static HRESULT WINAPI tf_set_wrap(void *t, int a) { ((dw_textfmt *)t)->wrapping = a; return S_OK; }
static HRESULT WINAPI tf_set_reading(void *t, int a) { ((dw_textfmt *)t)->reading = a; return S_OK; }
static HRESULT WINAPI tf_set_flow(void *t, int a) { ((dw_textfmt *)t)->flow = a; return S_OK; }
static HRESULT WINAPI tf_set_tab(void *t, float a) { ((dw_textfmt *)t)->tabstop = a; return S_OK; }
static HRESULT WINAPI tf_set_trimming(void *t, const void *trim, void *sign)
{
    dw_textfmt *f = t;
    f->has_trimming = trim != NULL;
    f->trimming_sign = sign;
    return S_OK;
}
static HRESULT WINAPI tf_set_spacing(void *t, int method, float spacing, float baseline)
{
    dw_textfmt *f = t;
    f->line_method = method;
    f->line_spacing = spacing;
    f->line_baseline = baseline;
    return S_OK;
}
static int WINAPI tf_get_align(void *t) { return ((dw_textfmt *)t)->text_align; }
static int WINAPI tf_get_para_align(void *t) { return ((dw_textfmt *)t)->para_align; }
static int WINAPI tf_get_wrap(void *t) { return ((dw_textfmt *)t)->wrapping; }
static int WINAPI tf_get_reading(void *t) { return ((dw_textfmt *)t)->reading; }
static int WINAPI tf_get_flow(void *t) { return ((dw_textfmt *)t)->flow; }
static float WINAPI tf_get_tab(void *t) { return ((dw_textfmt *)t)->tabstop; }
static HRESULT WINAPI tf_get_trimming(void *t, void *trim, void **sign)
{
    dw_textfmt *f = t;
    if (trim)
        memset(trim, 0, 12);
    if (sign)
        *sign = NULL;
    return S_OK;
}
static HRESULT WINAPI tf_get_spacing(void *t, int *method, float *spacing, float *baseline)
{
    dw_textfmt *f = t;
    if (method)
        *method = f->line_method;
    if (spacing)
        *spacing = f->line_spacing;
    if (baseline)
        *baseline = f->line_baseline;
    return S_OK;
}
static HRESULT WINAPI tf_get_collection(void *t, void **out)
{
    dw_textfmt *f = t;
    if (!out)
        return E_POINTER;
    *out = f->coll;
    if (f->coll)
        obj_addref((dw_obj *)f->coll);
    return S_OK;
}
static uint32_t WINAPI tf_get_fam_len(void *t) { return (uint32_t)u16_len(((dw_textfmt *)t)->family); }
static HRESULT WINAPI tf_get_fam(void *t, WCHAR *buf, uint32_t size)
{
    dw_textfmt *f = t;
    size_t n = u16_len(f->family);
    if (!buf || size < n + 1)
        return E_NOT_SUFFICIENT_BUFFER;
    memcpy(buf, f->family, (n + 1) * sizeof(WCHAR));
    return S_OK;
}
static int WINAPI tf_get_weight(void *t) { return ((dw_textfmt *)t)->weight; }
static int WINAPI tf_get_style(void *t) { return ((dw_textfmt *)t)->style; }
static int WINAPI tf_get_stretch(void *t) { return ((dw_textfmt *)t)->stretch; }
static float WINAPI tf_get_size(void *t) { return ((dw_textfmt *)t)->size; }
static uint32_t WINAPI tf_get_loc_len(void *t) { return (uint32_t)u16_len(((dw_textfmt *)t)->locale); }
static HRESULT WINAPI tf_get_loc(void *t, WCHAR *buf, uint32_t size)
{
    dw_textfmt *f = t;
    size_t n = u16_len(f->locale);
    if (!buf || size < n + 1)
        return E_NOT_SUFFICIENT_BUFFER;
    memcpy(buf, f->locale, (n + 1) * sizeof(WCHAR));
    return S_OK;
}
static const void *const tf_vtbl[] = {
    tf_qi, tf_addref, tf_release, tf_set_text_align, tf_set_para_align, tf_set_wrap, tf_set_reading,
    tf_set_flow, tf_set_tab, tf_set_trimming, tf_set_spacing, tf_get_align, tf_get_para_align,
    tf_get_wrap, tf_get_reading, tf_get_flow, tf_get_tab, tf_get_trimming, tf_get_spacing,
    tf_get_collection, tf_get_fam_len, tf_get_fam, tf_get_weight, tf_get_style, tf_get_stretch,
    tf_get_size, tf_get_loc_len, tf_get_loc,
};

/* ======================================================================== */
/* Text layout (minimal real layout: per-codepoint advances, lines, metrics)   */
/* ======================================================================== */
typedef struct {
    float width, height;
    uint32_t first_glyph, glyph_count;
    float baseline, x, y, leading_before, leading_after;
    uint32_t first_cluster, cluster_count;
} dw_line_metrics;
typedef struct {
    float left, top, right, bottom, width, height, max_advance_width;
    uint32_t line_count;
    uint32_t first_line, line_count2;
} dw_text_metrics2;
typedef struct {
    int32_t first_cluster, cluster_len;
    float width, height;
    int32_t flow_direction;
    int32_t break_reason;
} dw_cluster_metrics;
typedef struct {
    int32_t is_whitespace, is_newline;
} dw_break_cond;

typedef struct {
    dw_obj o;
    dw_textfmt *fmt;
    WCHAR *text;
    uint32_t len;
    float max_width, max_height;
    int underline, strikethrough;
    float *advances;
    dw_line_metrics *lines;
    uint32_t nlines;
    dw_text_metrics2 metrics;
} dw_layout;

static HRESULT WINAPI layout_qi(void *this_, const dw_guid *riid, void **out)
{
    if (!out)
        return E_POINTER;
    if (guid_eq(riid, &IID_UNKNOWN) || guid_eq(riid, &IID_TEXTFORMAT) || guid_eq(riid, &IID_TEXTRACTLAYOUT)) {
        *out = this_;
        obj_addref(this_);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI layout_addref(void *t) { return obj_addref(t); }
static ULONG WINAPI layout_release(void *t)
{
    dw_layout *l = t;
    if (__atomic_sub_fetch(&l->o.ref, 1, __ATOMIC_ACQ_REL) == 0) {
        if (l->fmt)
            obj_release((dw_obj *)l->fmt);
        free(l->text);
        free(l->advances);
        free(l->lines);
        free(l);
        return 0;
    }
    return (ULONG)l->o.ref;
}
static void layout_measure(dw_layout *l)
{
    if (!l->fmt || !l->text)
        return;
    int n = (int)l->len;
    if (l->advances)
        return;
    l->advances = calloc((size_t)(n ? n : 1), sizeof *l->advances);
    if (!l->advances)
        return;
    /* choose a face for the format's family */
    const WCHAR *famsrc = l->fmt->family ? l->fmt->family : SEGOE_UI;
    char *fam = aw_w2u(famsrc, -1);
    int fam_idx = fam ? family_find_utf8(fam) : -1;
    free(fam);
    if (fam_idx < 0 && g_nfamilies > 0)
        fam_idx = 0;
    int best = fam_idx >= 0 ? best_face_of_family(&g_system_collection, fam_idx, l->fmt->weight,
                                                   l->fmt->stretch, l->fmt->style) : -1;
    dw_face_desc *d = best >= 0 ? &g_faces[best] : NULL;
    aw_ft_face *ft = desc_ft(d);
    aw_ft_info info;
    memset(&info, 0, sizeof info);
    if (ft)
        aw_ft_info_get(ft, &info);
    double scale = info.upem ? l->fmt->size / info.upem : 1.0 / 100.0;
    double maxw = l->max_width;
    double linew = 0;
    float line_h = info.upem ? (float)((info.ascent + info.descent + info.line_gap) * scale) : l->fmt->size * 1.2f;
    if (line_h <= 0)
        line_h = l->fmt->size * 1.2f;
    int nlines = 1;
    for (int i = 0; i < n; i++) {
        uint32_t cp = l->text[i];
        uint32_t gid = ft ? aw_ft_gid(ft, cp) : 0;
        double adv = ft ? aw_ft_advance_units(ft, gid) * scale : l->fmt->size * 0.5;
        l->advances[i] = (float)adv;
        if (cp == '\n' || (maxw > 0 && linew + adv > maxw && i > 0)) {
            nlines++;
            linew = 0;
        }
        linew += adv;
    }
    l->nlines = (uint32_t)nlines;
    l->lines = calloc((size_t)nlines, sizeof *l->lines);
    if (l->lines) {
        int li = 0;
        float x = 0, maxw_seen = 0;
        uint32_t first = 0;
        for (int i = 0; i < n; i++) {
            if (li >= nlines)
                break;
            x += l->advances[i];
            if (l->text[i] == '\n' || (l->max_width > 0 && x > l->max_width && i > first)) {
                l->lines[li].width = (float)(x - l->advances[i]);
                l->lines[li].height = line_h;
                l->lines[li].y = (float)(li * line_h);
                l->lines[li].baseline = l->lines[li].y + (info.upem ? (float)(info.ascent * scale) : line_h * 0.8f);
                l->lines[li].first_cluster = first;
                l->lines[li].cluster_count = (uint32_t)(i - (int)first + 1);
                if (l->lines[li].width > maxw_seen)
                    maxw_seen = l->lines[li].width;
                li++;
                first = (uint32_t)(i + 1);
                x = 0;
                if (l->text[i] == '\n')
                    continue;
            }
        }
        if (li < nlines) {
            l->lines[li].width = x;
            l->lines[li].height = line_h;
            l->lines[li].y = (float)(li * line_h);
            l->lines[li].baseline = l->lines[li].y + (info.upem ? (float)(info.ascent * scale) : line_h * 0.8f);
            l->lines[li].first_cluster = first;
            l->lines[li].cluster_count = (uint32_t)(n - (int)first);
            if (x > maxw_seen)
                maxw_seen = x;
            li++;
        }
        l->nlines = (uint32_t)li;
        l->metrics.left = 0;
        l->metrics.top = 0;
        l->metrics.width = maxw_seen;
        l->metrics.height = (float)(li * line_h);
        l->metrics.right = maxw_seen;
        l->metrics.bottom = l->metrics.height;
        l->metrics.max_advance_width = maxw_seen;
        l->metrics.line_count = (uint32_t)li;
    }
    if (d && d->family) {
        /* keep advances only; text drawing goes through the glyph path API */
    }
}

static HRESULT WINAPI layout_set_text_align(void *t, int a) { return tf_set_text_align(((dw_layout *)t)->fmt, a); }
static HRESULT WINAPI layout_set_para_align(void *t, int a) { return tf_set_para_align(((dw_layout *)t)->fmt, a); }
static HRESULT WINAPI layout_set_wrap(void *t, int a) { return tf_set_wrap(((dw_layout *)t)->fmt, a); }
static HRESULT WINAPI layout_set_reading(void *t, int a) { return tf_set_reading(((dw_layout *)t)->fmt, a); }
static HRESULT WINAPI layout_set_flow(void *t, int a) { return tf_set_flow(((dw_layout *)t)->fmt, a); }
static HRESULT WINAPI layout_set_tab(void *t, float a) { return tf_set_tab(((dw_layout *)t)->fmt, a); }
static HRESULT WINAPI layout_set_trimming(void *t, const void *tr, void *s)
{
    return tf_set_trimming(((dw_layout *)t)->fmt, tr, s);
}
static HRESULT WINAPI layout_set_spacing(void *t, int m, float a, float b)
{
    return tf_set_spacing(((dw_layout *)t)->fmt, m, a, b);
}
static int WINAPI layout_get_align(void *t) { return tf_get_align(((dw_layout *)t)->fmt); }
static int WINAPI layout_get_para_align(void *t) { return tf_get_para_align(((dw_layout *)t)->fmt); }
static int WINAPI layout_get_wrap(void *t) { return tf_get_wrap(((dw_layout *)t)->fmt); }
static int WINAPI layout_get_reading(void *t) { return tf_get_reading(((dw_layout *)t)->fmt); }
static int WINAPI layout_get_flow(void *t) { return tf_get_flow(((dw_layout *)t)->fmt); }
static float WINAPI layout_get_tab(void *t) { return tf_get_tab(((dw_layout *)t)->fmt); }
static HRESULT WINAPI layout_get_trimming(void *t, void *tr, void **s)
{
    return tf_get_trimming(((dw_layout *)t)->fmt, tr, s);
}
static HRESULT WINAPI layout_get_spacing(void *t, int *m, float *a, float *b)
{
    return tf_get_spacing(((dw_layout *)t)->fmt, m, a, b);
}
static HRESULT WINAPI layout_get_collection(void *t, void **o)
{
    return tf_get_collection(((dw_layout *)t)->fmt, o);
}
static uint32_t WINAPI layout_get_fam_len(void *t) { return tf_get_fam_len(((dw_layout *)t)->fmt); }
static HRESULT WINAPI layout_get_fam(void *t, WCHAR *b, uint32_t s) { return tf_get_fam(((dw_layout *)t)->fmt, b, s); }
static int WINAPI layout_get_weight(void *t) { return tf_get_weight(((dw_layout *)t)->fmt); }
static int WINAPI layout_get_style(void *t) { return tf_get_style(((dw_layout *)t)->fmt); }
static int WINAPI layout_get_stretch(void *t) { return tf_get_stretch(((dw_layout *)t)->fmt); }
static float WINAPI layout_get_size(void *t) { return tf_get_size(((dw_layout *)t)->fmt); }
static uint32_t WINAPI layout_get_loc_len(void *t) { return tf_get_loc_len(((dw_layout *)t)->fmt); }
static HRESULT WINAPI layout_get_loc(void *t, WCHAR *b, uint32_t s) { return tf_get_loc(((dw_layout *)t)->fmt, b, s); }
static HRESULT WINAPI layout_set_maxw(void *t, float w)
{
    dw_layout *l = t;
    l->max_width = w;
    free(l->advances);
    l->advances = NULL;
    free(l->lines);
    l->lines = NULL;
    l->nlines = 0;
    memset(&l->metrics, 0, sizeof l->metrics);
    return S_OK;
}
static HRESULT WINAPI layout_set_maxh(void *t, float h) { ((dw_layout *)t)->max_height = h; return S_OK; }
static HRESULT WINAPI layout_set_coll(void *t, void *c) { return S_OK; }
static HRESULT WINAPI layout_set_fam(void *t, const WCHAR *name)
{
    dw_textfmt *f = ((dw_layout *)t)->fmt;
    if (!name)
        return E_INVALIDARG;
    free(f->family);
    f->family = u16_dup(name);
    return f->family ? S_OK : E_OUTOFMEMORY;
}
static HRESULT WINAPI layout_set_weight(void *t, int w) { ((dw_layout *)t)->fmt->weight = w; return S_OK; }
static HRESULT WINAPI layout_set_style(void *t, int s) { ((dw_layout *)t)->fmt->style = s; return S_OK; }
static HRESULT WINAPI layout_set_stretch(void *t, int s) { ((dw_layout *)t)->fmt->stretch = s; return S_OK; }
static HRESULT WINAPI layout_set_size(void *t, float s) { ((dw_layout *)t)->fmt->size = s; return S_OK; }
static HRESULT WINAPI layout_set_under(void *t, BOOL v) { ((dw_layout *)t)->underline = v; return S_OK; }
static HRESULT WINAPI layout_set_strike(void *t, BOOL v) { ((dw_layout *)t)->strikethrough = v; return S_OK; }
static HRESULT WINAPI layout_set_draw(void *t, void *e) { (void)t; (void)e; return S_OK; }
static HRESULT WINAPI layout_set_inline(void *t, void *e) { (void)t; (void)e; return S_OK; }
static HRESULT WINAPI layout_set_typ(void *t, void *e) { (void)t; (void)e; return S_OK; }
static HRESULT WINAPI layout_set_locale(void *t, const WCHAR *name)
{
    dw_textfmt *f = ((dw_layout *)t)->fmt;
    if (!name)
        return E_INVALIDARG;
    free(f->locale);
    f->locale = u16_dup(name);
    return f->locale ? S_OK : E_OUTOFMEMORY;
}
static float WINAPI layout_get_maxw(void *t) { return ((dw_layout *)t)->max_width; }
static float WINAPI layout_get_maxh(void *t) { return ((dw_layout *)t)->max_height; }
/* the remaining per-range getters/mutators use the format defaults */
static HRESULT WINAPI layout_range_coll(void *t, uint32_t a, uint32_t b, void **o) { (void)a; (void)b; return layout_get_collection(t, o); }
static uint32_t WINAPI layout_range_fam_len(void *t, uint32_t a, uint32_t b) { (void)a; (void)b; return layout_get_fam_len(t); }
static HRESULT WINAPI layout_range_fam(void *t, uint32_t a, uint32_t b, WCHAR *s, uint32_t n) { (void)a; (void)b; return layout_get_fam(t, s, n); }
static HRESULT WINAPI layout_range_weight(void *t, uint32_t a, uint32_t b, int *w) { (void)a; (void)b; if (w) *w = layout_get_weight(t); return S_OK; }
static HRESULT WINAPI layout_range_style(void *t, uint32_t a, uint32_t b, int *s) { (void)a; (void)b; if (s) *s = layout_get_style(t); return S_OK; }
static HRESULT WINAPI layout_range_stretch(void *t, uint32_t a, uint32_t b, int *s) { (void)a; (void)b; if (s) *s = layout_get_stretch(t); return S_OK; }
static HRESULT WINAPI layout_range_size(void *t, uint32_t a, uint32_t b, float *s) { (void)a; (void)b; if (s) *s = layout_get_size(t); return S_OK; }
static HRESULT WINAPI layout_range_under(void *t, uint32_t a, uint32_t b, BOOL *v) { (void)a; (void)b; if (v) *v = ((dw_layout *)t)->underline; return S_OK; }
static HRESULT WINAPI layout_range_strike(void *t, uint32_t a, uint32_t b, BOOL *v) { (void)a; (void)b; if (v) *v = ((dw_layout *)t)->strikethrough; return S_OK; }
static HRESULT WINAPI layout_range_draw(void *t, uint32_t a, uint32_t b, void **e) { (void)t; (void)a; (void)b; if (e) *e = NULL; return S_OK; }
static HRESULT WINAPI layout_range_inline(void *t, uint32_t a, uint32_t b, void **e) { (void)t; (void)a; (void)b; if (e) *e = NULL; return S_OK; }
static HRESULT WINAPI layout_range_typ(void *t, uint32_t a, uint32_t b, void **e) { (void)t; (void)a; (void)b; if (e) *e = NULL; return S_OK; }
static uint32_t WINAPI layout_range_loc_len(void *t, uint32_t a, uint32_t b) { (void)a; (void)b; return layout_get_loc_len(t); }
static HRESULT WINAPI layout_range_loc(void *t, uint32_t a, uint32_t b, WCHAR *s, uint32_t n) { (void)a; (void)b; return layout_get_loc(t, s, n); }
static HRESULT WINAPI layout_draw(void *t, void *ctx, void *renderer, float ox, float oy)
{
    (void)t;
    (void)ctx;
    (void)renderer;
    (void)ox;
    (void)oy;
    dwtrace("TextLayout::Draw not implemented\n");
    return E_NOTIMPL;
}
static HRESULT WINAPI layout_get_line_metrics(void *t, uint32_t a, uint32_t b, dw_line_metrics *out)
{
    dw_layout *l = t;
    layout_measure(l);
    if (!out)
        return E_POINTER;
    uint32_t n = 0;
    if (b > a)
        n = b - a;
    if (n == 0 || n > l->nlines)
        n = l->nlines;
    if (a > l->nlines)
        n = 0;
    if (n > l->nlines - a)
        n = l->nlines - a;
    if (n)
        memcpy(out, l->lines + a, (size_t)n * sizeof *out);
    return S_OK;
}
static HRESULT WINAPI layout_get_metrics(void *t, dw_text_metrics2 *out)
{
    dw_layout *l = t;
    layout_measure(l);
    if (!out)
        return E_POINTER;
    *out = l->metrics;
    return S_OK;
}
static HRESULT WINAPI layout_overhang(void *t, float *out)
{
    (void)t;
    if (!out)
        return E_POINTER;
    out[0] = out[1] = out[2] = out[3] = 0;
    return S_OK;
}
static HRESULT WINAPI layout_cluster_metrics(void *t, uint32_t a, uint32_t b, dw_cluster_metrics *out)
{
    dw_layout *l = t;
    layout_measure(l);
    if (!out)
        return E_POINTER;
    for (uint32_t i = 0; i < b && i < l->len; i++) {
        out[i].first_cluster = (int32_t)i;
        out[i].cluster_len = 1;
        out[i].width = l->advances ? l->advances[i] : 0;
        out[i].height = l->lines && l->nlines ? l->lines[0].height : 0;
        out[i].flow_direction = 0;
        out[i].break_reason = 0;
    }
    return S_OK;
}
static HRESULT WINAPI layout_min_width(void *t, float *w)
{
    if (!w)
        return E_POINTER;
    *w = 0;
    (void)t;
    return S_OK;
}
static HRESULT WINAPI layout_hit_point(void *t, float x, float y, BOOL *trailing, BOOL *inside, void *metrics)
{
    dw_layout *l = t;
    layout_measure(l);
    if (trailing)
        *trailing = FALSE;
    if (inside)
        *inside = TRUE;
    if (metrics)
        memset(metrics, 0, 32);
    (void)x;
    (void)y;
    return S_OK;
}
static HRESULT WINAPI layout_hit_pos(void *t, uint32_t pos, BOOL trailing, float *x, float *y, void *metrics)
{
    dw_layout *l = t;
    layout_measure(l);
    float px = 0;
    if (l->advances)
        for (uint32_t i = 0; i < pos && i < l->len; i++)
            px += l->advances[i];
    if (x)
        *x = px;
    if (y)
        *y = 0;
    if (metrics)
        memset(metrics, 0, 32);
    (void)trailing;
    return S_OK;
}
static HRESULT WINAPI layout_hit_range(void *t, uint32_t s, uint32_t e, float x, float y, void *metrics, uint32_t n, uint32_t *got)
{
    (void)t;
    (void)s;
    (void)e;
    (void)x;
    (void)y;
    (void)metrics;
    (void)n;
    if (got)
        *got = 0;
    return S_OK;
}
static const void *const layout_vtbl[] = {
    layout_qi, layout_addref, layout_release, layout_set_text_align, layout_set_para_align,
    layout_set_wrap, layout_set_reading, layout_set_flow, layout_set_tab, layout_set_trimming,
    layout_set_spacing, layout_get_align, layout_get_para_align, layout_get_wrap, layout_get_reading,
    layout_get_flow, layout_get_tab, layout_get_trimming, layout_get_spacing, layout_get_collection,
    layout_get_fam_len, layout_get_fam, layout_get_weight, layout_get_style, layout_get_stretch,
    layout_get_size, layout_get_loc_len, layout_get_loc, layout_set_maxw, layout_set_maxh,
    layout_set_coll, layout_set_fam, layout_set_weight, layout_set_style, layout_set_stretch,
    layout_set_size, layout_set_under, layout_set_strike, layout_set_draw, layout_set_inline,
    layout_set_typ, layout_set_locale, layout_get_maxw, layout_get_maxh, layout_range_coll,
    layout_range_fam_len, layout_range_fam, layout_range_weight, layout_range_style,
    layout_range_stretch, layout_range_size, layout_range_under, layout_range_strike,
    layout_range_draw, layout_range_inline, layout_range_typ, layout_range_loc_len, layout_range_loc,
    layout_draw, layout_get_line_metrics, layout_get_metrics, layout_overhang, layout_cluster_metrics,
    layout_min_width, layout_hit_point, layout_hit_pos, layout_hit_range,
};

/* ======================================================================== */
/* IDWriteGdiInterop                                                          */
/* ======================================================================== */
typedef struct {
    LONG lfHeight, lfWidth, lfEscapement, lfOrientation, lfWeight;
    BYTE lfItalic, lfUnderline, lfStrikeOut, lfCharSet, lfOutPrecision, lfClipPrecision, lfQuality, lfPitchAndFamily;
    WCHAR lfFaceName[32];
} dw_logfont;

extern HGDIOBJ WINAPI __aw_gdi32_GetCurrentObject(HDC hdc, UINT type);
extern int WINAPI __aw_gdi32_GetObjectW(HGDIOBJ h, int count, void *buf);

typedef struct {
    dw_obj o;
} dw_gdiinterop;

static struct dw_font *gdi_font_from_logfont(const dw_logfont *lf)
{
    if (!lf)
        return NULL;
    char *name = aw_w2u(lf->lfFaceName, -1);
    int fam = family_find_utf8(name);
    free(name);
    if (fam < 0 && g_nfamilies > 0)
        fam = 0;
    if (fam < 0)
        return NULL;
    int weight = lf->lfWeight > 0 ? lf->lfWeight : 400;
    int style = lf->lfItalic ? 2 : 0;
    int face = best_face_of_family(&g_system_collection, fam, weight, 5, style);
    if (face < 0)
        return NULL;
    return font_new(&g_system_collection, face);
}

static void fill_logfont_from_face(dw_logfont *lf, const char *family, int weight, int italic)
{
    memset(lf, 0, sizeof *lf);
    lf->lfHeight = -12;
    lf->lfWeight = weight;
    lf->lfItalic = italic ? 1 : 0;
    lf->lfCharSet = 1; /* DEFAULT_CHARSET */
    lf->lfOutPrecision = 3;
    lf->lfQuality = 5;
    lf->lfPitchAndFamily = 0;
    WCHAR *w = aw_u2w(family ? family : "", -1);
    if (w) {
        size_t n = u16_len(w);
        if (n > 31)
            n = 31;
        memcpy(lf->lfFaceName, w, n * sizeof(WCHAR));
        lf->lfFaceName[n] = 0;
        free(w);
    }
}

static HRESULT WINAPI gdi_qi(void *this_, const dw_guid *riid, void **out)
{
    if (!out)
        return E_POINTER;
    if (guid_eq(riid, &IID_UNKNOWN) || guid_eq(riid, &IID_GDIINTEROP)) {
        *out = this_;
        obj_addref(this_);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI gdi_addref(void *t) { return obj_addref(t); }
static ULONG WINAPI gdi_release(void *t) { return obj_release(t); }
static HRESULT WINAPI gdi_create_font_from_logfont(void *t, const dw_logfont *lf, void **out)
{
    (void)t;
    if (!out || !lf)
        return E_INVALIDARG;
    *out = NULL;
    struct dw_font *f = gdi_font_from_logfont(lf);
    if (!f)
        return E_FAIL;
    *out = f;
    return S_OK;
}
static HRESULT WINAPI gdi_convert_font_to_logfont(void *t, void *fontp, dw_logfont *lf, BOOL *is_system)
{
    (void)t;
    struct dw_font *f = fontp;
    if (!f || !lf)
        return E_INVALIDARG;
    dw_face_desc *d = coll_face(f->coll, f->face_idx);
    if (!d)
        return E_INVALIDARG;
    fill_logfont_from_face(lf, d->family, d->weight, d->italic);
    if (is_system)
        *is_system = TRUE;
    return S_OK;
}
static HRESULT WINAPI gdi_convert_face_to_logfont(void *t, void *facep, dw_logfont *lf)
{
    (void)t;
    dw_face *f = facep;
    if (!f || !lf)
        return E_INVALIDARG;
    dw_face_desc *d = face_desc(f);
    if (d)
        fill_logfont_from_face(lf, d->family, d->weight, d->italic);
    else
        fill_logfont_from_face(lf, f->family, f->weight, f->italic);
    return S_OK;
}
static HRESULT WINAPI gdi_create_face_from_hdc(void *t, HDC hdc, void **out)
{
    (void)t;
    if (!out)
        return E_POINTER;
    *out = NULL;
    dw_logfont lf;
    memset(&lf, 0, sizeof lf);
    HGDIOBJ f = __aw_gdi32_GetCurrentObject(hdc, 6 /* OBJ_FONT */);
    if (f)
        __aw_gdi32_GetObjectW(f, (int)sizeof lf, &lf);
    if (!lf.lfFaceName[0]) {
        WCHAR tmp[16] = {'S', 'e', 'g', 'o', 'e', ' ', 'U', 'I', 0};
        memcpy(lf.lfFaceName, tmp, sizeof tmp);
        lf.lfWeight = 400;
    }
    struct dw_font *font = gdi_font_from_logfont(&lf);
    if (!font)
        return E_FAIL;
    dw_face *face = face_new(&g_system_collection, font->face_idx);
    font_release(font);
    if (!face)
        return E_OUTOFMEMORY;
    *out = face;
    return S_OK;
}
static HRESULT WINAPI gdi_create_bitmap_target(void *t, HDC hdc, uint32_t w, uint32_t h, void **out)
{
    (void)t;
    (void)hdc;
    (void)w;
    (void)h;
    if (out)
        *out = NULL;
    dwtrace("GdiInterop::CreateBitmapRenderTarget not implemented\n");
    return E_NOTIMPL;
}
static const void *const gdi_vtbl[] = {gdi_qi, gdi_addref, gdi_release, gdi_create_font_from_logfont,
                                       gdi_convert_font_to_logfont, gdi_convert_face_to_logfont,
                                       gdi_create_face_from_hdc, gdi_create_bitmap_target};
static dw_gdiinterop g_gdiinterop = {{gdi_vtbl, 1}};

/* ======================================================================== */
/* IDWriteFactory                                                             */
/* ======================================================================== */
typedef struct {
    dw_obj o;
} dw_factory;
static dw_factory g_shared_factory = {{NULL, 1}};

static HRESULT WINAPI fac_qi(void *this_, const dw_guid *riid, void **out)
{
    if (!out)
        return E_POINTER;
    if (guid_eq(riid, &IID_UNKNOWN) || guid_eq(riid, &IID_FACTORY) || guid_eq(riid, &IID_FACTORY1)) {
        *out = this_;
        obj_addref(this_);
        return S_OK;
    }
    dwtrace("factory QI unsupported\n");
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI fac_addref(void *t) { return obj_addref(t); }
static ULONG WINAPI fac_release(void *t) { return obj_release(t); }
static HRESULT WINAPI fac_sys_fonts(void *t, void **out, BOOL check)
{
    (void)t;
    (void)check;
    if (!out)
        return E_POINTER;
    ensure_fonts();
    obj_addref((dw_obj *)&g_system_collection);
    *out = &g_system_collection;
    dwtrace("GetSystemFontCollection -> %d families\n", g_nfamilies);
    return S_OK;
}
static HRESULT WINAPI fac_ni(void) { return E_NOTIMPL; }
static HRESULT WINAPI fac_create_text_format(void *t, const WCHAR *family, void *coll, int weight, int style,
                                             int stretch, float size, const WCHAR *locale, void **out)
{
    (void)t;
    if (!out || !family || size <= 0)
        return E_INVALIDARG;
    dw_textfmt *f = calloc(1, sizeof *f);
    if (!f)
        return E_OUTOFMEMORY;
    f->o.vtbl = tf_vtbl;
    f->o.ref = 1;
    f->family = u16_dup(family);
    f->locale = u16_dup(locale ? locale : EN_US);
    f->weight = weight;
    f->style = style;
    f->stretch = stretch;
    f->size = size;
    f->wrapping = 2; /* DWRITE_WORD_WRAPPING_WRAP */
    f->flow = 0;
    f->reading = 0;
    if (coll) {
        f->coll = coll;
        obj_addref((dw_obj *)coll);
    }
    *out = f;
    return S_OK;
}
static HRESULT WINAPI fac_create_layout(void *t, const WCHAR *string, uint32_t len, void *fmt, float maxw,
                                        float maxh, void **out)
{
    (void)t;
    if (!out || !fmt)
        return E_INVALIDARG;
    dw_layout *l = calloc(1, sizeof *l);
    if (!l)
        return E_OUTOFMEMORY;
    l->o.vtbl = layout_vtbl;
    l->o.ref = 1;
    l->fmt = fmt;
    obj_addref((dw_obj *)fmt);
    l->text = malloc((size_t)(len + 1) * sizeof(WCHAR));
    if (!l->text) {
        free(l);
        return E_OUTOFMEMORY;
    }
    if (string && len)
        memcpy(l->text, string, (size_t)len * sizeof(WCHAR));
    l->text[len] = 0;
    l->len = len;
    l->max_width = maxw;
    l->max_height = maxh;
    layout_measure(l);
    *out = l;
    return S_OK;
}
static HRESULT WINAPI fac_rendering_params(void *t, void **out)
{
    (void)t;
    if (!out)
        return E_POINTER;
    dw_rparams *p = rp_new(1.8f, 0.5f, 0.0f, 0, 4 /* NATURAL */);
    if (!p)
        return E_OUTOFMEMORY;
    *out = p;
    return S_OK;
}
static HRESULT WINAPI fac_monitor_params(void *t, void *monitor, void **out)
{
    (void)monitor;
    return fac_rendering_params(t, out);
}
static HRESULT WINAPI fac_custom_rendering_params(void *t, float gamma, float contrast, float ct, int geo,
                                                  int mode, void **out)
{
    (void)t;
    if (!out)
        return E_POINTER;
    dw_rparams *p = rp_new(gamma, contrast, ct, geo, mode);
    if (!p)
        return E_OUTOFMEMORY;
    *out = p;
    return S_OK;
}
static HRESULT WINAPI fac_create_font_file(void *t, const WCHAR *path, const void *mtime, void **out)
{
    (void)t;
    (void)mtime;
    if (!path || !out)
        return E_INVALIDARG;
    dw_file *f = calloc(1, sizeof *f);
    if (!f)
        return E_OUTOFMEMORY;
    f->o.vtbl = aw_dw_file_vtbl;
    f->o.ref = 1;
    f->path_win = u16_dup(path);
    f->path_unix = aw_unix_pathW(path);
    *out = f;
    return S_OK;
}
/* ---- custom font files (CreateCustomFontFileReference / CreateCustomFontCollection) ---- */
static uint16_t fnt16(const uint8_t *d, size_t len, size_t o)
{
    return o + 2 <= len ? (uint16_t)((uint16_t)d[o] << 8 | d[o + 1]) : 0;
}
static uint32_t fnt32(const uint8_t *d, size_t len, size_t o)
{
    return o + 4 <= len ? ((uint32_t)d[o] << 24 | (uint32_t)d[o + 1] << 16 | (uint32_t)d[o + 2] << 8 | d[o + 3])
                        : 0;
}
static char *utf16be_utf8(const uint8_t *d, size_t n)
{
    char *out = malloc(n * 2 + 1);
    if (!out)
        return NULL;
    size_t k = 0;
    for (size_t i = 0; i + 1 < n; i += 2) {
        uint32_t cp = (uint32_t)d[i] << 8 | d[i + 1];
        if (cp >= 0xd800 && cp <= 0xdbff && i + 3 < n) {
            uint32_t lo = (uint32_t)d[i + 2] << 8 | d[i + 3];
            if (lo >= 0xdc00 && lo <= 0xdfff) {
                cp = 0x10000 + ((cp - 0xd800) << 10) + (lo - 0xdc00);
                i += 2;
            }
        }
        if (cp < 0x80)
            out[k++] = (char)cp;
        else if (cp < 0x800) {
            out[k++] = (char)(0xc0 | (cp >> 6));
            out[k++] = (char)(0x80 | (cp & 0x3f));
        } else if (cp < 0x10000) {
            out[k++] = (char)(0xe0 | (cp >> 12));
            out[k++] = (char)(0x80 | ((cp >> 6) & 0x3f));
            out[k++] = (char)(0x80 | (cp & 0x3f));
        } else {
            out[k++] = (char)(0xf0 | (cp >> 18));
            out[k++] = (char)(0x80 | ((cp >> 12) & 0x3f));
            out[k++] = (char)(0x80 | ((cp >> 6) & 0x3f));
            out[k++] = (char)(0x80 | (cp & 0x3f));
        }
    }
    out[k] = 0;
    return out;
}
typedef struct {
    char *family, *style;
    int weight, italic, stretch, fixed;
    int upem, ascent, descent;
} dw_font_meta;

static void font_meta_parse(const uint8_t *d, size_t len, dw_font_meta *m)
{
    memset(m, 0, sizeof *m);
    m->weight = 400;
    m->stretch = 5;
    m->upem = 2048;
    m->ascent = 1638;
    m->descent = 410;
    m->family = strdup("Custom");
    m->style = strdup("Regular");
    if (len < 12)
        return;
    size_t base = 0;
    if (!memcmp(d, "ttcf", 4)) {
        if (len >= 16)
            base = fnt32(d, len, 12);
        if (base >= len)
            return;
    }
    uint32_t tag = fnt32(d, len, base);
    if (tag != 0x00010000u && tag != 0x4f54544fu && tag != 0x74727565u)
        return;
    unsigned nt = fnt16(d, len, base + 4);
    size_t head = 0, hhea = 0, os2 = 0, name = 0, post = 0;
    for (unsigned i = 0; i < nt && i < 256; i++) {
        size_t r = base + 12 + 16 * (size_t)i;
        if (r + 16 > len)
            break;
        uint32_t t = fnt32(d, len, r);
        size_t off = fnt32(d, len, r + 8), sz = fnt32(d, len, r + 12);
        if (off > len || sz > len - off)
            continue;
        if (t == 0x68656164u)
            head = off;      /* head */
        else if (t == 0x68686561u)
            hhea = off;      /* hhea */
        else if (t == 0x4f532f32u)
            os2 = off;       /* OS/2 */
        else if (t == 0x6e616d65u)
            name = off;      /* name */
        else if (t == 0x706f7374u)
            post = off;      /* post */
    }
    if (hhea && hhea + 10 <= len) {
        int asc = (int16_t)fnt16(d, len, hhea + 4);
        int desc = -(int)fnt16(d, len, hhea + 6);
        if (asc > 0)
            m->ascent = asc;
        if (desc > 0)
            m->descent = desc;
    }
    if (head && head + 54 <= len) {
        int upem = fnt16(d, len, head + 18);
        if (upem >= 16 && upem <= 16384)
            m->upem = upem;
        m->italic = (fnt16(d, len, head + 44) & 2) != 0;
    }
    if (os2 && os2 + 64 <= len) {
        int w = fnt16(d, len, os2 + 4);
        if (w >= 1 && w <= 1000)
            m->weight = w;
        uint16_t sel = fnt16(d, len, os2 + 62);
        if (sel & 1)
            m->italic = 1;
        if (os2 + 78 <= len) {
            int desc = fnt16(d, len, os2 + 76);
            if (desc > 0)
                m->descent = desc;
        }
    }
    if (post && post + 16 <= len)
        m->fixed = fnt32(d, len, post + 12) != 0;
    if (name && name + 6 <= len) {
        unsigned count = fnt16(d, len, name + 2);
        size_t strbase = name + fnt16(d, len, name + 4);
        char *fam = NULL, *sty = NULL;
        int fam_score = -1, sty_score = -1;
        for (unsigned i = 0; i < count && i < 512; i++) {
            size_t r = name + 6 + 12 * (size_t)i;
            if (r + 12 > len)
                break;
            unsigned pid = fnt16(d, len, r), eid = fnt16(d, len, r + 2), lid = fnt16(d, len, r + 4);
            unsigned nid = fnt16(d, len, r + 6), slen = fnt16(d, len, r + 8);
            size_t so = strbase + fnt16(d, len, r + 10);
            if (so > len || slen > len - so)
                continue;
            int score = -1;
            if (pid == 3 && (eid == 1 || eid == 10))
                score = lid == 0x409 ? 5 : 4;
            else if (pid == 0)
                score = 3;
            else if (pid == 1 && eid == 0)
                score = 1;
            if (score < 0)
                continue;
            if (nid == 1 && score > fam_score) {
                char *u = pid == 1 ? NULL : utf16be_utf8(d + so, slen);
                if (pid == 1) {
                    u = malloc(slen + 1);
                    if (u) {
                        for (unsigned k = 0; k < slen; k++)
                            u[k] = (char)d[so + k];
                        u[slen] = 0;
                    }
                }
                if (u) {
                    free(fam);
                    fam = u;
                    fam_score = score;
                }
            } else if ((nid == 2 || nid == 17) && score > sty_score) {
                char *u;
                if (pid == 1) {
                    u = malloc(slen + 1);
                    if (u) {
                        for (unsigned k = 0; k < slen; k++)
                            u[k] = (char)d[so + k];
                        u[slen] = 0;
                    }
                } else
                    u = utf16be_utf8(d + so, slen);
                if (u) {
                    free(sty);
                    sty = u;
                    sty_score = score;
                }
            }
        }
        if (fam && *fam) {
            free(m->family);
            m->family = fam;
        } else
            free(fam);
        if (sty && *sty) {
            free(m->style);
            m->style = sty;
        } else
            free(sty);
    }
    m->italic = m->italic ? 1 : 0;
}
static HRESULT WINAPI fac_create_font_face(void *t, int facetype, uint32_t nfiles, void *const *files,
                                           uint32_t index, int sims, void **out)
{
    (void)t;
    (void)facetype;
    if (!out || !files || nfiles < 1)
        return E_INVALIDARG;
    dw_file *file = files[0];
    if (!file)
        return E_INVALIDARG;
    ensure_fonts();
    if (file->loader) {
        size_t len = 0;
        uint8_t *data = font_file_bytes(file->loader, file->key, file->key_size, &len);
        if (!data)
            return E_FAIL;
        dw_face *face = face_new(NULL, -1);
        if (!face) {
            free(data);
            return E_OUTOFMEMORY;
        }
        dw_font_meta meta;
        font_meta_parse(data, len, &meta);
        face->weight = meta.weight;
        face->stretch = meta.stretch;
        face->italic = meta.italic;
        face->family = meta.family;
        face->style = meta.style;
        face->ft = aw_ft_open_memory(data, len);
        face->ft_owned = 1;
        face->path_unix = strdup("");
        face->file_loader = file->loader;
        com_addref(file->loader);
        face->file_key = malloc(file->key_size ? file->key_size : 1);
        if (face->file_key) {
            if (file->key_size)
                memcpy(face->file_key, file->key, file->key_size);
            face->file_key_size = file->key_size;
        }
        free(data);
        face->face_file_index = index;
        face->simulations = sims;
        *out = face;
        return S_OK;
    }
    /* if it is one of the system fonts, find its index */
    int face_idx = -1;
    for (int i = 0; i < g_nfaces; i++)
        if (g_faces[i].path_unix && file->path_unix && !strcmp(g_faces[i].path_unix, file->path_unix)) {
            face_idx = i;
            break;
        }
    dw_face *face = face_new(&g_system_collection, face_idx);
    if (!face)
        return E_OUTOFMEMORY;
    if (face_idx < 0) {
        face->path_unix = strdup(file->path_unix ? file->path_unix : "");
        aw_ft_face *ft = aw_ft_open(face->path_unix);
        face->ft = ft;
        face->weight = 400;
        face->stretch = 5;
        face->italic = 0;
        face->family = strdup("Custom");
        face->style = strdup("Regular");
    }
    face->face_file_index = index;
    face->simulations = sims;
    *out = face;
    return S_OK;
}
static HRESULT WINAPI fac_create_custom_collection(void *t, void *loader, const void *key, uint32_t key_size,
                                                   void **out)
{
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (!loader)
        return E_INVALIDARG;
    void *const *lv = com_vtbl(loader);
    if (!lv)
        return E_INVALIDARG;
    typedef HRESULT(WINAPI *create_enum_fn)(void *, void *, const void *, uint32_t, void **);
    typedef HRESULT(WINAPI *move_next_fn)(void *, BOOL *);
    typedef HRESULT(WINAPI *current_file_fn)(void *, void **);
    void *en = NULL;
    HRESULT hr = ((create_enum_fn)lv[3])(loader, t, key, key_size, &en);
    if (hr != S_OK || !en)
        return hr != S_OK ? hr : E_FAIL;
    void *const *ev = com_vtbl(en);
    if (!ev) {
        com_release(en);
        return E_FAIL;
    }
    dw_face_desc *faces = NULL;
    int nfaces = 0, capfaces = 0;
    BOOL has = FALSE;
    while (((move_next_fn)ev[3])(en, &has) == S_OK && has) {
        void *file = NULL;
        if (((current_file_fn)ev[4])(en, &file) != S_OK || !file)
            continue;
        void *const *fv = com_vtbl(file);
        const void *fkey = NULL;
        uint32_t fkey_size = 0;
        void *floader = NULL;
        if (fv && ((HRESULT(WINAPI *)(void *, const void **, uint32_t *))fv[3])(file, &fkey, &fkey_size) == S_OK &&
            ((HRESULT(WINAPI *)(void *, void **))fv[4])(file, &floader) == S_OK && floader && fkey) {
            size_t len = 0;
            uint8_t *data = font_file_bytes(floader, fkey, fkey_size, &len);
            if (data && len >= 12) {
                dw_font_meta meta;
                font_meta_parse(data, len, &meta);
                if (nfaces == capfaces) {
                    int nc = capfaces ? capfaces * 2 : 4;
                    dw_face_desc *nf = realloc(faces, (size_t)nc * sizeof *nf);
                    if (nf) {
                        faces = nf;
                        capfaces = nc;
                    }
                }
                if (nfaces < capfaces) {
                    dw_face_desc *d = &faces[nfaces++];
                    memset(d, 0, sizeof *d);
                    d->family = meta.family;
                    d->style = meta.style;
                    d->path_win = strdup("");
                    d->path_unix = strdup("");
                    d->weight = meta.weight;
                    d->stretch = meta.stretch;
                    d->italic = meta.italic;
                    d->fixed = meta.fixed;
                    d->upem = meta.upem;
                    d->ascent = meta.ascent;
                    d->descent = meta.descent;
                    d->ft = aw_ft_open_memory(data, len);
                    d->ft_tried = 1;
                    d->ft_owned = d->ft != NULL;
                    d->file_loader = floader; /* takes over the reference from GetLoader */
                    d->file_key = malloc(fkey_size ? fkey_size : 1);
                    if (d->file_key) {
                        if (fkey_size)
                            memcpy(d->file_key, fkey, fkey_size);
                        d->file_key_size = fkey_size;
                    }
                    floader = NULL; /* owned by the descriptor now */
                } else {
                    free(meta.family);
                    free(meta.style);
                }
                free(data);
            }
        }
        if (floader)
            com_release(floader);
        com_release(file);
    }
    com_release(en);
    dw_collection *c = calloc(1, sizeof *c);
    if (!c) {
        for (int i = 0; i < nfaces; i++) {
            free(faces[i].family);
            free(faces[i].style);
            free(faces[i].path_win);
            free(faces[i].path_unix);
            if (faces[i].ft && faces[i].ft_owned)
                aw_ft_close(faces[i].ft);
            if (faces[i].file_loader)
                com_release(faces[i].file_loader);
            free(faces[i].file_key);
        }
        free(faces);
        return E_OUTOFMEMORY;
    }
    c->o.vtbl = coll_vtbl;
    c->o.ref = 1;
    c->custom = 1;
    c->faces = faces;
    c->nfaces = nfaces;
    if (nfaces > 0) {
        c->families = calloc((size_t)nfaces, sizeof *c->families);
        if (!c->families) {
            coll_release(c);
            return E_OUTOFMEMORY;
        }
        for (int i = 0; i < nfaces; i++) {
            int fi = -1;
            for (int k = 0; k < c->nfamilies; k++)
                if (!strcasecmp(c->families[k].name, faces[i].family)) {
                    fi = k;
                    break;
                }
            if (fi < 0) {
                fi = c->nfamilies++;
                c->families[fi].name = strdup(faces[i].family ? faces[i].family : "Custom");
            }
            dw_family_desc *fam = &c->families[fi];
            if (fam->n == fam->cap) {
                fam->cap = fam->cap ? fam->cap * 2 : 4;
                fam->faces = realloc(fam->faces, (size_t)fam->cap * sizeof *fam->faces);
            }
            if (fam->faces)
                fam->faces[fam->n++] = i;
        }
    }
    dwtrace("CreateCustomFontCollection -> %d families, %d faces\n", c->nfamilies, c->nfaces);
    *out = c;
    return S_OK;
}
static HRESULT WINAPI fac_create_custom_file(void *t, const void *key, uint32_t key_size, void *loader,
                                             void **out)
{
    (void)t;
    if (!out || !loader || (!key && key_size))
        return E_INVALIDARG;
    dw_file *f = calloc(1, sizeof *f);
    if (!f)
        return E_OUTOFMEMORY;
    f->o.vtbl = aw_dw_file_vtbl;
    f->o.ref = 1;
    f->loader = loader;
    com_addref(loader);
    f->key_size = key_size;
    f->key = malloc(key_size ? key_size : 1);
    if (!f->key) {
        com_release(loader);
        free(f);
        return E_OUTOFMEMORY;
    }
    if (key_size)
        memcpy(f->key, key, key_size);
    *out = f;
    return S_OK;
}
static HRESULT WINAPI fac_gdi_interop(void *t, void **out)
{
    (void)t;
    if (!out)
        return E_POINTER;
    obj_addref((dw_obj *)&g_gdiinterop);
    *out = &g_gdiinterop;
    return S_OK;
}
static HRESULT WINAPI fac_typo(void *t, void **out)
{
    (void)t;
    if (out)
        *out = NULL;
    return E_NOTIMPL;
}
static HRESULT WINAPI fac_ellipsis(void *t, void *fmt, void **out)
{
    (void)t;
    (void)fmt;
    if (out)
        *out = NULL;
    return E_NOTIMPL;
}
static HRESULT WINAPI fac_text_analyzer(void *t, void **out)
{
    (void)t;
    if (out)
        *out = NULL;
    dwtrace("CreateTextAnalyzer not implemented\n");
    return E_NOTIMPL;
}
static HRESULT WINAPI fac_number_sub(void *t, int method, const WCHAR *loc, BOOL ignore, void **out)
{
    (void)t;
    (void)method;
    (void)loc;
    (void)ignore;
    if (out)
        *out = NULL;
    return E_NOTIMPL;
}
/* ======================================================================== */
/* IDWriteGlyphRunAnalysis: rasterize a glyph run into an alpha texture     */
/* ======================================================================== */
typedef struct {
    void *font_face;
    float em_size;
    uint32_t glyph_count;
    const uint16_t *glyph_indices;
    const float *glyph_advances;
    const dw_glyph_offset *glyph_offsets;
    int is_sideways;
    uint32_t bidi_level;
} dw_glyph_run;

typedef struct {
    double x, y;
} gr_point;
typedef struct {
    gr_point *p;
    int n, cap;
} gr_contour;
typedef struct {
    gr_contour *c;
    int n, cap;
    int cur; /* current contour index */
    dw_face *face;
    double scale;
    const dw_matrix *xf;
    double pen_x, pen_y;
    double base_x, base_y;
    double cur_x, cur_y;
    int open;
} gr_builder;

static double gr_abs(double x) { return x < 0 ? -x : x; }
static int gr_floor(double x)
{
    int i = (int)x;
    return x < (double)i ? i - 1 : i;
}
static int gr_ceil(double x)
{
    int i = (int)x;
    return x > (double)i ? i + 1 : i;
}

static void gr_map(gr_builder *b, double fx, double fy, double *ox, double *oy)
{
    double px = fx * b->scale;
    double py = -fy * b->scale;
    double tx = px, ty = py;
    if (b->xf) {
        tx = (double)b->xf->m11 * px + (double)b->xf->m21 * py + (double)b->xf->dx;
        ty = (double)b->xf->m12 * px + (double)b->xf->m22 * py + (double)b->xf->dy;
    }
    *ox = b->base_x + b->pen_x + tx;
    *oy = b->base_y + b->pen_y + ty;
}

static int gr_add_point(gr_builder *b, double x, double y)
{
    if (b->cur < 0)
        return 0;
    gr_contour *c = &b->c[b->cur];
    if (c->n == c->cap) {
        int nc = c->cap ? c->cap * 2 : 16;
        gr_point *np = realloc(c->p, (size_t)nc * sizeof *np);
        if (!np)
            return 0;
        c->p = np;
        c->cap = nc;
    }
    c->p[c->n].x = x;
    c->p[c->n].y = y;
    c->n++;
    return 1;
}

static void gr_begin(void *ctx, double x, double y)
{
    gr_builder *b = ctx;
    if (b->n == b->cap) {
        int nc = b->cap ? b->cap * 2 : 8;
        gr_contour *ncs = realloc(b->c, (size_t)nc * sizeof *ncs);
        if (!ncs) {
            b->cur = -1;
            return;
        }
        b->c = ncs;
        b->cap = nc;
    }
    b->cur = b->n++;
    memset(&b->c[b->cur], 0, sizeof b->c[b->cur]);
    double ox, oy;
    gr_map(b, x, y, &ox, &oy);
    b->cur_x = ox;
    b->cur_y = oy;
    b->open = 1;
    gr_add_point(b, ox, oy);
}

static void gr_line(void *ctx, double x, double y)
{
    gr_builder *b = ctx;
    double ox, oy;
    gr_map(b, x, y, &ox, &oy);
    b->cur_x = ox;
    b->cur_y = oy;
    gr_add_point(b, ox, oy);
}

static void gr_quad_rec(gr_builder *b, double x0, double y0, double cx, double cy, double x1, double y1,
                        int depth)
{
    double mx = (x0 + x1) * 0.5, my = (y0 + y1) * 0.5;
    if (depth >= 9 || gr_abs(cx - mx) + gr_abs(cy - my) < 0.08) {
        b->cur_x = x1;
        b->cur_y = y1;
        gr_add_point(b, x1, y1);
        return;
    }
    double c0x = (x0 + cx) * 0.5, c0y = (y0 + cy) * 0.5;
    double c1x = (cx + x1) * 0.5, c1y = (cy + y1) * 0.5;
    double qx = (c0x + c1x) * 0.5, qy = (c0y + c1y) * 0.5;
    gr_quad_rec(b, x0, y0, c0x, c0y, qx, qy, depth + 1);
    gr_quad_rec(b, qx, qy, c1x, c1y, x1, y1, depth + 1);
}

static void gr_quad(void *ctx, double cx, double cy, double x, double y)
{
    gr_builder *b = ctx;
    double mx, my;
    gr_map(b, cx, cy, &mx, &my);
    double ex, ey;
    gr_map(b, x, y, &ex, &ey);
    gr_quad_rec(b, b->cur_x, b->cur_y, mx, my, ex, ey, 0);
}

static void gr_end(void *ctx)
{
    gr_builder *b = ctx;
    b->open = 0;
    b->cur = -1;
}

static void gr_builder_free(gr_builder *b)
{
    for (int i = 0; i < b->n; i++)
        free(b->c[i].p);
    free(b->c);
    memset(b, 0, sizeof *b);
    b->cur = -1;
}

/* Build the flattened contours of the run in final pixel coordinates. */
static int gr_build(gr_builder *b, dw_face *face, const dw_glyph_run *run, const dw_matrix *xf, double em,
                    double bx, double by)
{
    memset(b, 0, sizeof *b);
    b->cur = -1;
    b->face = face;
    b->xf = xf;
    b->base_x = bx;
    b->base_y = by;
    aw_ft_face *ft = face_ft(face);
    if (!ft)
        return 0;
    dw_font_metrics fm;
    face_fill_metrics(face, &fm);
    int upem = fm.design_units_per_em ? fm.design_units_per_em : 2048;
    b->scale = em / (double)upem;
    double pen_x = 0, pen_y = 0;
    for (uint32_t i = 0; i < run->glyph_count; i++) {
        uint16_t gid = run->glyph_indices ? run->glyph_indices[i] : 0;
        double adv = 0;
        if (run->glyph_advances)
            adv = run->glyph_advances[i];
        else
            adv = (double)aw_ft_advance_units(ft, gid) * b->scale;
        double ox = run->glyph_offsets ? run->glyph_offsets[i].advance_offset : 0;
        double oy = run->glyph_offsets ? run->glyph_offsets[i].ascender_offset : 0;
        b->pen_x = pen_x + ox;
        b->pen_y = pen_y - oy;
        b->open = 0;
        b->cur = -1;
        aw_ft_path_sink ps = {b, gr_begin, gr_line, gr_quad, gr_end};
        aw_ft_glyph_path(ft, gid, &ps);
        pen_x += adv;
    }
    return 1;
}

static int gr_bounds(gr_builder *b, dw_rect *r)
{
    r->left = r->top = r->right = r->bottom = 0;
    int any = 0;
    double minx = 0, miny = 0, maxx = 0, maxy = 0;
    for (int ci = 0; ci < b->n; ci++) {
        gr_contour *c = &b->c[ci];
        if (c->n < 2)
            continue;
        for (int i = 0; i < c->n; i++) {
            double x = c->p[i].x, y = c->p[i].y;
            if (!any) {
                minx = maxx = x;
                miny = maxy = y;
                any = 1;
            } else {
                if (x < minx) minx = x;
                if (x > maxx) maxx = x;
                if (y < miny) miny = y;
                if (y > maxy) maxy = y;
            }
        }
    }
    if (!any)
        return 0;
    int l = gr_floor(minx - 0.02), t = gr_floor(miny - 0.02);
    int rr = gr_ceil(maxx + 0.02), bb = gr_ceil(maxy + 0.02);
    if (rr <= l || bb <= t)
        return 0;
    r->left = l;
    r->top = t;
    r->right = rr;
    r->bottom = bb;
    return 1;
}

typedef struct {
    double x;
    int dir;
} gr_cross;

static void gr_add_span(float *cov, int left, int width, double xa, double xb, float weight)
{
    if (xb <= xa)
        return;
    double lo = left, hi = left + width;
    if (xb <= lo || xa >= hi)
        return;
    if (xa < lo) xa = lo;
    if (xb > hi) xb = hi;
    int ia = gr_floor(xa), ib = gr_ceil(xb);
    for (int px = ia; px < ib; px++) {
        if (px < left || px >= left + width)
            continue;
        double l = xa > (double)px ? xa : (double)px;
        double r = xb < (double)(px + 1) ? xb : (double)(px + 1);
        if (r > l)
            cov[px - left] += (float)((r - l) * weight);
    }
}

/* Rasterize the contours with 4 vertical sub-scanlines and exact horizontal coverage. */
static int gr_rasterize(gr_builder *b, const dw_rect *bounds, int bpp, int aliased, uint8_t *out)
{
    int left = bounds->left, top = bounds->top, width = bounds->right - bounds->left,
        height = bounds->bottom - bounds->top;
    if (width <= 0 || height <= 0 || width > 8192 || height > 8192)
        return 0;
    float *cov = calloc((size_t)width, sizeof *cov);
    int cap = 128;
    gr_cross *xs = malloc((size_t)cap * sizeof *xs);
    if (!cov || !xs) {
        free(cov);
        free(xs);
        return 0;
    }
    const int SUB = 4;
    for (int py = 0; py < height; py++) {
        memset(cov, 0, (size_t)width * sizeof *cov);
        for (int sy = 0; sy < SUB; sy++) {
            double y = (double)top + py + (sy + 0.5) / SUB;
            int nx = 0;
            for (int ci = 0; ci < b->n; ci++) {
                gr_contour *c = &b->c[ci];
                if (c->n < 2)
                    continue;
                for (int i = 0; i < c->n; i++) {
                    gr_point p0 = c->p[i];
                    gr_point p1 = c->p[(i + 1) % c->n];
                    if (!((p0.y <= y && p1.y > y) || (p1.y <= y && p0.y > y)))
                        continue;
                    double x = p0.x + (y - p0.y) * (p1.x - p0.x) / (p1.y - p0.y);
                    if (nx == cap) {
                        cap *= 2;
                        gr_cross *nxs = realloc(xs, (size_t)cap * sizeof *nxs);
                        if (!nxs) {
                            free(cov);
                            free(xs);
                            return 0;
                        }
                        xs = nxs;
                    }
                    xs[nx].x = x;
                    xs[nx].dir = p1.y > p0.y ? 1 : -1;
                    nx++;
                }
            }
            /* insertion sort by x */
            for (int i = 1; i < nx; i++) {
                gr_cross v = xs[i];
                int j = i - 1;
                while (j >= 0 && xs[j].x > v.x) {
                    xs[j + 1] = xs[j];
                    j--;
                }
                xs[j + 1] = v;
            }
            int wind = 0;
            double prev = 0;
            float w = 1.0f / SUB;
            for (int i = 0; i < nx; i++) {
                if (wind != 0 && xs[i].x > prev)
                    gr_add_span(cov, left, width, prev, xs[i].x, w);
                wind += xs[i].dir;
                prev = xs[i].x;
            }
        }
        uint8_t *dst = out + (size_t)py * width * bpp;
        for (int px = 0; px < width; px++) {
            float c = cov[px];
            if (c < 0) c = 0;
            if (c > 1) c = 1;
            int a = (int)(c * 255.0f + 0.5f);
            if (aliased)
                a = a >= 128 ? 255 : 0;
            if (bpp == 3) {
                dst[px * 3] = (uint8_t)a;
                dst[px * 3 + 1] = (uint8_t)a;
                dst[px * 3 + 2] = (uint8_t)a;
            } else {
                dst[px] = (uint8_t)a;
            }
        }
    }
    free(cov);
    free(xs);
    return 1;
}

typedef struct {
    dw_obj o;
    dw_face *face;
    uint16_t *gids;
    float *advances;
    dw_glyph_offset *offsets;
    int has_advances, has_offsets;
    uint32_t count;
    float em;
    dw_matrix xf;
    int has_xf;
    int rendering_mode, measuring_mode;
    float bx, by;
    int sideways;
} dw_glyph_analysis;

static HRESULT WINAPI gra_qi(void *this_, const dw_guid *riid, void **out)
{
    if (!out)
        return E_POINTER;
    if (guid_eq(riid, &IID_UNKNOWN) || guid_eq(riid, &IID_GLYPHRUNANALYSIS)) {
        *out = this_;
        obj_addref(this_);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI gra_addref(void *t) { return obj_addref(t); }
static ULONG WINAPI gra_release(void *t)
{
    dw_glyph_analysis *a = t;
    if (__atomic_sub_fetch(&a->o.ref, 1, __ATOMIC_ACQ_REL) == 0) {
        if (a->face)
            obj_release((dw_obj *)a->face);
        free(a->gids);
        free(a->advances);
        free(a->offsets);
        free(a);
        return 0;
    }
    return (ULONG)a->o.ref;
}

static int gra_type_bpp(int type)
{
    if (type == 0) /* DWRITE_TEXTURE_ALIASED_1x1 */
        return 1;
    if (type == 1) /* DWRITE_TEXTURE_CLEARTYPE_3x1 */
        return 3;
    return 0;
}

static HRESULT gra_build(dw_glyph_analysis *a, gr_builder *gb, dw_glyph_run *run)
{
    run->font_face = a->face;
    run->em_size = a->em;
    run->glyph_count = a->count;
    run->glyph_indices = a->gids;
    run->glyph_advances = a->has_advances ? a->advances : NULL;
    run->glyph_offsets = a->has_offsets ? a->offsets : NULL;
    run->is_sideways = a->sideways;
    run->bidi_level = 0;
    if (!gr_build(gb, a->face, run, a->has_xf ? &a->xf : NULL, a->em, a->bx, a->by)) {
        memset(gb, 0, sizeof *gb);
        gb->cur = -1;
        return 0;
    }
    return 1;
}

static HRESULT WINAPI gra_bounds_fn(void *t, int type, dw_rect *bounds)
{
    dw_glyph_analysis *a = t;
    if (!bounds)
        return E_POINTER;
    if (!gra_type_bpp(type))
        return E_INVALIDARG;
    bounds->left = bounds->top = bounds->right = bounds->bottom = 0;
    gr_builder gb;
    dw_glyph_run run;
    memset(&run, 0, sizeof run);
    if (!gra_build(a, &gb, &run) || !gr_bounds(&gb, bounds))
        memset(bounds, 0, sizeof *bounds);
    gr_builder_free(&gb);
    return S_OK;
}

static HRESULT WINAPI gra_alpha_fn(void *t, int type, const dw_rect *bounds, uint8_t *values, uint32_t buffer_size)
{
    dw_glyph_analysis *a = t;
    int bpp = gra_type_bpp(type);
    if (!bpp)
        return E_INVALIDARG;
    if (!bounds || (!values && bounds->right > bounds->left && bounds->bottom > bounds->top))
        return E_POINTER;
    int width = bounds->right - bounds->left, height = bounds->bottom - bounds->top;
    if (width <= 0 || height <= 0)
        return S_OK;
    uint64_t need = (uint64_t)width * (uint64_t)height * (uint64_t)bpp;
    if (need > buffer_size || need > 0xffffffffu)
        return E_NOT_SUFFICIENT_BUFFER;
    gr_builder gb;
    dw_glyph_run run;
    memset(&run, 0, sizeof run);
    int ok = gra_build(a, &gb, &run);
    int aliased = a->rendering_mode == 1 /* DWRITE_RENDERING_MODE_ALIASED */;
    int raster = ok && gr_rasterize(&gb, bounds, bpp, aliased, values);
    gr_builder_free(&gb);
    if (!raster)
        memset(values, 0, (size_t)need);
    return S_OK;
}

static HRESULT WINAPI gra_blend_fn(void *t, void *params, float *gamma, float *contrast, float *ct)
{
    (void)t;
    (void)params;
    if (gamma)
        *gamma = 1.8f;
    if (contrast)
        *contrast = 0.5f;
    if (ct)
        *ct = 1.0f;
    return S_OK;
}

static const void *const gra_vtbl[] = {gra_qi, gra_addref, gra_release, gra_bounds_fn, gra_alpha_fn,
                                       gra_blend_fn};

static HRESULT WINAPI fac_glyph_analysis(void *t, const void *run_, float ppd, const void *xf_, int mode,
                                         int measuring, float bx, float by, void **out)
{
    (void)t;
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (!run_)
        return E_INVALIDARG;
    const dw_glyph_run *run = run_;
    if (!run->font_face)
        return E_INVALIDARG;
    if (run->glyph_count && !run->glyph_indices)
        return E_INVALIDARG;
    dw_face *face = run->font_face;
    dw_glyph_analysis *a = calloc(1, sizeof *a);
    if (!a)
        return E_OUTOFMEMORY;
    a->o.vtbl = gra_vtbl;
    a->o.ref = 1;
    a->face = face;
    obj_addref((dw_obj *)face);
    a->count = run->glyph_count;
    a->em = run->em_size * (ppd > 0 ? ppd : 1.0f);
    if (a->count) {
        a->gids = malloc((size_t)a->count * sizeof *a->gids);
        if (!a->gids) {
            gra_release(a);
            return E_OUTOFMEMORY;
        }
        memcpy(a->gids, run->glyph_indices, (size_t)a->count * sizeof *a->gids);
        if (run->glyph_advances) {
            a->advances = malloc((size_t)a->count * sizeof *a->advances);
            if (!a->advances) {
                gra_release(a);
                return E_OUTOFMEMORY;
            }
            memcpy(a->advances, run->glyph_advances, (size_t)a->count * sizeof *a->advances);
            a->has_advances = 1;
        }
        if (run->glyph_offsets) {
            a->offsets = malloc((size_t)a->count * sizeof *a->offsets);
            if (!a->offsets) {
                gra_release(a);
                return E_OUTOFMEMORY;
            }
            memcpy(a->offsets, run->glyph_offsets, (size_t)a->count * sizeof *a->offsets);
            a->has_offsets = 1;
        }
    }
    if (xf_) {
        memcpy(&a->xf, xf_, sizeof a->xf);
        a->has_xf = 1;
    }
    a->rendering_mode = mode;
    a->measuring_mode = measuring;
    a->bx = bx;
    a->by = by;
    a->sideways = run->is_sideways;
    *out = a;
    return S_OK;
}
static HRESULT WINAPI fac_create_gdi_layout(void *t, const WCHAR *s, uint32_t n, void *fmt, float w, float h,
                                            float ppd, const void *xf, BOOL gdi, void **out)
{
    (void)ppd;
    (void)xf;
    (void)gdi;
    return fac_create_layout(t, s, n, fmt, w, h, out);
}
static HRESULT WINAPI fac_register_loader(void *t, void *l) { (void)t; (void)l; return S_OK; }
static HRESULT WINAPI fac_unregister_loader(void *t, void *l) { (void)t; (void)l; return S_OK; }

static const void *const fac_vtbl[] = {
    fac_qi, fac_addref, fac_release, fac_sys_fonts, fac_create_custom_collection, fac_register_loader,
    fac_unregister_loader, fac_create_font_file, fac_create_custom_file, fac_create_font_face,
    fac_rendering_params, fac_monitor_params, fac_custom_rendering_params, fac_register_loader,
    fac_unregister_loader, fac_create_text_format, fac_typo, fac_gdi_interop, fac_create_layout,
    fac_create_gdi_layout, fac_ellipsis, fac_text_analyzer, fac_number_sub, fac_glyph_analysis,
};

/* ======================================================================== */
/* Exported entry points                                                      */
/* ======================================================================== */
API(dwrite, HRESULT, DWriteCreateFactory, (int factory_type, const dw_guid *iid, void **out))
{
    if (!out || !iid)
        return E_INVALIDARG;
    *out = NULL;
    const char *t = getenv("ANYWIN_DWRITE_TRACE");
    if (t && *t && *t != '0')
        dw_trace_on = 1;
    ensure_fonts();
    if (!g_system_collection.o.vtbl)
        g_system_collection.o.vtbl = coll_vtbl; /* defined below; completed by the end of this file */
    if (!guid_eq(iid, &IID_FACTORY) && !guid_eq(iid, &IID_FACTORY1))
        return E_NOINTERFACE;
    g_shared_factory.o.vtbl = fac_vtbl;
    if (factory_type == 0) {
        obj_addref((dw_obj *)&g_shared_factory);
        *out = &g_shared_factory;
    } else {
        dw_factory *f = calloc(1, sizeof *f);
        if (!f)
            return E_OUTOFMEMORY;
        f->o.vtbl = fac_vtbl;
        f->o.ref = 1;
        *out = f;
    }
    return S_OK;
}

/* ======================================================================== */
/* Initializers for the shared objects whose vtables contain forward          */
/* references (kept at the end so every function is declared above).          */
/* ======================================================================== */
