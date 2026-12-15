/* user32 - DrawFrameControl (the classic look of buttons, scroll arrows, caption buttons and menu
 * glyphs) and DrawState (an image drawn normal, embossed, in one brush or dithered). */
#include "user32_int.h"

extern HDC WINAPI __aw_gdi32_CreateCompatibleDC(HDC);
extern BOOL WINAPI __aw_gdi32_DeleteDC(HDC);
extern HBITMAP WINAPI __aw_gdi32_CreateCompatibleBitmap(HDC, int, int);
extern HGDIOBJ WINAPI __aw_gdi32_SelectObject(HDC, HGDIOBJ);
extern BOOL WINAPI __aw_gdi32_DeleteObject(HGDIOBJ);
extern HGDIOBJ WINAPI __aw_gdi32_GetCurrentObject(HDC, UINT);
extern BOOL WINAPI __aw_gdi32_PatBlt(HDC, int, int, int, int, DWORD);
extern BOOL WINAPI __aw_gdi32_BitBlt(HDC, int, int, int, int, HDC, int, int, DWORD);
extern BOOL WINAPI __aw_gdi32_SetViewportOrgEx(HDC, int, int, POINT *);
extern BOOL WINAPI __aw_gdi32_TextOutW(HDC, int, int, LPCWSTR, int);
extern BOOL WINAPI __aw_gdi32_GetTextExtentPoint32W(HDC, LPCWSTR, int, SIZE *);
extern int WINAPI __aw_user32_DrawTextW(HDC, LPCWSTR, int, RECT *, UINT);
extern BOOL WINAPI __aw_user32_DrawEdge(HDC, RECT *, UINT, UINT);
extern BOOL WINAPI __aw_user32_DrawIconEx(HDC, int, int, HICON, int, int, UINT, HBRUSH, UINT);

#define ERR_INVALID_PARAM 87
#define SRCCOPY_ 0x00CC0020u
#define WHITENESS_ 0x00FF0062u

/* ------------------------------------------------------------------ DrawFrameControl */
#define DFC_CAPTION_ 1
#define DFC_MENU_ 2
#define DFC_SCROLL_ 3
#define DFC_BUTTON_ 4
#define DFC_POPUPMENU_ 5
#define DFCS_INACTIVE_ 0x0100
#define DFCS_PUSHED_ 0x0200
#define DFCS_CHECKED_ 0x0400
#define DFCS_TRANSPARENT_ 0x0800
#define DFCS_ADJUSTRECT_ 0x2000
#define DFCS_FLAT_ 0x4000
#define DFCS_MONO_ 0x8000

/* GetSysColor indices */
#define C_WINDOW 5
#define C_WINDOWTEXT 8
#define C_BTNFACE 15
#define C_BTNSHADOW 16
#define C_BTNTEXT 18
#define C_3DHILIGHT 20
#define C_3DDKSHADOW 21
#define C_3DLIGHT 22

#define BLACK_ AW_RGB(0, 0, 0)
#define WHITE_ AW_RGB(255, 255, 255)

static void box(HDC dc, int l, int t, int r, int b, COLORREF c)
{
    if (l >= r || t >= b)
        return;
    RECT rc = {l, t, r, b};
    HBRUSH br = __aw_gdi32_CreateSolidBrush(c);
    if (br) {
        __aw_user32_FillRect(dc, &rc, br);
        __aw_gdi32_DeleteObject(br);
    }
}

static void outline(HDC dc, const RECT *r, COLORREF c)
{
    box(dc, r->left, r->top, r->right, r->top + 1, c);
    box(dc, r->left, r->bottom - 1, r->right, r->bottom, c);
    box(dc, r->left, r->top, r->left + 1, r->bottom, c);
    box(dc, r->right - 1, r->top, r->right, r->bottom, c);
}

/* a glyph of up to 8 columns, one byte per row, bit 7 leftmost */
typedef struct glyph {
    uint8_t w, h, row[8];
} glyph;

