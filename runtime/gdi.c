/* anywin GDI core (S4): handle table, stock objects, DCs and their state, fonts/pens/brushes,
 * clip regions and HRGN objects.  Drawing lives in gdi_draw.c and drawtext.c.
 *
 * Handles are (type << 24) | (slot + 1): non-zero, 32 bit, with the object type checked on every
 * lookup.  Objects selected into a DC are reference counted; DeleteObject on a selected object
 * dooms it and the memory is released when the last selection is dropped. */
#include "gdi_int.h"

#define GDI_MAX_STOCK 32

static gdi_obj **slots;
static uint32_t nslots, capslots;
static uint32_t objs_live, objs_peak; /* GDI objects alive now and the high-water mark (GetGuiResources) */
static HGDIOBJ stock_tab[GDI_MAX_STOCK];

static void set_err(DWORD e) { aw_set_last_error(e); }

static HGDIOBJ obj_handle(const gdi_obj *o)
{
    return (HGDIOBJ)(uintptr_t)(((uint32_t)o->type << 24) | (uint32_t)(o->slot + 1));
}

gdi_obj *gdi_get(HGDIOBJ h, int type)
{
    uint32_t v = (uint32_t)(uintptr_t)h;
    uint32_t idx = v & 0x00FFFFFFu;
    int t = (int)(v >> 24);
    if (!idx || idx > nslots)
        return NULL;
    gdi_obj *o = slots[idx - 1];
    if (!o || o->type != t)
        return NULL;
    if (type && t != type)
        return NULL;
    if (t == GDI_OBJ_BITMAP && o->u.bmp->copy)
        surface_copy_in(o->u.bmp);
    return o;
}

unsigned aw_geom_gen = 1;
void (*aw_live_dc_refresh)(HDC hdc, HWND hwnd);

gdi_dc *gdi_get_dc(HDC h)
{
    gdi_obj *o = gdi_get(h, 0);
    if (!o || (o->type != GDI_OBJ_DC && o->type != GDI_OBJ_MEMDC))
        return NULL;
    gdi_dc *d = o->u.dc;
    if (d->live && d->gen != aw_geom_gen) {
        d->gen = aw_geom_gen;
        if (aw_live_dc_refresh)
            aw_live_dc_refresh(h, d->hwnd);
    }
    if (d->surf && d->surf->copy)
        surface_copy_in(d->surf);
    return d;
}

void gdi_window_dc_set_live(HDC hdc)
{
    gdi_obj *o = gdi_get(hdc, 0);
    if (o && o->type == GDI_OBJ_DC) {
        o->u.dc->live = 1;
        o->u.dc->gen = aw_geom_gen;
    }
}

void gdi_window_dc_reset(HDC hdc, int org_x, int org_y, const aw_region *vis)
{
    gdi_obj *o = gdi_get(hdc, 0);
    if (!o || o->type != GDI_OBJ_DC)
        return;
    gdi_dc *d = o->u.dc;
    rgn_copy(&d->vis, vis);
    d->vx += org_x - d->org_x; /* the program's viewport origin stays */
    d->vy += org_y - d->org_y;
    d->org_x = org_x;
    d->org_y = org_y;
    gdi_clip_update(d);
}

static gdi_obj *obj_new(int type)
{
    uint32_t i = 0;
    while (i < nslots && slots[i])
        i++;
    if (i == nslots) {
        if (nslots == capslots) {
            uint32_t nc = capslots ? capslots * 2 : 64;
            gdi_obj **p = realloc(slots, sizeof *p * nc);
            if (!p)
                aw_fatal("gdi: out of memory");
            slots = p;
            capslots = nc;
        }
        slots[nslots++] = NULL;
    }
    gdi_obj *o = calloc(1, sizeof *o);
    if (!o)
        aw_fatal("gdi: out of memory");
    o->type = type;
    o->slot = (int)i;
    slots[i] = o;
    if (++objs_live > objs_peak)
        objs_peak = objs_live;
    return o;
}

/* releases the object's payload and its table slot (DCs: see dc_delete) */
static void obj_free(gdi_obj *o)
{
    switch (o->type) {
    case GDI_OBJ_BITMAP:
        surface_free(o->u.bmp);
        break;
    case GDI_OBJ_REGION:
        rgn_free(&o->u.rgn);
        break;
    case GDI_OBJ_PAL:
        free(o->u.pal.e);
        break;
    case GDI_OBJ_BRUSH:
        surface_free(o->u.brush.pat);
        break;
    default:
        break;
    }
    free(o->ext);
    slots[o->slot] = NULL;
    objs_live--;
    free(o);
}

void gdi_object_counts(uint32_t *live, uint32_t *peak)
{
    *live = objs_live;
    *peak = objs_peak;
}

gdi_obj *gdi_alloc_obj(int type) { return obj_new(type); }
HGDIOBJ gdi_obj_handle(const gdi_obj *o) { return obj_handle(o); }

static void select_ref(HGDIOBJ h)
{
    gdi_obj *o = gdi_get(h, 0);
    if (o)
        o->selcount++;
}

static void deselect_ref(HGDIOBJ h)
{
    gdi_obj *o = gdi_get(h, 0);
    if (!o)
        return;
    if (o->selcount > 0)
        o->selcount--;
    if (o->selcount == 0 && o->doomed && !o->stock)
        obj_free(o);
}

void gdi_ref_select(HGDIOBJ h) { select_ref(h); }
void gdi_ref_deselect(HGDIOBJ h) { deselect_ref(h); }

/* ---------------------------------------------------------------------- */
/* stock objects                                                           */
/* ---------------------------------------------------------------------- */

