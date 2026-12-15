/* DirectWrite: system-information and glyph-run analysis through the runtime's dwrite.dll.
 * Built and run by tests/dwrite_custom.sh with tests/probe_both.sh; prints "done fails=N". */
#include <windows.h>
#include <dwrite.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
static void check(int ok, const char *what)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        fails++;
}

static const GUID iid_dwrite_factory = {0xb859ee5a, 0xd838, 0x4b5b, {0xa2, 0xe8, 0x1a, 0xdc, 0x7d, 0x93, 0xdb, 0x48}};
static const GUID iid_local_font_loader = {0xb2d9f3ec, 0xc9fe, 0x4a11, {0xa2, 0xec, 0xd8, 0x62, 0x08, 0xf7, 0xc0, 0xa2}};

/* ---- a font file loader/stream/enumerator/collection loader supplied by this program ---- */
typedef struct {
    IDWriteFontFileLoader iface;
    LONG ref;
    const unsigned char *bytes;
    UINT32 size;
} TestLoader;

typedef struct {
    IDWriteFontFileStream iface;
    LONG ref;
    const unsigned char *bytes;
    UINT32 size;
} TestStream;

typedef struct {
    IDWriteFontCollectionLoader iface;
    LONG ref;
    TestLoader *loader;
    IDWriteFontFile **files;
    UINT32 count, index;
} TestCollLoader;

typedef struct {
    IDWriteFontFileEnumerator iface;
    LONG ref;
    IDWriteFactory *factory;
    TestLoader *loader;
    IDWriteFontFile *current;
    int served;
} TestEnum;