static const glyph g_up = {7, 4, {0x10, 0x38, 0x7C, 0xFE}};
static const glyph g_down = {7, 4, {0xFE, 0x7C, 0x38, 0x10}};
static const glyph g_left = {4, 7, {0x10, 0x30, 0x70, 0xF0, 0x70, 0x30, 0x10}};
static const glyph g_right = {4, 7, {0x80, 0xC0, 0xE0, 0xF0, 0xE0, 0xC0, 0x80}};
static const glyph g_check = {7, 7, {0x02, 0x06, 0x8E, 0xDC, 0xF8, 0x70, 0x20}};
static const glyph g_bullet = {6, 6, {0x78, 0xFC, 0xFC, 0xFC, 0xFC, 0x78}};
static const glyph g_close = {8, 7, {0xC3, 0x66, 0x3C, 0x18, 0x3C, 0x66, 0xC3}};
static const glyph g_min = {8, 7, {0, 0, 0, 0, 0, 0x7E, 0x7E}};
static const glyph g_max = {8, 8, {0xFF, 0xFF, 0x81, 0x81, 0x81, 0x81, 0x81, 0xFF}};
static const glyph g_restore = {8, 8, {0x3F, 0x3F, 0x21, 0xFD, 0xFD, 0x87, 0x84, 0xFC}};
static const glyph g_help = {8, 8, {0x3C, 0x66, 0x06, 0x0C, 0x18, 0x00, 0x18, 0x18}};

/* centred in r, enlarged by an integer factor for rectangles of `unit` pixels or more per step */
static void draw_glyph(HDC dc, const RECT *r, const glyph *g, int unit, int off, COLORREF c)
{
    int w = r->right - r->left, h = r->bottom - r->top;
    int k = (w < h ? w : h) / unit;
    if (k < 1)
        k = 1;
    int x0 = r->left + (w - g->w * k) / 2 + off, y0 = r->top + (h - g->h * k) / 2 + off;
    for (int y = 0; y < g->h; y++)
        for (int x = 0; x < g->w; x++)
            if (g->row[y] & (0x80 >> x))
                box(dc, x0 + x * k, y0 + y * k, x0 + (x + 1) * k, y0 + (y + 1) * k, c);
}

/* the glyph of a scroll or caption button: black, shifted when pushed, embossed when inactive */
static void button_glyph(HDC dc, const RECT *r, const glyph *g, UINT state)
{
    int off = (state & DFCS_PUSHED_) ? 1 : 0;
    if (state & DFCS_INACTIVE_) {
        draw_glyph(dc, r, g, 16, off + 1, aw_syscolor(C_3DHILIGHT));
        draw_glyph(dc, r, g, 16, off, aw_syscolor(C_BTNSHADOW));
    } else {
        draw_glyph(dc, r, g, 16, off, aw_syscolor(C_BTNTEXT));
    }
}

static void button_face(HDC dc, const RECT *r, UINT state, int scroll)
{
    RECT rc = *r;
    if (state & (DFCS_MONO_ | DFCS_FLAT_) || (scroll && (state & DFCS_PUSHED_))) {
        if (!(state & DFCS_TRANSPARENT_))
            box(dc, rc.left, rc.top, rc.right, rc.bottom, aw_syscolor(C_BTNFACE));
        outline(dc, &rc, (state & DFCS_MONO_) ? BLACK_ : aw_syscolor(C_BTNSHADOW));
        return;
    }
    int sunken = (state & (DFCS_PUSHED_ | DFCS_CHECKED_)) != 0;
    /* EDGE_SUNKEN / EDGE_RAISED, BF_RECT, BF_MIDDLE */
    __aw_user32_DrawEdge(dc, &rc, sunken ? 0x0A : 0x05, 0x000F | ((state & DFCS_TRANSPARENT_) ? 0 : 0x0800));
    if ((state & DFCS_CHECKED_) && !(state & (DFCS_PUSHED_ | DFCS_TRANSPARENT_)))
        box(dc, r->left + 2, r->top + 2, r->right - 2, r->bottom - 2, aw_syscolor(C_3DLIGHT));
}