/* the LOGFONT a font object reports (GetObject): the parameters it was created with */
static aw_logfontw *make_logfont(const char *face, int height, int width, int esc, int orient, int weight,
                                 int italic, int underline, int strikeout, int charset, int outprec,
                                 int clipprec, int quality, int pitch)
{
    aw_logfontw *lf = calloc(1, sizeof *lf);
    if (!lf)
        aw_fatal("gdi: out of memory");
    lf->lfHeight = height;
    lf->lfWidth = width;
    lf->lfEscapement = esc;
    lf->lfOrientation = orient;
    lf->lfWeight = weight;
    lf->lfItalic = (BYTE)italic;
    lf->lfUnderline = (BYTE)underline;
    lf->lfStrikeOut = (BYTE)strikeout;
    lf->lfCharSet = (BYTE)charset;
    lf->lfOutPrecision = (BYTE)outprec;
    lf->lfClipPrecision = (BYTE)clipprec;
    lf->lfQuality = (BYTE)quality;
    lf->lfPitchAndFamily = (BYTE)pitch;
    if (face) {
        WCHAR *w = aw_u2w(face, -1);
        for (int i = 0; w && i < 31 && w[i]; i++)
            lf->lfFaceName[i] = w[i];
        free(w);
    }
    return lf;
}

static void stock_font(gdi_obj *o, int id)
{
    const char *face;
    int h;
    switch (id) {
    case AW_STOCK_OEM_FIXED_FONT:
    case AW_STOCK_ANSI_FIXED_FONT:
    case AW_STOCK_SYSTEM_FIXED_FONT:
        face = "Courier New", h = -13;
        break;
    case AW_STOCK_ANSI_VAR_FONT:
    case AW_STOCK_SYSTEM_FONT:
        face = "MS Shell Dlg", h = -11;
        break;
    default: /* DEVICE_DEFAULT_FONT, DEFAULT_GUI_FONT */
        face = "Segoe UI", h = -12;
        break;
    }
    o->u.font = font_open(face, h, 0, 400, 0, 0, 0);
    o->ext = make_logfont(face, h, 0, 0, 0, 400, 0, 0, 0, 1 /* DEFAULT_CHARSET */, 0, 0, 0, 0);
}

/* the 20 static colours of the default palette (Windows order) */
static const aw_palentry default_pal[20] = {
    {0, 0, 0, 0},       {0x80, 0, 0, 0},    {0, 0x80, 0, 0},       {0x80, 0x80, 0, 0},    {0, 0, 0x80, 0},
    {0x80, 0, 0x80, 0}, {0, 0x80, 0x80, 0}, {0xC0, 0xC0, 0xC0, 0}, {0xC0, 0xDC, 0xC0, 0}, {0xA6, 0xCA, 0xF0, 0},
    {0xFF, 0xFB, 0xF0, 0}, {0xA0, 0xA0, 0xA4, 0}, {0x80, 0x80, 0x80, 0}, {0xFF, 0, 0, 0}, {0, 0xFF, 0, 0},
    {0xFF, 0xFF, 0, 0}, {0, 0, 0xFF, 0},  {0xFF, 0, 0xFF, 0},    {0, 0xFF, 0xFF, 0},    {0xFF, 0xFF, 0xFF, 0},
};

HGDIOBJ gdi_stock(int id)
{
    if (id < 0 || id >= GDI_MAX_STOCK)
        return NULL;
    if (stock_tab[id])
        return stock_tab[id];
    gdi_obj *o = NULL;
    switch (id) {
    case AW_STOCK_WHITE_BRUSH:
    case 1:
    case 2:
    case 3:
    case AW_STOCK_BLACK_BRUSH:
        o = obj_new(GDI_OBJ_BRUSH);
        o->u.brush.style = BS_SOLID;
        o->u.brush.color = id == AW_STOCK_WHITE_BRUSH ? 0x00FFFFFFu
                           : id == 1                  ? 0x00C0C0C0u
                           : id == 2                  ? 0x00808080u
                           : id == 3                  ? 0x00404040u
                                                      : 0u;
        break;
    case AW_STOCK_NULL_BRUSH:
        o = obj_new(GDI_OBJ_BRUSH);
        o->u.brush.style = BS_NULL;
        break;
    case AW_STOCK_WHITE_PEN:
    case AW_STOCK_BLACK_PEN:
        o = obj_new(GDI_OBJ_PEN);
        o->u.pen.style = PS_SOLID;
        o->u.pen.width = 1;
        o->u.pen.color = id == AW_STOCK_WHITE_PEN ? 0x00FFFFFFu : 0u;
        break;
    case AW_STOCK_NULL_PEN:
        o = obj_new(GDI_OBJ_PEN);
        o->u.pen.style = PS_NULL;
        o->u.pen.width = 1;
        break;
    case AW_STOCK_DC_BRUSH: /* colour comes from the DC (SetDCBrushColor state) */
        o = obj_new(GDI_OBJ_BRUSH);
        o->u.brush.style = BS_SOLID;
        break;
    case AW_STOCK_DC_PEN:
        o = obj_new(GDI_OBJ_PEN);
        o->u.pen.style = PS_SOLID;
        o->u.pen.width = 1;
        break;
    case AW_STOCK_OEM_FIXED_FONT:
    case AW_STOCK_ANSI_FIXED_FONT:
    case AW_STOCK_ANSI_VAR_FONT:
    case AW_STOCK_SYSTEM_FONT:
    case AW_STOCK_DEVICE_DEFAULT_FONT:
    case AW_STOCK_SYSTEM_FIXED_FONT:
    case AW_STOCK_DEFAULT_GUI_FONT:
        o = obj_new(GDI_OBJ_FONT);
        stock_font(o, id);
        break;
    case AW_STOCK_DEFAULT_PALETTE:
        o = obj_new(GDI_OBJ_PAL);
        o->u.pal.n = 20;
        o->u.pal.e = malloc(sizeof default_pal);
        if (!o->u.pal.e)
            aw_fatal("gdi: out of memory");
        memcpy(o->u.pal.e, default_pal, sizeof default_pal);
        break;
    default:
        return NULL;
    }
    o->stock = id + 1;
    stock_tab[id] = obj_handle(o);
    return stock_tab[id];
}