static HRESULT STDMETHODCALLTYPE stream_qi(IDWriteFontFileStream *This, REFIID riid, void **out)
{
    (void)riid;
    if (!out)
        return E_POINTER;
    *out = This;
    This->lpVtbl->AddRef(This);
    return S_OK;
}
static ULONG STDMETHODCALLTYPE stream_addref(IDWriteFontFileStream *This)
{
    TestStream *s = (TestStream *)This;
    return (ULONG)InterlockedIncrement(&s->ref);
}
static ULONG STDMETHODCALLTYPE stream_release(IDWriteFontFileStream *This)
{
    TestStream *s = (TestStream *)This;
    LONG r = InterlockedDecrement(&s->ref);
    if (!r)
        free(s);
    return (ULONG)r;
}
static HRESULT STDMETHODCALLTYPE stream_read(IDWriteFontFileStream *This, const void **frag, UINT64 offset,
                                             UINT64 size, void **ctx)
{
    TestStream *s = (TestStream *)This;
    if (!frag || !ctx)
        return E_POINTER;
    if (offset > s->size || size > s->size - offset)
        return E_FAIL;
    *frag = s->bytes + offset;
    *ctx = NULL;
    return S_OK;
}
static void STDMETHODCALLTYPE stream_relfrag(IDWriteFontFileStream *This, void *ctx)
{
    (void)This;
    (void)ctx;
}
static HRESULT STDMETHODCALLTYPE stream_size(IDWriteFontFileStream *This, UINT64 *size)
{
    if (!size)
        return E_POINTER;
    *size = ((TestStream *)This)->size;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE stream_mtime(IDWriteFontFileStream *This, UINT64 *mt)
{
    (void)This;
    if (!mt)
        return E_POINTER;
    *mt = 0;
    return S_OK;
}

static IDWriteFontFileStreamVtbl stream_vtbl = {stream_qi, stream_addref, stream_release,
                                                       stream_read, stream_relfrag, stream_size, stream_mtime};

static HRESULT STDMETHODCALLTYPE loader_qi(IDWriteFontFileLoader *This, REFIID riid, void **out)
{
    (void)riid;
    if (!out)
        return E_POINTER;
    *out = This;
    This->lpVtbl->AddRef(This);
    return S_OK;
}
static ULONG STDMETHODCALLTYPE loader_addref(IDWriteFontFileLoader *This)
{
    TestLoader *l = (TestLoader *)This;
    return (ULONG)InterlockedIncrement(&l->ref);
}
static ULONG STDMETHODCALLTYPE loader_release(IDWriteFontFileLoader *This)
{
    TestLoader *l = (TestLoader *)This;
    LONG r = InterlockedDecrement(&l->ref);
    if (!r)
        free(l);
    return (ULONG)r;
}
static HRESULT STDMETHODCALLTYPE loader_stream(IDWriteFontFileLoader *This, const void *key, UINT32 key_size,
                                               IDWriteFontFileStream **out)
{
    TestLoader *l = (TestLoader *)This;
    (void)key;
    (void)key_size;
    if (!out)
        return E_POINTER;
    TestStream *s = calloc(1, sizeof *s);
    if (!s)
        return E_OUTOFMEMORY;
    s->iface.lpVtbl = &stream_vtbl;
    s->ref = 1;
    s->bytes = l->bytes;
    s->size = l->size;
    *out = &s->iface;
    return S_OK;
}

static IDWriteFontFileLoaderVtbl loader_vtbl = {loader_qi, loader_addref, loader_release, loader_stream};

static HRESULT STDMETHODCALLTYPE enum_qi(IDWriteFontFileEnumerator *This, REFIID riid, void **out)
{
    (void)riid;
    if (!out)
        return E_POINTER;
    *out = This;
    This->lpVtbl->AddRef(This);
    return S_OK;
}
static ULONG STDMETHODCALLTYPE enum_addref(IDWriteFontFileEnumerator *This)
{
    TestEnum *e = (TestEnum *)This;
    return (ULONG)InterlockedIncrement(&e->ref);
}
static ULONG STDMETHODCALLTYPE enum_release(IDWriteFontFileEnumerator *This)
{
    TestEnum *e = (TestEnum *)This;
    LONG r = InterlockedDecrement(&e->ref);
    if (!r) {
        if (e->current)
            e->current->lpVtbl->Release(e->current);
        if (e->factory)
            e->factory->lpVtbl->Release(e->factory);
        if (e->loader)
            e->loader->iface.lpVtbl->Release(&e->loader->iface);
        free(e);
    }
    return (ULONG)r;
}
static HRESULT STDMETHODCALLTYPE enum_move(IDWriteFontFileEnumerator *This, WINBOOL *has)
{
    TestEnum *e = (TestEnum *)This;
    if (!has)
        return E_POINTER;
    *has = FALSE;
    if (e->served)
        return S_OK;
    e->served = 1;
    UINT32 dummy = 0;
    HRESULT hr = e->factory->lpVtbl->CreateCustomFontFileReference(
        e->factory, &dummy, sizeof dummy, &e->loader->iface, &e->current);
    if (hr < 0)
        return hr;
    *has = TRUE;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE enum_current(IDWriteFontFileEnumerator *This, IDWriteFontFile **file)
{
    TestEnum *e = (TestEnum *)This;
    if (!file)
        return E_POINTER;
    if (!e->current) {
        *file = NULL;
        return E_FAIL;
    }
    e->current->lpVtbl->AddRef(e->current);
    *file = e->current;
    return S_OK;
}

static IDWriteFontFileEnumeratorVtbl enum_vtbl = {enum_qi, enum_addref, enum_release, enum_move,
                                                          enum_current};

static HRESULT STDMETHODCALLTYPE cl_qi(IDWriteFontCollectionLoader *This, REFIID riid, void **out)
{
    (void)riid;
    if (!out)
        return E_POINTER;
    *out = This;
    This->lpVtbl->AddRef(This);
    return S_OK;
}
static ULONG STDMETHODCALLTYPE cl_addref(IDWriteFontCollectionLoader *This)
{
    TestCollLoader *c = (TestCollLoader *)This;
    return (ULONG)InterlockedIncrement(&c->ref);
}
static ULONG STDMETHODCALLTYPE cl_release(IDWriteFontCollectionLoader *This)
{
    TestCollLoader *c = (TestCollLoader *)This;
    LONG r = InterlockedDecrement(&c->ref);
    if (!r)
        free(c);
    return (ULONG)r;
}
static HRESULT STDMETHODCALLTYPE cl_create_enum(IDWriteFontCollectionLoader *This, IDWriteFactory *factory,
                                                 const void *key, UINT32 key_size,
                                                 IDWriteFontFileEnumerator **out)
{
    TestCollLoader *c = (TestCollLoader *)This;
    (void)key;
    (void)key_size;
    if (!out)
        return E_POINTER;
    TestEnum *e = calloc(1, sizeof *e);
    if (!e)
        return E_OUTOFMEMORY;
    e->iface.lpVtbl = &enum_vtbl;
    e->ref = 1;
    e->factory = factory;
    factory->lpVtbl->AddRef(factory);
    e->loader = c->loader;
    e->loader->iface.lpVtbl->AddRef(&e->loader->iface);
    *out = &e->iface;
    return S_OK;
}

static IDWriteFontCollectionLoaderVtbl cl_vtbl = {cl_qi, cl_addref, cl_release, cl_create_enum};

/* find a system TrueType font with an outline for 'A', read its bytes through the system
 * loader, and exercise the local font file loader's path/time methods on the same key */
static int load_system_ttf(IDWriteFactory *factory, unsigned char **bytes_out, UINT32 *size_out)
{
    IDWriteFontCollection *sys = NULL;
    if (factory->lpVtbl->GetSystemFontCollection(factory, &sys, FALSE) < 0 || !sys)
        return 0;
    UINT32 nfam = sys->lpVtbl->GetFontFamilyCount(sys);
    check(nfam > 0, "system font collection has families");
    int found = 0;
    for (UINT32 fi = 0; fi < nfam && fi < 200 && !found; fi++) {
        IDWriteFontFamily *family = NULL;
        if (sys->lpVtbl->GetFontFamily(sys, fi, &family) < 0 || !family)
            continue;
        UINT32 nfonts = family->lpVtbl->GetFontCount(family);
        for (UINT32 fj = 0; fj < nfonts && !found; fj++) {
            IDWriteFont *font = NULL;
            if (family->lpVtbl->GetFont(family, fj, &font) < 0 || !font)
                continue;
            IDWriteFontFace *face = NULL;
            if (font->lpVtbl->CreateFontFace(font, &face) >= 0 && face) {
                UINT32 ch = 'A';
                UINT16 gid = 0;
                face->lpVtbl->GetGlyphIndices(face, &ch, 1, &gid);
                UINT32 nfiles = 0;
                face->lpVtbl->GetFiles(face, &nfiles, NULL);
                IDWriteFontFile *file = NULL;
                if (gid && nfiles == 1) {
                    nfiles = 1;
                    face->lpVtbl->GetFiles(face, &nfiles, &file);
                }
                if (file) {
                    const void *key = NULL;
                    UINT32 key_size = 0;
                    file->lpVtbl->GetReferenceKey(file, &key, &key_size);
                    IDWriteFontFileLoader *loader = NULL;
                    IDWriteFontFileStream *stream = NULL;
                    if (key && file->lpVtbl->GetLoader(file, &loader) >= 0 && loader &&
                        loader->lpVtbl->CreateStreamFromKey(loader, key, key_size, &stream) >= 0 && stream) {
                        UINT64 sz = 0;
                        stream->lpVtbl->GetFileSize(stream, &sz);
                        if (sz > 12 && sz < 64 * 1024 * 1024) {
                            unsigned char *b = malloc((size_t)sz);
                            UINT64 off = 0;
                            int ok = b != NULL;
                            while (ok && off < sz) {
                                const void *frag = NULL;
                                void *ctx = NULL;
                                UINT64 chunk = sz - off > 65536 ? 65536 : sz - off;
                                if (stream->lpVtbl->ReadFileFragment(stream, &frag, off, chunk, &ctx) < 0 || !frag)
                                    ok = 0;
                                else {
                                    memcpy(b + off, frag, (size_t)chunk);
                                    stream->lpVtbl->ReleaseFileFragment(stream, ctx);
                                    off += chunk;
                                }
                            }
                            if (ok && ((b[0] == 0 && b[1] == 1 && b[2] == 0 && b[3] == 0) ||
                                       !memcmp(b, "true", 4))) {
                                /* the local loader: path length, path text and last write time */
                                IDWriteLocalFontFileLoader *local = NULL;
                                if (loader->lpVtbl->QueryInterface(loader, &iid_local_font_loader, (void **)&local) >= 0 &&
                                    local) {
                                    UINT32 plen = 0;
                                    HRESULT hr = local->lpVtbl->GetFilePathLengthFromKey(local, key, key_size, &plen);
                                    check(hr >= 0 && plen > 0, "local font loader: GetFilePathLengthFromKey");
                                    WCHAR *path = calloc((size_t)plen + 2, sizeof(WCHAR));
                                    hr = path ? local->lpVtbl->GetFilePathFromKey(local, key, key_size, path, plen + 1)
                                              : E_OUTOFMEMORY;
                                    check(hr >= 0 && path && ((key_size / sizeof(WCHAR)) == plen + 1) &&
                                              !memcmp(path, key, key_size),
                                          "local font loader: GetFilePathFromKey returns the key path");
                                    FILETIME ft;
                                    memset(&ft, 0, sizeof ft);
                                    hr = local->lpVtbl->GetLastWriteTimeFromKey(local, key, key_size, &ft);
                                    check(hr >= 0 && (ft.dwLowDateTime || ft.dwHighDateTime),
                                          "local font loader: GetLastWriteTimeFromKey");
                                    free(path);
                                    local->lpVtbl->Release(local);
                                } else {
                                    check(0, "local font loader: QueryInterface");
                                }
                                *bytes_out = b;
                                *size_out = (UINT32)sz;
                                found = 1;
                            } else
                                free(b);
                        }
                    }
                    if (stream)
                        stream->lpVtbl->Release(stream);
                    if (loader)
                        loader->lpVtbl->Release(loader);
                    file->lpVtbl->Release(file);
                }
                face->lpVtbl->Release(face);
            }
            font->lpVtbl->Release(font);
        }
        family->lpVtbl->Release(family);
    }
    sys->lpVtbl->Release(sys);
    return found;
}

int main(void)
{
    IDWriteFactory *factory = NULL;
    HRESULT hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, &iid_dwrite_factory, (IUnknown **)&factory);
    check(hr >= 0 && factory != NULL, "DWriteCreateFactory");
    if (!factory)
        goto done;

    unsigned char *font_bytes = NULL;
    UINT32 font_size = 0;
    if (!load_system_ttf(factory, &font_bytes, &font_size))
        check(0, "found a system TrueType font");

    if (font_bytes) {
        TestLoader *loader = calloc(1, sizeof *loader);
        if (!loader)
            goto done;
        loader->iface.lpVtbl = &loader_vtbl;
        loader->ref = 1;
        loader->bytes = font_bytes;
        loader->size = font_size;

        TestCollLoader *cl = calloc(1, sizeof *cl);
        if (!cl)
            goto done;
        cl->iface.lpVtbl = &cl_vtbl;
        cl->ref = 1;
        cl->loader = loader;
        loader->iface.lpVtbl->AddRef(&loader->iface);

        IDWriteFontCollection *custom = NULL;
        hr = factory->lpVtbl->CreateCustomFontCollection(factory, &cl->iface, NULL, 0, &custom);
        check(hr >= 0 && custom != NULL, "CreateCustomFontCollection with a program loader");
        if (custom) {
            UINT32 fams = custom->lpVtbl->GetFontFamilyCount(custom);
            check(fams >= 1, "custom collection has a family");
            IDWriteFontFamily *cfam = NULL;
            if (fams && custom->lpVtbl->GetFontFamily(custom, 0, &cfam) >= 0 && cfam) {
                UINT32 nf = cfam->lpVtbl->GetFontCount(cfam);
                check(nf >= 1, "custom family has a font");
                IDWriteFont *cfont = NULL;
                if (nf && cfam->lpVtbl->GetFont(cfam, 0, &cfont) >= 0 && cfont) {
                    IDWriteFontFace *cface = NULL;
                    hr = cfont->lpVtbl->CreateFontFace(cfont, &cface);
                    check(hr >= 0 && cface != NULL, "CreateFontFace on a custom collection font");
                    if (cface) {
                        DWRITE_FONT_METRICS fm;
                        memset(&fm, 0, sizeof fm);
                        cface->lpVtbl->GetMetrics(cface, &fm);
                        check(fm.designUnitsPerEm > 0 && fm.ascent > 0, "custom face metrics");
                        UINT32 ch = 'A';
                        UINT16 gid = 0;
                        hr = cface->lpVtbl->GetGlyphIndices(cface, &ch, 1, &gid);
                        check(hr >= 0 && gid != 0, "custom face maps 'A' to a glyph");

                        DWRITE_GLYPH_RUN run;
                        memset(&run, 0, sizeof run);
                        FLOAT advance = 0;
                        DWRITE_GLYPH_OFFSET off = {0, 0};
                        run.fontFace = cface;
                        run.fontEmSize = 32.0f;
                        run.glyphCount = 1;
                        run.glyphIndices = &gid;
                        run.glyphAdvances = &advance;
                        run.glyphOffsets = &off;
                        IDWriteGlyphRunAnalysis *gra = NULL;
                        hr = factory->lpVtbl->CreateGlyphRunAnalysis(
                            factory, &run, 1.0f, NULL, DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC,
                            DWRITE_MEASURING_MODE_NATURAL, 0.0f, 0.0f, &gra);
                        check(hr >= 0 && gra != NULL, "CreateGlyphRunAnalysis");
                        if (gra) {
                            RECT rc;
                            memset(&rc, 0, sizeof rc);
                            hr = gra->lpVtbl->GetAlphaTextureBounds(gra, DWRITE_TEXTURE_CLEARTYPE_3x1, &rc);
                            int w = (int)(rc.right - rc.left), h = (int)(rc.bottom - rc.top);
                            check(hr >= 0 && w > 0 && h > 0 && w < 512 && h < 512,
                                  "GetAlphaTextureBounds returns a glyph rectangle");
                            if (w > 0 && h > 0 && w < 512 && h < 512) {
                                UINT32 size = (UINT32)(w * h * 3);
                                unsigned char *alpha = calloc(1, size);
                                hr = alpha ? gra->lpVtbl->CreateAlphaTexture(
                                                 gra, DWRITE_TEXTURE_CLEARTYPE_3x1, &rc, alpha, size)
                                           : E_OUTOFMEMORY;
                                int nonzero = 0;
                                if (hr >= 0 && alpha)
                                    for (UINT32 i = 0; i < size; i++)
                                        if (alpha[i])
                                            nonzero++;
                                check(hr >= 0 && nonzero > 0, "CreateAlphaTexture rasterizes the glyph");
                                free(alpha);
                            }
                            FLOAT gamma = 0, contrast = 0, ct = 0;
                            hr = gra->lpVtbl->GetAlphaBlendParams(gra, NULL, &gamma, &contrast, &ct);
                            check(hr >= 0 && gamma > 0 && contrast >= 0, "GetAlphaBlendParams");
                            gra->lpVtbl->Release(gra);
                        }
                        cface->lpVtbl->Release(cface);
                    }
                    cfont->lpVtbl->Release(cfont);
                }
                cfam->lpVtbl->Release(cfam);
            }
            custom->lpVtbl->Release(custom);
        }

        IDWriteFontFile *file = NULL;
        UINT32 dummy = 0;
        hr = factory->lpVtbl->CreateCustomFontFileReference(factory, &dummy, sizeof dummy, &loader->iface, &file);
        check(hr >= 0 && file != NULL, "CreateCustomFontFileReference");
        if (file) {
            IDWriteFontFace *face = NULL;
            hr = factory->lpVtbl->CreateFontFace(factory, DWRITE_FONT_FACE_TYPE_TRUETYPE, 1, &file, 0,
                                                 DWRITE_FONT_SIMULATIONS_NONE, &face);
            check(hr >= 0 && face != NULL, "CreateFontFace from a custom font file");
            if (face) {
                DWRITE_FONT_METRICS fm;
                memset(&fm, 0, sizeof fm);
                face->lpVtbl->GetMetrics(face, &fm);
                check(fm.designUnitsPerEm > 0, "custom font file face metrics");
                face->lpVtbl->Release(face);
            }
            file->lpVtbl->Release(file);
        }

        cl->iface.lpVtbl->Release(&cl->iface);
        loader->iface.lpVtbl->Release(&loader->iface);
        free(font_bytes);
    }

done:
    if (factory)
        factory->lpVtbl->Release(factory);
    printf("done fails=%d\n", fails);
    return fails ? 1 : 0;
}