/* a disc of diameter d with its top-left at (x, y); upper-left and lower-right halves coloured apart */
static void disc(HDC dc, int x, int y, int d, COLORREF upper, COLORREF lower)
{
    for (int j = 0; j < d; j++) {
        int dy = 2 * j + 1 - d, first = -1, last = -1;
        for (int i = 0; i < d; i++) {
            int dx = 2 * i + 1 - d;
            if (dx * dx + dy * dy <= d * d) {
                if (first < 0)
                    first = i;
                last = i + 1;
            }
        }
        if (first < 0)
            continue;
        int split = d - j; /* the anti-diagonal */
        if (split < first)
            split = first;
        if (split > last)
            split = last;
        box(dc, x + first, y + j, x + split, y + j + 1, upper);
        box(dc, x + split, y + j, x + last, y + j + 1, lower);
    }
}

/* check boxes and radio buttons: a square of the rectangle's smaller side, centred */
static void toggle_button(HDC dc, const RECT *r, UINT kind, UINT state)
{
    int w = r->right - r->left, h = r->bottom - r->top, s = w < h ? w : h;
    RECT q;
    q.left = r->left + (w - s) / 2;
    q.top = r->top + (h - s) / 2;
    q.right = q.left + s;
    q.bottom = q.top + s;
    int radio = kind == 1 || kind == 2 || kind == 4;
    int grey = (state & DFCS_INACTIVE_) || (kind == 8 /* BUTTON3STATE */ && (state & DFCS_CHECKED_));
    COLORREF inside = aw_syscolor((state & (DFCS_INACTIVE_ | DFCS_PUSHED_)) || grey ? C_BTNFACE : C_WINDOW);
    COLORREF mark = aw_syscolor(grey ? C_BTNSHADOW : C_WINDOWTEXT);
    if (kind == 2 /* DFCS_BUTTONRADIOMASK */) {
        box(dc, r->left, r->top, r->right, r->bottom, WHITE_);
        disc(dc, q.left, q.top, s, BLACK_, BLACK_);
        return;
    }
    if (radio) {
        if (state & (DFCS_MONO_ | DFCS_FLAT_)) {
            COLORREF edge = (state & DFCS_MONO_) ? BLACK_ : aw_syscolor(C_BTNSHADOW);
            disc(dc, q.left, q.top, s, edge, edge);
            disc(dc, q.left + 1, q.top + 1, s - 2, inside, inside);
        } else {
            disc(dc, q.left, q.top, s, aw_syscolor(C_BTNSHADOW), aw_syscolor(C_3DHILIGHT));
            disc(dc, q.left + 1, q.top + 1, s - 2, aw_syscolor(C_3DDKSHADOW), aw_syscolor(C_3DLIGHT));
            disc(dc, q.left + 2, q.top + 2, s - 4, inside, inside);
        }
        if (state & DFCS_CHECKED_) {
            int d = s / 3;
            if ((s - d) & 1)
                d++;
            disc(dc, q.left + (s - d) / 2, q.top + (s - d) / 2, d, mark, mark);
        }
        return;
    }
    if (state & (DFCS_MONO_ | DFCS_FLAT_)) {
        box(dc, q.left, q.top, q.right, q.bottom, inside);
        outline(dc, &q, (state & DFCS_MONO_) ? BLACK_ : aw_syscolor(C_BTNSHADOW));
    } else {
        RECT e = q;
        __aw_user32_DrawEdge(dc, &e, 0x0A, 0x000F);
        box(dc, q.left + 2, q.top + 2, q.right - 2, q.bottom - 2, inside);
    }
    if (state & DFCS_CHECKED_)
        draw_glyph(dc, &q, &g_check, 13, 0, mark);
}