aw_font *gdi_default_font(void)
{
    gdi_obj *f = gdi_get(gdi_stock(AW_STOCK_DEFAULT_GUI_FONT), GDI_OBJ_FONT);
    return f ? f->u.font : NULL;
}

/* ---------------------------------------------------------------------- */
/* DC services used by gdi_draw.c / drawtext.c                             */
/* ---------------------------------------------------------------------- */

void gdi_map(const gdi_dc *d, int lx, int ly, int *dx, int *dy)
{
    *dx = lx - d->wx + d->vx;
    *dy = ly - d->wy + d->vy;
}

void gdi_map_rect(const gdi_dc *d, const RECT *lr, RECT *dr)
{
    gdi_map(d, lr->left, lr->top, &dr->left, &dr->top);
    gdi_map(d, lr->right, lr->bottom, &dr->right, &dr->bottom);
}

void gdi_unmap(const gdi_dc *d, int dx, int dy, int *lx, int *ly)
{
    *lx = dx - d->vx + d->wx;
    *ly = dy - d->vy + d->wy;
}

void gdi_clip_update(gdi_dc *d)
{
    rgn_copy(&d->clip, &d->vis);
    if (d->has_app) {
        aw_region a;
        rgn_init(&a);
        rgn_copy(&a, &d->app);
        rgn_offset(&a, d->org_x, d->org_y);
        rgn_intersect(&d->clip, &a);
        rgn_free(&a);
    }
    rgn_bbox(&d->clip, &d->cb);
}

void gdi_mark(gdi_dc *d, const RECT *dev) { surface_mark_dirty(d->surf, dev); }

COLORREF gdi_pen_color(const gdi_dc *d, const gdi_obj *pen)
{
    return pen->stock == AW_STOCK_DC_PEN + 1 ? d->dc_pen : pen->u.pen.color;
}

int gdi_brush_color(const gdi_dc *d, HGDIOBJ h, COLORREF *out)
{
    uintptr_t v = (uintptr_t)h;
    if (v >= 1 && v <= 31) { /* (HBRUSH)(COLOR_xxx + 1): system colour brush */
        *out = aw_syscolor((int)v - 1);
        return 1;
    }
    gdi_obj *o = gdi_get(h, GDI_OBJ_BRUSH);
    if (!o)
        return -1;
    if (o->stock == AW_STOCK_DC_BRUSH + 1) {
        *out = d->dc_brush;
        return 1;
    }
    if (o->u.brush.style == BS_NULL)
        return 0;
    *out = o->u.brush.color; /* a hatched brush answers with its foreground colour */
    return 1;
}

/* HS_HORIZONTAL .. HS_DIAGCROSS, 8x8, bit 7 = leftmost pixel (the Windows patterns) */
static const uint8_t hatch_bits[6][8] = {
    {0x00, 0x00, 0x00, 0xFF, 0x00, 0x00, 0x00, 0x00}, /* HS_HORIZONTAL */
    {0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08}, /* HS_VERTICAL */
    {0x80, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01}, /* HS_FDIAGONAL */
    {0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80}, /* HS_BDIAGONAL */
    {0x08, 0x08, 0x08, 0xFF, 0x08, 0x08, 0x08, 0x08}, /* HS_CROSS */
    {0x81, 0x42, 0x24, 0x18, 0x18, 0x24, 0x42, 0x81}, /* HS_DIAGCROSS */
};

int gdi_brush_get(const gdi_dc *d, HGDIOBJ h, gdi_brush *b)
{
    COLORREF c;
    int r = gdi_brush_color(d, h, &c);
    if (r != 1)
        return r;
    memset(b, 0, sizeof *b);
    b->fg = gdi_px(c);
    gdi_obj *o = gdi_get(h, GDI_OBJ_BRUSH);
    b->ox = d->org_x + d->brush_x;
    b->oy = d->org_y + d->brush_y;
    if (o && o->u.brush.style == BS_HATCHED) {
        b->patterned = 1;
        b->bits = hatch_bits[o->u.brush.hatch];
        b->bg = gdi_px(d->bk_color);
        b->opaque = d->bk_mode == OPAQUE;
    } else if (o && o->u.brush.pat) {
        b->patterned = 1;
        b->pat = o->u.brush.pat;
        b->mono = o->u.brush.mono;
        b->fg = gdi_px(d->text_color);
        b->bg = gdi_px(d->bk_color);
    }
    return 1;
}

/* ---------------------------------------------------------------------- */
/* DC lifecycle                                                            */
/* ---------------------------------------------------------------------- */

static void select_default_objects(gdi_dc *d)
{
    d->pen = gdi_stock(AW_STOCK_BLACK_PEN);
    d->brush = gdi_stock(AW_STOCK_WHITE_BRUSH);
    d->font = gdi_stock(AW_STOCK_DEFAULT_GUI_FONT);
    d->pal = gdi_stock(AW_STOCK_DEFAULT_PALETTE);
    select_ref(d->pen);
    select_ref(d->brush);
    select_ref(d->font);
    select_ref(d->pal);
    d->stretch_mode = 1; /* BLACKONWHITE */
    d->text_color = 0;
    d->bk_color = 0x00FFFFFFu;
    d->dc_brush = 0x00FFFFFFu;
    d->dc_pen = 0;
    d->bk_mode = OPAQUE;
    d->rop2 = R2_COPYPEN;
    d->text_align = TA_LEFT | TA_TOP;
    d->poly_fill = ALTERNATE;
    d->map_mode = MM_TEXT;
    d->vx = d->vy = d->wx = d->wy = 0;
    d->cur_x = d->cur_y = 0;
}