API(user32, BOOL, DrawFrameControl, (HDC dc, RECT *r, UINT type, UINT state))
{
    UINT kind = state & 0xFF;
    if (!dc || !r || type < DFC_CAPTION_ || type > DFC_POPUPMENU_) {
        aw_set_last_error(ERR_INVALID_PARAM);
        return FALSE;
    }
    switch (type) {
    case DFC_MENU_:
    case DFC_POPUPMENU_: {
        /* black on white, a mask the caller blits in the colour it wants */
        const glyph *g = kind == 0 ? &g_right : kind == 1 ? &g_check : kind == 2 ? &g_bullet :
                         kind == 4 ? &g_left : NULL;
        if (!g) {
            aw_set_last_error(ERR_INVALID_PARAM);
            return FALSE;
        }
        if (!(state & DFCS_TRANSPARENT_))
            box(dc, r->left, r->top, r->right, r->bottom, WHITE_);
        draw_glyph(dc, r, g, 13, 0, BLACK_);
        break;
    }
    case DFC_CAPTION_: {
        static const glyph *const caption[] = {&g_close, &g_min, &g_max, &g_restore, &g_help};
        if (kind > 4) {
            aw_set_last_error(ERR_INVALID_PARAM);
            return FALSE;
        }
        button_face(dc, r, state & ~DFCS_CHECKED_, 0);
        button_glyph(dc, r, caption[kind], state);
        break;
    }
    case DFC_SCROLL_:
        if (kind == 0x08 || kind == 0x10) { /* size grip: for the bottom-right, bottom-left corner */
            if (!(state & DFCS_TRANSPARENT_))
                box(dc, r->left, r->top, r->right, r->bottom, aw_syscolor(C_BTNFACE));
            int w = r->right - r->left, h = r->bottom - r->top, s = w < h ? w : h;
            for (int y = 0; y < s; y++)
                for (int x = 0; x < s; x++) {
                    int k = (x + y - (s - 1)) % 4; /* ridges: one light line, two shadow lines */
                    if (x + y < s - 1 || k == 3)
                        continue;
                    int px = kind == 0x08 ? r->right - s + x : r->left + s - 1 - x;
                    box(dc, px, r->bottom - s + y, px + 1, r->bottom - s + y + 1,
                        aw_syscolor(k == 0 ? C_3DHILIGHT : C_BTNSHADOW));
                }
        } else {
            const glyph *g = kind == 0 ? &g_up : kind == 1 || kind == 5 /* combo box */ ? &g_down :
                             kind == 2 ? &g_left : kind == 3 ? &g_right : NULL;
            if (!g) {
                aw_set_last_error(ERR_INVALID_PARAM);
                return FALSE;
            }
            button_face(dc, r, state & ~DFCS_CHECKED_, 1);
            button_glyph(dc, r, g, state);
        }
        break;
    case DFC_BUTTON_:
        if (kind == 0x10) /* DFCS_BUTTONPUSH */
            button_face(dc, r, state, 0);
        else if (kind == 0 || kind == 1 || kind == 2 || kind == 4 || kind == 8)
            toggle_button(dc, r, kind, state);
        else {
            aw_set_last_error(ERR_INVALID_PARAM);
            return FALSE;
        }
        break;
    }
    if (state & DFCS_ADJUSTRECT_) {
        r->left += 2;
        r->top += 2;
        r->right -= 2;
        r->bottom -= 2;
    }
    return TRUE;
}

/* ------------------------------------------------------------------ DrawState */
#define DST_COMPLEX_ 0
#define DST_TEXT_ 1
#define DST_PREFIXTEXT_ 2
#define DST_ICON_ 3
#define DST_BITMAP_ 4
#define DSS_UNION_ 0x0010
#define DSS_DISABLED_ 0x0020
#define DSS_MONO_ 0x0080
#define DSS_HIDEPREFIX_ 0x0200
#define DSS_PREFIXONLY_ 0x0400
#define DSS_RIGHT_ 0x8000

#define DT_SINGLELINE_ 0x20
#define DT_NOCLIP_ 0x100
#define DT_CALCRECT_ 0x400
#define DT_HIDEPREFIX_ 0x100000

typedef BOOL(WINAPI *draw_state_fn)(HDC, LPARAM, WPARAM, int, int);

typedef struct ds_item {
    UINT type, flags;
    draw_state_fn fn;
    LPARAM data;
    WPARAM wdata;
    const WCHAR *text;
    int len, cx, cy, text_w;
} ds_item;

/* the item drawn with its own colours at (x, y); extra: more DrawText flags */
static BOOL ds_draw(HDC dc, const ds_item *it, int x, int y, UINT extra)
{
    switch (it->type) {
    case DST_TEXT_:
    case DST_PREFIXTEXT_: {
        if (it->flags & DSS_RIGHT_)
            x += it->cx - it->text_w;
        if (it->type == DST_TEXT_)
            return __aw_gdi32_TextOutW(dc, x, y, it->text, it->len);
        RECT r = {x, y, x + it->cx, y + it->cy};
        if (it->flags & DSS_HIDEPREFIX_)
            extra |= DT_HIDEPREFIX_;
        return __aw_user32_DrawTextW(dc, it->text, it->len, &r, DT_SINGLELINE_ | DT_NOCLIP_ | extra) != 0;
    }
    case DST_ICON_:
        return __aw_user32_DrawIconEx(dc, x, y, (HICON)it->data, it->cx, it->cy, 0, NULL, 3 /* DI_NORMAL */);
    case DST_BITMAP_: {
        HDC mem = __aw_gdi32_CreateCompatibleDC(dc);
        if (!mem)
            return FALSE;
        HGDIOBJ old = __aw_gdi32_SelectObject(mem, (HGDIOBJ)it->data);
        BOOL ok = __aw_gdi32_BitBlt(dc, x, y, it->cx, it->cy, mem, 0, 0, SRCCOPY_);
        __aw_gdi32_SelectObject(mem, old);
        __aw_gdi32_DeleteDC(mem);
        return ok;
    }
    default: { /* DST_COMPLEX: the callback draws at its own origin */
        POINT org = {0, 0};
        __aw_gdi32_SetViewportOrgEx(dc, 0, 0, &org);
        __aw_gdi32_SetViewportOrgEx(dc, org.x + x, org.y + y, NULL);
        BOOL ok = it->fn(dc, it->data, it->wdata, it->cx, it->cy);
        __aw_gdi32_SetViewportOrgEx(dc, org.x, org.y, NULL);
        return ok;
    }
    }
}

/* The item's shape, one byte per pixel: drawn black on white, set where the result is dark. */
static uint8_t *ds_shape(HDC dc, const ds_item *it, UINT extra)
{
    size_t w = (size_t)it->cx, h = (size_t)it->cy;
    HDC mem = __aw_gdi32_CreateCompatibleDC(dc);
    HBITMAP bmp = mem ? __aw_gdi32_CreateCompatibleBitmap(dc, it->cx, it->cy) : NULL;
    uint8_t *shape = bmp ? malloc(w * h) : NULL;
    if (shape) {
        HGDIOBJ old = __aw_gdi32_SelectObject(mem, bmp);
        HGDIOBJ font = __aw_gdi32_SelectObject(mem, __aw_gdi32_GetCurrentObject(dc, 6 /* OBJ_FONT */));
        __aw_gdi32_PatBlt(mem, 0, 0, it->cx, it->cy, WHITENESS_);
        __aw_gdi32_SetTextColor(mem, BLACK_);
        __aw_gdi32_SetBkColor(mem, WHITE_);
        ds_draw(mem, it, 0, 0, extra);
        aw_surface *s = gdi_bitmap_surface(bmp);
        for (size_t y = 0; s && y < h; y++)
            for (size_t x = 0; x < w; x++) {
                uint32_t p = surface_row(s, (int)y)[x];
                unsigned lum = ((p >> 16 & 0xFF) * 77 + (p >> 8 & 0xFF) * 150 + (p & 0xFF) * 29) >> 8;
                shape[y * w + x] = lum < 128;
            }
        __aw_gdi32_SelectObject(mem, font);
        __aw_gdi32_SelectObject(mem, old);
    }
    if (bmp)
        __aw_gdi32_DeleteObject(bmp);
    if (mem)
        __aw_gdi32_DeleteDC(mem);
    return shape;
}