static gdi_obj *dc_alloc(int type, gdi_dc **out)
{
    gdi_obj *o = obj_new(type);
    gdi_dc *d = calloc(1, sizeof *d);
    if (!d)
        aw_fatal("gdi: out of memory");
    o->u.dc = d;
    d->handle = obj_handle(o);
    select_default_objects(d);
    *out = d;
    return o;
}

/* one SaveDC level: a copy of the DC's scalar state, a reference to each object it had selected and
 * its own copy of the application clip region */
struct gdi_saved {
    struct gdi_saved *prev;
    gdi_dc state; /* only the attributes RestoreDC puts back are read; its regions are not owned */
    aw_region app;
};

static void saved_drop(gdi_dc *d, int refs)
{
    struct gdi_saved *s = d->saved;
    d->saved = s->prev;
    d->nsaved--;
    if (refs) {
        deselect_ref(s->state.pen);
        deselect_ref(s->state.brush);
        deselect_ref(s->state.font);
        deselect_ref(s->state.bmp);
        deselect_ref(s->state.pal);
    }
    rgn_free(&s->app);
    free(s);
}

/* releases everything a DC owns; the table slot is freed by the caller */
static void dc_release(gdi_dc *d)
{
    while (d->saved)
        saved_drop(d, 1);
    deselect_ref(d->pen);
    deselect_ref(d->brush);
    deselect_ref(d->font);
    deselect_ref(d->bmp);
    deselect_ref(d->pal);
    gdi_path_free(d);
    if (d->def_bmp) {
        gdi_obj *b = gdi_get(d->def_bmp, GDI_OBJ_BITMAP);
        if (b && b->selcount == 0)
            obj_free(b);
        else if (b)
            b->doomed = 1;
    }
    rgn_free(&d->vis);
    rgn_free(&d->clip);
    rgn_free(&d->app);
    free(d);
}

static void dc_delete(gdi_obj *o)
{
    dc_release(o->u.dc);
    slots[o->slot] = NULL;
    objs_live--;
    free(o);
}

HDC gdi_create_window_dc(HWND hwnd, aw_surface *surf, int org_x, int org_y, const aw_region *vis)
{
    gdi_dc *d;
    gdi_obj *o = dc_alloc(GDI_OBJ_DC, &d);
    d->is_window = 1;
    d->hwnd = hwnd;
    d->surf = surf;
    if (vis) {
        rgn_copy(&d->vis, vis);
    } else {
        RECT all = {0, 0, surf ? surf->w : 0, surf ? surf->h : 0};
        rgn_set_rect(&d->vis, &all);
    }
    d->vx = d->org_x = org_x;
    d->vy = d->org_y = org_y;
    gdi_clip_update(d);
    return (HDC)obj_handle(o);
}

int gdi_is_window_dc(HDC hdc)
{
    gdi_dc *d = gdi_get_dc(hdc);
    return d && d->is_window;
}

void gdi_delete_window_dc(HDC hdc)
{
    gdi_obj *o = gdi_get(hdc, 0);
    if (o && (o->type == GDI_OBJ_DC || o->type == GDI_OBJ_MEMDC))
        dc_delete(o);
}

HWND gdi_dc_window(HDC hdc)
{
    gdi_dc *d = gdi_get_dc(hdc);
    return d ? d->hwnd : NULL;
}

aw_font *gdi_dc_font(HDC hdc)
{
    gdi_dc *d = gdi_get_dc(hdc);
    gdi_obj *f = d ? gdi_get(d->font, GDI_OBJ_FONT) : NULL;
    return f ? f->u.font : gdi_default_font();
}

aw_surface *gdi_bitmap_surface(HBITMAP bmp)
{
    gdi_obj *o = gdi_get(bmp, GDI_OBJ_BITMAP);
    return o ? o->u.bmp : NULL;
}

/* ---------------------------------------------------------------------- */
/* public API: DCs and objects                                             */
/* ---------------------------------------------------------------------- */

API(gdi32, HDC, CreateCompatibleDC, (HDC ref))
{
    (void)ref;
    gdi_dc *d;
    gdi_obj *o = dc_alloc(GDI_OBJ_MEMDC, &d);
    d->is_window = 0;
    d->surf = surface_new(1, 1);
    gdi_obj *b = obj_new(GDI_OBJ_BITMAP);
    b->u.bmp = d->surf;
    d->def_bmp = obj_handle(b);
    select_ref(d->def_bmp);
    d->bmp = d->def_bmp;
    RECT one = {0, 0, 1, 1};
    rgn_set_rect(&d->vis, &one);
    gdi_clip_update(d);
    return (HDC)obj_handle(o);
}

API(gdi32, BOOL, DeleteDC, (HDC hdc))
{
    gdi_obj *o = gdi_get(hdc, 0);
    if (!o || o->type != GDI_OBJ_MEMDC) {
        set_err(AW_ERROR_INVALID_HANDLE);
        return FALSE;
    }
    dc_delete(o);
    return TRUE;
}

API(gdi32, HBITMAP, CreateCompatibleBitmap, (HDC hdc, int w, int h))
{
    (void)hdc;
    gdi_obj *o = obj_new(GDI_OBJ_BITMAP);
    o->u.bmp = surface_new(w > 0 ? w : 1, h > 0 ? h : 1);
    return (HBITMAP)obj_handle(o);
}

API(gdi32, HBRUSH, CreateSolidBrush, (COLORREF color))
{
    gdi_obj *o = obj_new(GDI_OBJ_BRUSH);
    o->u.brush.style = BS_SOLID;
    o->u.brush.color = color & 0x00FFFFFFu;
    return (HBRUSH)obj_handle(o);
}

/* CreateHatchBrush: the 8x8 HS_* pattern in `color`; the gaps take the DC's background colour
 * in OPAQUE mode and are left alone in TRANSPARENT mode, decided when the brush paints */
API(gdi32, HBRUSH, CreateHatchBrush, (int style, COLORREF color))
{
    if (style < 0 || style > 5) /* outside HS_HORIZONTAL..HS_DIAGCROSS: a solid brush, as Windows does */
        return __aw_gdi32_CreateSolidBrush(color);
    gdi_obj *o = obj_new(GDI_OBJ_BRUSH);
    o->u.brush.style = BS_HATCHED;
    o->u.brush.color = color & 0x00FFFFFFu;
    o->u.brush.hatch = style;
    return (HBRUSH)obj_handle(o);
}

/* the brush keeps a copy of the pixels: the bitmap may be drawn on or deleted afterwards */
API(gdi32, HBRUSH, CreatePatternBrush, (HBITMAP bmp))
{
    gdi_obj *b = gdi_get(bmp, GDI_OBJ_BITMAP);
    if (!b) {
        set_err(AW_ERROR_INVALID_HANDLE);
        return NULL;
    }
    gdi_obj *o = obj_new(GDI_OBJ_BRUSH);
    o->u.brush.style = 3; /* BS_PATTERN */
    o->u.brush.mono = b->mono;
    o->u.brush.source = (ULONG_PTR)bmp;
    o->u.brush.pat = surface_new(b->u.bmp->w, b->u.bmp->h);
    for (int y = 0; y < b->u.bmp->h; y++)
        memcpy(surface_row(o->u.brush.pat, y), surface_row(b->u.bmp, y), sizeof(uint32_t) * (size_t)b->u.bmp->w);
    return (HBRUSH)obj_handle(o);
}

API(gdi32, BOOL, SetBrushOrgEx, (HDC hdc, int x, int y, POINT *old))
{
    gdi_dc *d = gdi_get_dc(hdc);
    if (!d) {
        set_err(AW_ERROR_INVALID_HANDLE);
        return FALSE;
    }
    if (old)
        *old = (POINT){d->brush_x, d->brush_y};
    d->brush_x = x;
    d->brush_y = y;
    return TRUE;
}

API(gdi32, BOOL, GetBrushOrgEx, (HDC hdc, POINT *out))
{
    gdi_dc *d = gdi_get_dc(hdc);
    if (!d || !out) {
        set_err(d ? AW_ERROR_INVALID_PARAMETER : AW_ERROR_INVALID_HANDLE);
        return FALSE;
    }
    *out = (POINT){d->brush_x, d->brush_y};
    return TRUE;
}

API(gdi32, HPEN, CreatePen, (int style, int width, COLORREF color))
{
    gdi_obj *o = obj_new(GDI_OBJ_PEN);
    o->u.pen.style = style;
    o->u.pen.width = width > 0 ? width : 1;
    o->u.pen.color = color & 0x00FFFFFFu;
    return (HPEN)obj_handle(o);
}

static HFONT new_font(const char *face, int height, int width, int esc, int orient, int weight, DWORD italic,
                      DWORD underline, DWORD strikeout, DWORD charset, DWORD outprec, DWORD clipprec,
                      DWORD quality, DWORD pitch)
{
    aw_font *f = font_open(face, height, width, weight, italic != 0, underline != 0, strikeout != 0);
    gdi_obj *o = obj_new(GDI_OBJ_FONT);
    o->u.font = f;
    o->ext = make_logfont(face, height, width, esc, orient, weight, (int)(italic & 0xFF), (int)(underline & 0xFF),
                          (int)(strikeout & 0xFF), (int)charset, (int)outprec, (int)clipprec, (int)quality,
                          (int)pitch);
    return (HFONT)obj_handle(o);
}

API(gdi32, HFONT, CreateFontA,
    (int height, int width, int esc, int orient, int weight, DWORD italic, DWORD underline, DWORD strikeout,
     DWORD charset, DWORD outprec, DWORD clipprec, DWORD quality, DWORD pitch, LPCSTR face))
{
    char name[32] = "";
    if (face)
        for (int i = 0; i < 31 && face[i]; i++)
            name[i] = face[i];
    return new_font(name, height, width, esc, orient, weight, italic, underline, strikeout, charset, outprec,
                    clipprec, quality, pitch);
}

API(gdi32, HFONT, CreateFontW,
    (int height, int width, int esc, int orient, int weight, DWORD italic, DWORD underline, DWORD strikeout,
     DWORD charset, DWORD outprec, DWORD clipprec, DWORD quality, DWORD pitch, LPCWSTR face))
{
    char name[128] = "";
    if (face) {
        WCHAR units[32];
        int i = 0;
        for (; i < 31 && face[i]; i++)
            units[i] = face[i];
        units[i] = 0;
        int n = aw_w2u_buf(units, i, name, (int)sizeof name - 1); /* at most 31 units = 93 bytes */
        name[n > 0 ? n : 0] = 0;
    }
    return new_font(name, height, width, esc, orient, weight, italic, underline, strikeout, charset, outprec,
                    clipprec, quality, pitch);
}

API(gdi32, HGDIOBJ, GetStockObject, (int id)) { return gdi_stock(id); }

API(gdi32, BOOL, DeleteObject, (HGDIOBJ h))
{
    gdi_obj *o = gdi_get(h, 0);
    if (!o) {
        set_err(AW_ERROR_INVALID_HANDLE);
        return FALSE;
    }
    if (o->type == GDI_OBJ_DC || o->type == GDI_OBJ_MEMDC)
        return FALSE;
    if (o->stock)
        return TRUE;
    if (o->selcount > 0) {
        o->doomed = 1;
        return TRUE;
    }
    obj_free(o);
    return TRUE;
}