/* paints the set pixels of the shape at (x, y): from the colour image, or all in one colour */
static void ds_paint(HDC dc, const ds_item *it, const uint8_t *shape, uint32_t *argb, int x, int y,
                     const aw_surface *colours, COLORREF colour)
{
    size_t w = (size_t)it->cx, h = (size_t)it->cy;
    for (size_t j = 0; j < h; j++)
        for (size_t i = 0; i < w; i++) {
            uint32_t c = colours ? surface_row(colours, (int)j)[i] & 0x00FFFFFFu : aw_px(colour);
            int on = shape[j * w + i] && !((it->flags & DSS_UNION_) && ((i + j) & 1));
            argb[j * w + i] = on ? 0xFF000000u | c : 0;
        }
    gdi_draw_argb(dc, x, y, it->cx, it->cy, argb, it->cx, it->cy);
}

static BOOL ds_run(HDC dc, HBRUSH brush, ds_item *it, int x, int y)
{
    int text = it->type == DST_TEXT_ || it->type == DST_PREFIXTEXT_;
    if (text) {
        SIZE sz = {0, 0};
        if (it->type == DST_PREFIXTEXT_) {
            RECT r = {0, 0, 0, 0};
            __aw_user32_DrawTextW(dc, it->text, it->len, &r, DT_SINGLELINE_ | DT_CALCRECT_);
            sz.cx = r.right - r.left;
            sz.cy = r.bottom - r.top;
        } else {
            __aw_gdi32_GetTextExtentPoint32W(dc, it->text, it->len, &sz);
        }
        it->text_w = sz.cx;
        if (!it->cx)
            it->cx = sz.cx;
        if (!it->cy)
            it->cy = sz.cy;
    } else if (it->type == DST_ICON_) {
        aw_icon *ic = aw_icon_from_handle((HICON)it->data);
        if (!ic)
            return FALSE;
        if (!it->cx)
            it->cx = ic->w;
        if (!it->cy)
            it->cy = ic->h;
    } else if (it->type == DST_BITMAP_) {
        aw_surface *s = gdi_bitmap_surface((HBITMAP)it->data);
        if (!s)
            return FALSE;
        if (!it->cx)
            it->cx = s->w;
        if (!it->cy)
            it->cy = s->h;
    } else if (!it->fn) {
        return FALSE;
    }
    int prefix_only = it->type == DST_PREFIXTEXT_ && (it->flags & DSS_PREFIXONLY_);
    if (!(it->flags & (DSS_UNION_ | DSS_DISABLED_ | DSS_MONO_)) && !prefix_only)
        return ds_draw(dc, it, x, y, 0);
    if (it->cx <= 0 || it->cy <= 0)
        return TRUE;
    if (it->cx > 8192 || it->cy > 8192)
        return FALSE;
    size_t n = (size_t)it->cx * (size_t)it->cy;
    uint8_t *shape = ds_shape(dc, it, 0);
    uint32_t *argb = shape ? malloc(n * sizeof *argb) : NULL;
    if (!argb) {
        free(shape);
        return FALSE;
    }
    if (prefix_only) { /* the underline: what disappears when the prefix is hidden */
        it->flags &= ~(UINT)DSS_HIDEPREFIX_;
        uint8_t *plain = ds_shape(dc, it, DT_HIDEPREFIX_);
        for (size_t i = 0; plain && i < n; i++)
            shape[i] = shape[i] && !plain[i];
        free(plain);
    }
    if (it->flags & DSS_DISABLED_) {
        ds_paint(dc, it, shape, argb, x + 1, y + 1, NULL, aw_syscolor(C_3DHILIGHT));
        ds_paint(dc, it, shape, argb, x, y, NULL, aw_syscolor(C_BTNSHADOW));
    } else if (it->flags & DSS_MONO_) {
        /* the colours the brush gives over the image's area */
        HDC mem = __aw_gdi32_CreateCompatibleDC(dc);
        HBITMAP bmp = mem ? __aw_gdi32_CreateCompatibleBitmap(dc, it->cx, it->cy) : NULL;
        if (bmp) {
            HGDIOBJ old = __aw_gdi32_SelectObject(mem, bmp);
            RECT r = {0, 0, it->cx, it->cy};
            __aw_user32_FillRect(mem, &r, brush ? brush : (HBRUSH)__aw_gdi32_GetStockObject(4 /* BLACK_BRUSH */));
            ds_paint(dc, it, shape, argb, x, y, gdi_bitmap_surface(bmp), BLACK_);
            __aw_gdi32_SelectObject(mem, old);
            __aw_gdi32_DeleteObject(bmp);
        }
        if (mem)
            __aw_gdi32_DeleteDC(mem);
    } else {
        COLORREF c = BLACK_;
        if (!(it->flags & DSS_UNION_)) { /* the prefix alone keeps the text colour */
            c = __aw_gdi32_SetTextColor(dc, BLACK_);
            __aw_gdi32_SetTextColor(dc, c);
        }
        ds_paint(dc, it, shape, argb, x, y, NULL, c);
    }
    free(argb);
    free(shape);
    return TRUE;
}

static BOOL draw_state(HDC dc, HBRUSH brush, draw_state_fn fn, LPARAM data, WPARAM wdata, int x, int y,
                       int cx, int cy, UINT flags, const WCHAR *text, int len)
{
    ds_item it = {flags & 0xF, flags, fn, data, wdata, text, len, cx, cy, 0};
    if (!dc || it.type > DST_BITMAP_ || ((it.type == DST_TEXT_ || it.type == DST_PREFIXTEXT_) && !text)) {
        aw_set_last_error(ERR_INVALID_PARAM);
        return FALSE;
    }
    return ds_run(dc, brush, &it, x, y);
}

/* DrawState text: data is the string, wdata its length (0: null-terminated) */
API(user32, BOOL, DrawStateW, (HDC dc, HBRUSH brush, draw_state_fn fn, LPARAM data, WPARAM wdata, int x,
                               int y, int cx, int cy, UINT flags))
{
    UINT type = flags & 0xF;
    const WCHAR *s = NULL;
    int len = 0;
    if ((type == DST_TEXT_ || type == DST_PREFIXTEXT_) && data) {
        s = (const WCHAR *)data;
        len = (int)wdata;
        if (!len)
            while (s[len])
                len++;
    }
    return draw_state(dc, brush, fn, data, wdata, x, y, cx, cy, flags, s, len);
}

API(user32, BOOL, DrawStateA, (HDC dc, HBRUSH brush, draw_state_fn fn, LPARAM data, WPARAM wdata, int x,
                               int y, int cx, int cy, UINT flags))
{
    UINT type = flags & 0xF;
    WCHAR *s = NULL;
    int len = 0;
    if ((type == DST_TEXT_ || type == DST_PREFIXTEXT_) && data) {
        s = aw_u2w((const char *)data, wdata ? (int)wdata : -1);
        while (s && s[len])
            len++;
    }
    BOOL ok = draw_state(dc, brush, fn, data, wdata, x, y, cx, cy, flags, s, len);
    free(s);
    return ok;
}