API(gdi32, HGDIOBJ, SelectObject, (HDC hdc, HGDIOBJ h))
{
    gdi_dc *d = gdi_get_dc(hdc);
    gdi_obj *o = gdi_get(h, 0);
    if (!d || !o) {
        set_err(AW_ERROR_INVALID_HANDLE);
        return NULL;
    }
    HGDIOBJ *slot;
    switch (o->type) {
    case GDI_OBJ_PEN:
        slot = &d->pen;
        break;
    case GDI_OBJ_BRUSH:
        slot = &d->brush;
        break;
    case GDI_OBJ_FONT:
        slot = &d->font;
        break;
    case GDI_OBJ_BITMAP:
        if (d->is_window)
            return NULL;
        slot = &d->bmp;
        break;
    default:
        return NULL;
    }
    HGDIOBJ old = *slot;
    o->selcount++;
    *slot = h;
    deselect_ref(old);
    if (o->type == GDI_OBJ_BITMAP) {
        /* a memory DC sees exactly the selected bitmap */
        d->surf = o->u.bmp;
        RECT full = {0, 0, d->surf->w, d->surf->h};
        rgn_set_rect(&d->vis, &full);
        d->has_app = 0;
        gdi_clip_update(d);
    }
    return old;
}

/* ---------------------------------------------------------------------- */
/* public API: DC state                                                    */
/* ---------------------------------------------------------------------- */

API(gdi32, int, SaveDC, (HDC hdc))
{
    gdi_dc *d = gdi_get_dc(hdc);
    struct gdi_saved *s = d ? calloc(1, sizeof *s) : NULL;
    if (!s) {
        set_err(AW_ERROR_INVALID_HANDLE);
        return 0;
    }
    s->state = *d;
    rgn_init(&s->app);
    rgn_copy(&s->app, &d->app);
    select_ref(d->pen);
    select_ref(d->brush);
    select_ref(d->font);
    select_ref(d->bmp);
    select_ref(d->pal);
    s->prev = d->saved;
    d->saved = s;
    return ++d->nsaved;
}

/* level > 0: that SaveDC result; level < 0: counted back from the newest. The levels above are dropped. */
API(gdi32, BOOL, RestoreDC, (HDC hdc, int level))
{
    gdi_dc *d = gdi_get_dc(hdc);
    int want = !d ? 0 : level > 0 ? level : d->nsaved + level + 1;
    if (!d || !level || want < 1 || want > d->nsaved) {
        set_err(d ? AW_ERROR_INVALID_PARAMETER : AW_ERROR_INVALID_HANDLE);
        return FALSE;
    }
    while (d->nsaved > want)
        saved_drop(d, 1);
    const gdi_dc *o = &d->saved->state;
    HGDIOBJ bmp = d->bmp;
    deselect_ref(d->pen);
    deselect_ref(d->brush);
    deselect_ref(d->font);
    deselect_ref(d->bmp);
    deselect_ref(d->pal);
    d->pen = o->pen;
    d->brush = o->brush;
    d->font = o->font;
    d->bmp = o->bmp;
    d->pal = o->pal;
    d->text_color = o->text_color;
    d->bk_color = o->bk_color;
    d->dc_brush = o->dc_brush;
    d->dc_pen = o->dc_pen;
    d->bk_mode = o->bk_mode;
    d->rop2 = o->rop2;
    d->text_align = o->text_align;
    d->poly_fill = o->poly_fill;
    d->stretch_mode = o->stretch_mode;
    d->cur_x = o->cur_x;
    d->cur_y = o->cur_y;
    d->vx = o->vx - o->org_x + d->org_x; /* the window may have moved since */
    d->vy = o->vy - o->org_y + d->org_y;
    d->wx = o->wx;
    d->wy = o->wy;
    d->map_mode = o->map_mode;
    d->brush_x = o->brush_x;
    d->brush_y = o->brush_y;
    if (!d->is_window && d->bmp != bmp) {
        gdi_obj *b = gdi_get(d->bmp, GDI_OBJ_BITMAP);
        if (b) {
            d->surf = b->u.bmp;
            RECT full = {0, 0, d->surf->w, d->surf->h};
            rgn_set_rect(&d->vis, &full);
        }
    }
    d->has_app = o->has_app;
    rgn_copy(&d->app, &d->saved->app);
    saved_drop(d, 0); /* its references are the DC's now */
    gdi_clip_update(d);
    return TRUE;
}

#define DC_OR_FAIL(d, hdc, fail)                                                                   \
    gdi_dc *d = gdi_get_dc(hdc);                                                                   \
    if (!d) {                                                                                      \
        set_err(AW_ERROR_INVALID_HANDLE);                                                          \
        return (fail);                                                                             \
    }

API(gdi32, COLORREF, SetTextColor, (HDC hdc, COLORREF c))
{
    DC_OR_FAIL(d, hdc, 0xFFFFFFFFu)
    COLORREF old = d->text_color;
    d->text_color = c & 0x00FFFFFFu;
    return old;
}

API(gdi32, COLORREF, GetTextColor, (HDC hdc))
{
    DC_OR_FAIL(d, hdc, 0xFFFFFFFFu)
    return d->text_color;
}

API(gdi32, COLORREF, SetBkColor, (HDC hdc, COLORREF c))
{
    DC_OR_FAIL(d, hdc, 0xFFFFFFFFu)
    COLORREF old = d->bk_color;
    d->bk_color = c & 0x00FFFFFFu;
    return old;
}

API(gdi32, COLORREF, GetBkColor, (HDC hdc))
{
    DC_OR_FAIL(d, hdc, 0xFFFFFFFFu)
    return d->bk_color;
}

API(gdi32, int, SetBkMode, (HDC hdc, int mode))
{
    DC_OR_FAIL(d, hdc, 0)
    int old = d->bk_mode;
    if (mode == TRANSPARENT || mode == OPAQUE)
        d->bk_mode = mode;
    return old;
}

API(gdi32, int, GetBkMode, (HDC hdc))
{
    DC_OR_FAIL(d, hdc, 0)
    return d->bk_mode;
}

API(gdi32, int, SetROP2, (HDC hdc, int rop))
{
    DC_OR_FAIL(d, hdc, 0)
    int old = d->rop2;
    if (rop >= R2_BLACK && rop <= R2_WHITE)
        d->rop2 = rop;
    return old;
}

API(gdi32, int, GetROP2, (HDC hdc))
{
    DC_OR_FAIL(d, hdc, 0)
    return d->rop2;
}

API(gdi32, UINT, SetTextAlign, (HDC hdc, UINT align))
{
    DC_OR_FAIL(d, hdc, 0xFFFFFFFFu)
    UINT old = (UINT)d->text_align;
    d->text_align = (int)align;
    return old;
}

API(gdi32, UINT, GetTextAlign, (HDC hdc))
{
    DC_OR_FAIL(d, hdc, 0xFFFFFFFFu)
    return (UINT)d->text_align;
}

API(gdi32, int, SetPolyFillMode, (HDC hdc, int mode))
{
    DC_OR_FAIL(d, hdc, 0)
    int old = d->poly_fill;
    if (mode == ALTERNATE || mode == WINDING)
        d->poly_fill = mode;
    return old;
}

API(gdi32, BOOL, MoveToEx, (HDC hdc, int x, int y, POINT *old))
{
    DC_OR_FAIL(d, hdc, FALSE)
    if (old) {
        old->x = d->cur_x;
        old->y = d->cur_y;
    }
    d->cur_x = x;
    d->cur_y = y;
    if (gdi_path_recording(d))
        gdi_path_moveto(d);
    return TRUE;
}

API(gdi32, BOOL, SetViewportOrgEx, (HDC hdc, int x, int y, POINT *old))
{
    DC_OR_FAIL(d, hdc, FALSE)
    /* relative to the DC's origin: vx / vy also carry where a window DC's window is on its surface */
    if (old) {
        old->x = d->vx - d->org_x;
        old->y = d->vy - d->org_y;
    }
    d->vx = x + d->org_x;
    d->vy = y + d->org_y;
    return TRUE;
}

API(gdi32, BOOL, GetViewportOrgEx, (HDC hdc, POINT *out))
{
    DC_OR_FAIL(d, hdc, FALSE)
    if (!out)
        return FALSE;
    out->x = d->vx - d->org_x;
    out->y = d->vy - d->org_y;
    return TRUE;
}

API(gdi32, BOOL, GetWindowOrgEx, (HDC hdc, POINT *out))
{
    DC_OR_FAIL(d, hdc, FALSE)
    if (!out)
        return FALSE;
    out->x = d->wx;
    out->y = d->wy;
    return TRUE;
}

API(gdi32, BOOL, SetWindowOrgEx, (HDC hdc, int x, int y, POINT *old))
{
    DC_OR_FAIL(d, hdc, FALSE)
    if (old) {
        old->x = d->wx;
        old->y = d->wy;
    }
    d->wx = x;
    d->wy = y;
    return TRUE;
}

/* ---------------------------------------------------------------------- */
/* public API: regions and clipping                                        */
/* ---------------------------------------------------------------------- */

static int region_type(const aw_region *g)
{
    return g->n == 0 ? NULLREGION : g->n == 1 ? SIMPLEREGION : COMPLEXREGION;
}

static HRGN new_rgn(const RECT *rc)
{
    gdi_obj *o = obj_new(GDI_OBJ_REGION);
    rgn_init(&o->u.rgn);
    rgn_set_rect(&o->u.rgn, rc);
    return (HRGN)obj_handle(o);
}

API(gdi32, HRGN, CreateRectRgn, (int l, int t, int r, int b))
{
    RECT rc = {l, t, r, b};
    return new_rgn(&rc);
}

API(gdi32, HRGN, CreateRectRgnIndirect, (const RECT *rc))
{
    RECT z = {0, 0, 0, 0};
    return new_rgn(rc ? rc : &z);
}

API(gdi32, BOOL, SetRectRgn, (HRGN h, int l, int t, int r, int b))
{
    gdi_obj *o = gdi_get(h, GDI_OBJ_REGION);
    if (!o) {
        set_err(AW_ERROR_INVALID_HANDLE);
        return FALSE;
    }
    RECT rc = {l, t, r, b};
    rgn_set_rect(&o->u.rgn, &rc);
    return TRUE;
}

/* a = a <mode> b for RGN_AND .. RGN_COPY (b becomes the result for RGN_COPY) */
static void region_op(aw_region *a, const aw_region *b, int mode)
{
    switch (mode) {
    case RGN_AND:
        rgn_intersect(a, b);
        break;
    case RGN_OR:
        rgn_union(a, b);
        break;
    case RGN_DIFF:
        rgn_subtract(a, b);
        break;
    case RGN_XOR: {
        aw_region t;
        rgn_init(&t);
        rgn_copy(&t, b);
        rgn_subtract(&t, a);
        rgn_subtract(a, b);
        rgn_union(a, &t);
        rgn_free(&t);
        break;
    }
    default:
        rgn_copy(a, b);
        break;
    }
}

API(gdi32, int, CombineRgn, (HRGN dst, HRGN s1, HRGN s2, int mode))
{
    gdi_obj *D = gdi_get(dst, GDI_OBJ_REGION), *A = gdi_get(s1, GDI_OBJ_REGION);
    gdi_obj *B = mode == RGN_COPY ? A : gdi_get(s2, GDI_OBJ_REGION);
    if (!D || !A || !B) {
        set_err(AW_ERROR_INVALID_HANDLE);
        return 0;
    }
    if (mode < RGN_AND || mode > RGN_COPY) {
        set_err(AW_ERROR_INVALID_PARAMETER);
        return 0;
    }
    aw_region t1, t2;
    rgn_init(&t1);
    rgn_init(&t2);
    rgn_copy(&t1, &A->u.rgn);
    rgn_copy(&t2, &B->u.rgn);
    region_op(&t1, &t2, mode);
    rgn_copy(&D->u.rgn, &t1);
    rgn_free(&t1);
    rgn_free(&t2);
    return region_type(&D->u.rgn);
}

API(gdi32, int, OffsetRgn, (HRGN h, int dx, int dy))
{
    gdi_obj *o = gdi_get(h, GDI_OBJ_REGION);
    if (!o)
        return 0;
    rgn_offset(&o->u.rgn, dx, dy);
    return region_type(&o->u.rgn);
}

API(gdi32, int, GetRgnBox, (HRGN h, RECT *out))
{
    gdi_obj *o = gdi_get(h, GDI_OBJ_REGION);
    if (!o)
        return 0;
    rgn_bbox(&o->u.rgn, out);
    return region_type(&o->u.rgn);
}

API(gdi32, BOOL, PtInRegion, (HRGN h, int x, int y))
{
    gdi_obj *o = gdi_get(h, GDI_OBJ_REGION);
    return o ? rgn_contains_point(&o->u.rgn, x, y) != 0 : FALSE;
}

API(gdi32, BOOL, RectInRegion, (HRGN h, const RECT *rc))
{
    gdi_obj *o = gdi_get(h, GDI_OBJ_REGION);
    return (o && rc) ? rgn_intersects_rect(&o->u.rgn, rc) != 0 : FALSE;
}

API(gdi32, BOOL, EqualRgn, (HRGN a, HRGN b))
{
    gdi_obj *A = gdi_get(a, GDI_OBJ_REGION), *B = gdi_get(b, GDI_OBJ_REGION);
    return (A && B) ? gdi_rgn_equal(&A->u.rgn, &B->u.rgn) : FALSE;
}

int gdi_clip_select(gdi_dc *d, const aw_region *g, int mode)
{
    if (!g) {
        d->has_app = 0;
    } else {
        if (!d->has_app && mode != RGN_COPY) { /* no region yet: start from the whole device */
            RECT all = {-d->org_x, -d->org_y, (d->surf ? d->surf->w : 0) - d->org_x,
                        (d->surf ? d->surf->h : 0) - d->org_y};
            rgn_set_rect(&d->app, &all);
        }
        region_op(&d->app, g, mode);
        d->has_app = 1;
    }
    gdi_clip_update(d);
    return region_type(&d->clip);
}

/* HRGN clip regions are in device units relative to the DC origin, not logical coordinates */
API(gdi32, int, ExtSelectClipRgn, (HDC hdc, HRGN h, int mode))
{
    DC_OR_FAIL(d, hdc, 0)
    if (mode < RGN_AND || mode > RGN_COPY || (!h && mode != RGN_COPY)) {
        set_err(AW_ERROR_INVALID_PARAMETER);
        return 0;
    }
    gdi_obj *o = h ? gdi_get(h, GDI_OBJ_REGION) : NULL;
    if (h && !o) {
        set_err(AW_ERROR_INVALID_HANDLE);
        return 0;
    }
    return gdi_clip_select(d, o ? &o->u.rgn : NULL, mode);
}

API(gdi32, int, SelectClipRgn, (HDC hdc, HRGN h)) { return __aw_gdi32_ExtSelectClipRgn(hdc, h, RGN_COPY); }

/* 1: the application's clip region copied into h; 0: none selected; -1: error */
API(gdi32, int, GetClipRgn, (HDC hdc, HRGN h))
{
    DC_OR_FAIL(d, hdc, -1)
    gdi_obj *o = gdi_get(h, GDI_OBJ_REGION);
    if (!o) {
        set_err(AW_ERROR_INVALID_HANDLE);
        return -1;
    }
    if (!d->has_app)
        return 0;
    rgn_copy(&o->u.rgn, &d->app);
    return 1;
}

/* a logical rectangle in clip region coordinates */
static int clip_rect_op(gdi_dc *d, int l, int t, int r, int b, int mode)
{
    RECT lr = {l, t, r, b}, dr;
    gdi_map_rect(d, &lr, &dr);
    aw_region g;
    rgn_init(&g);
    rgn_set_rect(&g, &dr);
    rgn_offset(&g, -d->org_x, -d->org_y);
    int type = gdi_clip_select(d, &g, mode);
    rgn_free(&g);
    return type;
}

API(gdi32, int, IntersectClipRect, (HDC hdc, int l, int t, int r, int b))
{
    DC_OR_FAIL(d, hdc, 0)
    return clip_rect_op(d, l, t, r, b, RGN_AND);
}

API(gdi32, int, ExcludeClipRect, (HDC hdc, int l, int t, int r, int b))
{
    DC_OR_FAIL(d, hdc, 0)
    return clip_rect_op(d, l, t, r, b, RGN_DIFF);
}

API(gdi32, int, GetClipBox, (HDC hdc, RECT *out))
{
    DC_OR_FAIL(d, hdc, 0)
    RECT dev;
    rgn_bbox(&d->clip, &dev);
    out->left = dev.left - d->vx + d->wx;
    out->top = dev.top - d->vy + d->wy;
    out->right = dev.right - d->vx + d->wx;
    out->bottom = dev.bottom - d->vy + d->wy;
    if (d->clip.n == 0)
        out->left = out->top = out->right = out->bottom = 0;
    return region_type(&d->clip);
}
