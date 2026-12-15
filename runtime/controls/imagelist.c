/* anywin runtime - comctl32 image lists (HIMAGELIST).
 *
 * An image list holds n images of cx x cy pixels. Each image is kept as straight (not
 * premultiplied) 0xAARRGGBB pixels, the format of icons (aw_icon) and of gdi_draw_argb: alpha 0 is
 * a masked-out pixel, 255 an opaque one, values between come from 32 bpp bitmaps and icons that
 * carry an alpha channel. How an added bitmap becomes ARGB follows comctl32 v6:
 *   - an ILC_COLOR32 list takes the alpha channel of a 32 bpp bitmap when any pixel of the image
 *     has a nonzero alpha (the mask is then not used);
 *   - otherwise an ILC_MASK list takes the mask: a monochrome bitmap whose white (1) pixels are
 *     transparent (ImageList_Add / Replace), or the pixels of the colour key (ImageList_AddMasked,
 *     CLR_DEFAULT = the top-left pixel; as comctl32 does, those pixels are made black in the
 *     image and in the program's bitmap, so a list without ILC_MASK shows them black);
 *   - a list without ILC_MASK keeps every pixel opaque (icons are drawn over black, as the
 *     icon's XOR image is).
 * Drawing composes the image (blend with the foreground colour for ILD_BLEND25/50, the mask for
 * ILD_MASK, the overlay image of ILD_OVERLAYMASK, the background colour unless the draw is
 * transparent, ILS_SATURATE / ILS_ALPHA of ImageList_DrawIndirect) into a temporary buffer that
 * gdi_draw_argb puts through the DC's clipping and mapping.
 *
 * ImageList_GetImageInfo returns bitmaps made from the images when it is called: one image per
 * cx-wide cell in a single row, the mask white where an image is transparent. Not implemented:
 * the drag image functions (ImageList_BeginDrag ...), ImageList_Read / Write (IStream) and
 * HIMAGELIST_QueryInterface; ILD_ROP draws as ILD_NORMAL. */
#include "ctl.h"
#include <stdlib.h>
#include <string.h>

aw_icon *aw_icon_alloc(int w, int h, int cursor); /* user32_icon.c */

#define ILC_MASK 0x00000001
#define ILC_COLOR 0x00000000
#define ILC_COLORDDB 0x000000FE
#define ILC_COLOR4 0x00000004
#define ILC_COLOR8 0x00000008
#define ILC_COLOR16 0x00000010
#define ILC_COLOR24 0x00000018
#define ILC_COLOR32 0x00000020
#define ILC_COLORMASK 0x000000FE

#define ILD_NORMAL 0x00000000
#define ILD_TRANSPARENT 0x00000001
#define ILD_MASK 0x00000010
#define ILD_IMAGE 0x00000020
#define ILD_ROP 0x00000040
#define ILD_BLEND25 0x00000002
#define ILD_BLEND50 0x00000004
#define ILD_OVERLAYMASK 0x00000F00
#define ILD_PRESERVEALPHA 0x00001000
#define ILD_SCALE 0x00002000
#define ILD_DPISCALE 0x00004000
#define ILD_ASYNC 0x00008000

#define ILS_NORMAL 0x00000000
#define ILS_GLOW 0x00000001
#define ILS_SHADOW 0x00000002
#define ILS_SATURATE 0x00000004
#define ILS_ALPHA 0x00000008

#define ILCF_MOVE 0x00000000
#define ILCF_SWAP 0x00000001

#define IL_IMAGE_BITMAP 0
#define IL_IMAGE_ICON 1
#define IL_IMAGE_CURSOR 2
#define IL_LR_LOADFROMFILE 0x0010

#define IL_MAGIC 0x4c494d48u /* "HMIL" */

typedef struct aw_imagelist {
    uint32_t magic;
    int cx, cy;
    UINT flags;
    int n, cap, grow;
    uint32_t *px;        /* n images of cx*cy straight ARGB pixels, top-down */
    COLORREF bk;         /* ImageList_SetBkColor: CLR_NONE = transparent */
    int overlay[15];     /* ImageList_SetOverlayImage: image of overlay 1..15, -1 = none */
    HBITMAP info_img, info_mask; /* ImageList_GetImageInfo */
} il_t;

typedef struct {
    DWORD cbSize;
    HIMAGELIST himl;
    int i;
    HDC hdcDst;
    int x, y, cx, cy;
    int xBitmap, yBitmap;
    COLORREF rgbBk, rgbFg;
    UINT fStyle;
    DWORD dwRop;
    DWORD fState;
    DWORD Frame;
    COLORREF crEffect;
} IMAGELISTDRAWPARAMS_;
#define ILDP_V3_SIZE ((DWORD)(size_t)&((IMAGELISTDRAWPARAMS_ *)0)->fState)

typedef struct {
    HBITMAP hbmImage;
    HBITMAP hbmMask;
    int Unused1;
    int Unused2;
    RECT rcImage;
} IMAGEINFO_;

AWG(HBITMAP, CreateBitmap, (int, int, UINT, UINT, const void *))

static il_t *il_of(HIMAGELIST h)
{
    il_t *il = (il_t *)h;
    if (!il || il->magic != IL_MAGIC)
        return NULL;
    return il;
}

static uint32_t *il_img(il_t *il, int i) { return il->px + (size_t)i * (size_t)il->cx * (size_t)il->cy; }
static size_t il_npx(il_t *il) { return (size_t)il->cx * (size_t)il->cy; }

/* COLORREF 0x00BBGGRR <-> pixel 0x00RRGGBB */
static uint32_t cr_to_px(COLORREF c)
{
    return ((c & 0xFFu) << 16) | (c & 0xFF00u) | ((c >> 16) & 0xFFu);
}

static BOOL il_reserve(il_t *il, int n)
{
    if (n <= il->cap)
        return TRUE;
    int nc = il->cap ? il->cap : 4;
    while (nc < n)
        nc += il->grow > 0 ? il->grow : 4;
    if (nc < n)
        nc = n;
    size_t bytes = (size_t)nc * il_npx(il) * sizeof(uint32_t);
    uint32_t *np = realloc(il->px, bytes ? bytes : 1);
    if (!np)
        return FALSE;
    il->px = np;
    il->cap = nc;
    return TRUE;
}

/* appends `count` blank (transparent) images; returns the index of the first */
static int il_append(il_t *il, int count)
{
    if (count <= 0 || !il_reserve(il, il->n + count))
        return -1;
    int first = il->n;
    memset(il_img(il, first), 0, (size_t)count * il_npx(il) * sizeof(uint32_t));
    il->n += count;
    return first;
}

static int is_32(il_t *il) { return (il->flags & ILC_COLORMASK) == ILC_COLOR32; }

/* one image cell of a bitmap (column k) into image i of the list. mask: monochrome mask bitmap
 * (white = transparent) or NULL; key: colour key pixel (keyed = 1) */
static void il_store_cell(il_t *il, int i, const aw_surface *s, int k, const aw_surface *mask, int keyed,
                          uint32_t key)
{
    uint32_t *dst = il_img(il, i);
    int x0 = k * il->cx;
    int use_alpha = 0;
    if (is_32(il)) {
        for (int y = 0; y < il->cy && y < s->h && !use_alpha; y++) {
            const uint32_t *row = surface_row(s, y);
            for (int x = 0; x < il->cx && x0 + x < s->w; x++)
                if (row[x0 + x] >> 24) {
                    use_alpha = 1;
                    break;
                }
        }
    }
    for (int y = 0; y < il->cy; y++) {
        for (int x = 0; x < il->cx; x++) {
            uint32_t p = 0;
            int sx = x0 + x;
            if (y < s->h && sx < s->w) {
                uint32_t c = surface_row(s, y)[sx];
                if (use_alpha) {
                    p = c;
                } else if (keyed && (c & 0x00FFFFFFu) == key) {
                    /* the key colour becomes black, and transparent in a masked list */
                    p = (il->flags & ILC_MASK) ? 0 : 0xFF000000u;
                } else {
                    int transparent = 0;
                    if ((il->flags & ILC_MASK) && !keyed && mask && sx < mask->w && y < mask->h)
                        transparent = (surface_row(mask, y)[sx] & 0x00FFFFFFu) == 0x00FFFFFFu;
                    p = transparent ? 0 : (0xFF000000u | (c & 0x00FFFFFFu));
                }
            }
            dst[(size_t)y * (size_t)il->cx + (size_t)x] = p;
        }
    }
}

static int il_add_bitmap(il_t *il, HBITMAP image, HBITMAP mask, int keyed, COLORREF key)
{
    aw_surface *s = gdi_bitmap_surface(image);
    if (!s || il->cx <= 0 || il->cy <= 0)
        return -1;
    aw_surface *m = mask ? gdi_bitmap_surface(mask) : NULL;
    int count = s->w / il->cx;
    if (count <= 0)
        return -1;
    uint32_t k = 0;
    if (keyed)
        k = key == CLR_DEFAULT ? (surface_row(s, 0)[0] & 0x00FFFFFFu) : cr_to_px(key);
    int first = il_append(il, count);
    if (first < 0)
        return -1;
    for (int c = 0; c < count; c++)
        il_store_cell(il, first + c, s, c, m, keyed, k);
    if (keyed) { /* as comctl32, the key colour of the program's bitmap is changed to black too */
        RECT all = {0, 0, s->w, s->h};
        for (int y = 0; y < s->h; y++) {
            uint32_t *row = surface_row(s, y);
            for (int x = 0; x < s->w; x++)
                if ((row[x] & 0x00FFFFFFu) == k && !(row[x] >> 24))
                    row[x] = 0;
        }
        surface_mark_dirty(s, &all);
    }
    return first;
}

/* an icon scaled (box filter when shrinking, nearest when growing) into image i */
static void il_store_icon(il_t *il, int i, const aw_icon *ic)
{
    uint32_t *dst = il_img(il, i);
    int keep_alpha = (il->flags & ILC_MASK) || is_32(il);
    for (int y = 0; y < il->cy; y++) {
        int sy0 = (int)((long long)y * ic->h / il->cy), sy1 = (int)((long long)(y + 1) * ic->h / il->cy);
        if (sy1 <= sy0)
            sy1 = sy0 + 1;
        for (int x = 0; x < il->cx; x++) {
            int sx0 = (int)((long long)x * ic->w / il->cx), sx1 = (int)((long long)(x + 1) * ic->w / il->cx);
            if (sx1 <= sx0)
                sx1 = sx0 + 1;
            unsigned a = 0, r = 0, g = 0, b = 0, n = 0;
            for (int sy = sy0; sy < sy1 && sy < ic->h; sy++)
                for (int sx = sx0; sx < sx1 && sx < ic->w; sx++) {
                    uint32_t p = ic->argb[(size_t)sy * (size_t)ic->w + (size_t)sx];
                    unsigned pa = p >> 24;
                    a += pa;
                    r += ((p >> 16) & 0xFF) * pa;
                    g += ((p >> 8) & 0xFF) * pa;
                    b += (p & 0xFF) * pa;
                    n++;
                }
            uint32_t out = 0;
            if (n && a) {
                unsigned oa = a / n;
                out = (oa << 24) | ((r / a) << 16) | ((g / a) << 8) | (b / a);
            }
            if (!keep_alpha) { /* over black, opaque */
                unsigned oa = out >> 24;
                out = 0xFF000000u | ((((out >> 16) & 0xFF) * oa / 255) << 16) | ((((out >> 8) & 0xFF) * oa / 255) << 8) |
                      ((out & 0xFF) * oa / 255);
            }
            dst[(size_t)y * (size_t)il->cx + (size_t)x] = out;
        }
    }
}

static il_t *il_new(int cx, int cy, UINT flags, int initial, int grow)
{
    il_t *il = calloc(1, sizeof *il);
    if (!il)
        return NULL;
    il->magic = IL_MAGIC;
    il->cx = cx;
    il->cy = cy;
    il->flags = flags;
    il->grow = grow > 0 ? grow : 4;
    il->bk = CLR_NONE;
    for (int i = 0; i < 15; i++)
        il->overlay[i] = -1;
    if (initial > 0 && initial < 65536)
        il_reserve(il, initial);
    return il;
}

/* ------------------------------------------------------------------ drawing */
static uint32_t over(uint32_t dst, uint32_t src) /* straight alpha, src over dst */
{
    unsigned sa = src >> 24;
    if (sa == 255)
        return src;
    if (sa == 0)
        return dst;
    unsigned da = dst >> 24;
    unsigned oa = sa + da * (255 - sa) / 255;
    if (!oa)
        return 0;
    uint32_t out = oa << 24;
    for (int sh = 0; sh <= 16; sh += 8) {
        unsigned sc = (src >> sh) & 0xFF, dc = (dst >> sh) & 0xFF;
        unsigned c = (sc * sa + dc * da * (255 - sa) / 255) / oa;
        out |= (c > 255 ? 255 : c) << sh;
    }
    return out;
}

/* the core of every draw call (IMAGELISTDRAWPARAMS semantics) */
static BOOL il_draw(il_t *il, int i, HDC hdc, int x, int y, int w, int h, int xb, int yb, COLORREF bk, COLORREF fg,
                    UINT style, DWORD state, DWORD frame)
{
    if (!il || i < 0 || i >= il->n || !hdc)
        return FALSE;
    int scale = (style & ILD_SCALE) && w > 0 && h > 0;
    if (scale) {
        xb = yb = 0;
    } else {
        if (w <= 0)
            w = il->cx;
        if (h <= 0)
            h = il->cy;
    }
    int bw = scale ? il->cx : w, bh = scale ? il->cy : h;
    if (xb < 0 || yb < 0 || xb >= il->cx || yb >= il->cy)
        return TRUE;
    if (bw > il->cx - xb)
        bw = il->cx - xb;
    if (bh > il->cy - yb)
        bh = il->cy - yb;
    if (bw <= 0 || bh <= 0)
        return TRUE;
    if (!scale) {
        w = bw;
        h = bh;
    }
    uint32_t *buf = malloc((size_t)bw * (size_t)bh * sizeof(uint32_t));
    if (!buf)
        return FALSE;
    if (bk == CLR_DEFAULT)
        bk = il->bk;
    int transparent = (style & ILD_TRANSPARENT) || bk == CLR_NONE;
    int blend = (style & (ILD_BLEND25 | ILD_BLEND50)) && (il->flags & ILC_MASK) && fg != CLR_NONE;
    unsigned blend_w = (style & ILD_BLEND50) ? 128 : 64;
    uint32_t fgp = cr_to_px(fg == CLR_DEFAULT ? __aw_user32_GetSysColor(COLOR_HIGHLIGHT) : fg);
    uint32_t bkp = 0xFF000000u | cr_to_px(bk == CLR_NONE ? 0 : bk);
    int ov = (int)((style & ILD_OVERLAYMASK) >> 8);
    const uint32_t *ovimg = NULL;
    if (ov >= 1 && ov <= 15 && il->overlay[ov - 1] >= 0 && il->overlay[ov - 1] < il->n)
        ovimg = il_img(il, il->overlay[ov - 1]);
    const uint32_t *src = il_img(il, i);
    for (int yy = 0; yy < bh; yy++) {
        for (int xx = 0; xx < bw; xx++) {
            size_t si = (size_t)(yb + yy) * (size_t)il->cx + (size_t)(xb + xx);
            uint32_t p = src[si];
            if (style & ILD_MASK) { /* black where the image is opaque */
                p = (p >> 24) >= 128 ? 0xFF000000u : 0;
                if (!transparent && !(p >> 24))
                    p = bkp;
            } else {
                if (style & ILD_IMAGE)
                    p |= 0xFF000000u;
                if (ovimg)
                    p = over(p, ovimg[si]);
                if (blend && (p >> 24)) {
                    uint32_t q = p & 0xFF000000u;
                    for (int sh = 0; sh <= 16; sh += 8) {
                        unsigned c = (p >> sh) & 0xFF, f = (fgp >> sh) & 0xFF;
                        q |= ((c * (256 - blend_w) + f * blend_w) >> 8) << sh;
                    }
                    p = q;
                }
                if (state & ILS_SATURATE) {
                    unsigned r = (p >> 16) & 0xFF, g = (p >> 8) & 0xFF, b = p & 0xFF;
                    unsigned l = (r * 77 + g * 151 + b * 28) >> 8;
                    p = (p & 0xFF000000u) | (l << 16) | (l << 8) | l;
                }
                if (state & ILS_ALPHA)
                    p = (p & 0x00FFFFFFu) | (((p >> 24) * (frame & 0xFF) / 255) << 24);
                if (!transparent)
                    p = over(bkp, p);
            }
            buf[(size_t)yy * (size_t)bw + (size_t)xx] = p;
        }
    }
    gdi_draw_argb(hdc, x, y, w, h, buf, bw, bh);
    free(buf);
    return TRUE;
}

/* ------------------------------------------------------------------ API */
API(comctl32, HIMAGELIST, ImageList_Create, (int cx, int cy, UINT flags, int initial, int grow))
{
    if (cx < 0 || cy < 0 || cx > 32768 || cy > 32768)
        return NULL;
    return (HIMAGELIST)il_new(cx, cy, flags, initial, grow);
}

API(comctl32, BOOL, ImageList_Destroy, (HIMAGELIST h))
{
    il_t *il = il_of(h);
    if (!il)
        return FALSE;
    if (il->info_img)
        __aw_gdi32_DeleteObject(il->info_img);
    if (il->info_mask)
        __aw_gdi32_DeleteObject(il->info_mask);
    free(il->px);
    il->magic = 0;
    free(il);
    return TRUE;
}

API(comctl32, int, ImageList_GetImageCount, (HIMAGELIST h))
{
    il_t *il = il_of(h);
    return il ? il->n : 0;
}

API(comctl32, BOOL, ImageList_SetImageCount, (HIMAGELIST h, UINT count))
{
    il_t *il = il_of(h);
    if (!il || count > 0x100000)
        return FALSE;
    if ((int)count > il->n)
        return il_append(il, (int)count - il->n) >= 0;
    il->n = (int)count;
    return TRUE;
}

API(comctl32, int, ImageList_Add, (HIMAGELIST h, HBITMAP image, HBITMAP mask))
{
    il_t *il = il_of(h);
    if (!il)
        return -1;
    return il_add_bitmap(il, image, mask, 0, 0);
}

API(comctl32, int, ImageList_AddMasked, (HIMAGELIST h, HBITMAP image, COLORREF key))
{
    il_t *il = il_of(h);
    if (!il)
        return -1;
    return il_add_bitmap(il, image, NULL, 1, key);
}

API(comctl32, BOOL, ImageList_Replace, (HIMAGELIST h, int i, HBITMAP image, HBITMAP mask))
{
    il_t *il = il_of(h);
    if (!il || i < 0 || i >= il->n)
        return FALSE;
    aw_surface *s = gdi_bitmap_surface(image);
    if (!s)
        return FALSE;
    il_store_cell(il, i, s, 0, mask ? gdi_bitmap_surface(mask) : NULL, 0, 0);
    return TRUE;
}

API(comctl32, int, ImageList_ReplaceIcon, (HIMAGELIST h, int i, HICON icon))
{
    il_t *il = il_of(h);
    aw_icon *ic = aw_icon_from_handle(icon);
    if (!il || !ic || !ic->argb || ic->w <= 0 || ic->h <= 0 || i < -1 || i >= il->n)
        return -1;
    if (il->cx <= 0 || il->cy <= 0)
        return -1;
    if (i == -1) {
        i = il_append(il, 1);
        if (i < 0)
            return -1;
    }
    il_store_icon(il, i, ic);
    return i;
}

API(comctl32, int, ImageList_AddIcon, (HIMAGELIST h, HICON icon))
{
    return __aw_comctl32_ImageList_ReplaceIcon(h, -1, icon);
}

API(comctl32, BOOL, ImageList_Remove, (HIMAGELIST h, int i))
{
    il_t *il = il_of(h);
    if (!il || i < -1 || i >= il->n)
        return FALSE;
    if (i == -1) {
        il->n = 0;
        return TRUE;
    }
    memmove(il_img(il, i), il_img(il, i + 1), (size_t)(il->n - i - 1) * il_npx(il) * sizeof(uint32_t));
    il->n--;
    for (int k = 0; k < 15; k++) {
        if (il->overlay[k] == i)
            il->overlay[k] = -1;
        else if (il->overlay[k] > i)
            il->overlay[k]--;
    }
    return TRUE;
}

API(comctl32, BOOL, ImageList_GetIconSize, (HIMAGELIST h, int *cx, int *cy))
{
    il_t *il = il_of(h);
    if (!il || !cx || !cy)
        return FALSE;
    *cx = il->cx;
    *cy = il->cy;
    return TRUE;
}

/* changes the size and removes every image */
API(comctl32, BOOL, ImageList_SetIconSize, (HIMAGELIST h, int cx, int cy))
{
    il_t *il = il_of(h);
    if (!il || cx < 0 || cy < 0 || cx > 32768 || cy > 32768)
        return FALSE;
    il->n = 0;
    il->cap = 0;
    free(il->px);
    il->px = NULL;
    il->cx = cx;
    il->cy = cy;
    for (int k = 0; k < 15; k++)
        il->overlay[k] = -1;
    return TRUE;
}

API(comctl32, COLORREF, ImageList_SetBkColor, (HIMAGELIST h, COLORREF bk))
{
    il_t *il = il_of(h);
    if (!il)
        return CLR_NONE;
    COLORREF old = il->bk;
    il->bk = bk;
    return old;
}

API(comctl32, COLORREF, ImageList_GetBkColor, (HIMAGELIST h))
{
    il_t *il = il_of(h);
    return il ? il->bk : CLR_NONE;
}

API(comctl32, UINT, ImageList_GetFlags, (HIMAGELIST h))
{
    il_t *il = il_of(h);
    return il ? il->flags : 0;
}

API(comctl32, DWORD, ImageList_SetFlags, (HIMAGELIST h, UINT flags))
{
    il_t *il = il_of(h);
    if (!il)
        return 0;
    il->flags = flags;
    return 1;
}

API(comctl32, BOOL, ImageList_SetOverlayImage, (HIMAGELIST h, int image, int overlay))
{
    il_t *il = il_of(h);
    if (!il || overlay < 1 || overlay > 15 || image < -1 || image >= il->n)
        return FALSE;
    il->overlay[overlay - 1] = image;
    return TRUE;
}

API(comctl32, BOOL, ImageList_Draw, (HIMAGELIST h, int i, HDC hdc, int x, int y, UINT style))
{
    il_t *il = il_of(h);
    if (!il)
        return FALSE;
    return il_draw(il, i, hdc, x, y, 0, 0, 0, 0, CLR_DEFAULT, CLR_DEFAULT, style, 0, 0);
}

API(comctl32, BOOL, ImageList_DrawEx, (HIMAGELIST h, int i, HDC hdc, int x, int y, int dx, int dy, COLORREF bk,
                                       COLORREF fg, UINT style))
{
    il_t *il = il_of(h);
    if (!il)
        return FALSE;
    return il_draw(il, i, hdc, x, y, dx, dy, 0, 0, bk, fg, style, 0, 0);
}

API(comctl32, BOOL, ImageList_DrawIndirect, (IMAGELISTDRAWPARAMS_ *p))
{
    if (!p || p->cbSize < ILDP_V3_SIZE)
        return FALSE;
    il_t *il = il_of(p->himl);
    if (!il)
        return FALSE;
    DWORD state = 0, frame = 0;
    if (p->cbSize >= sizeof(IMAGELISTDRAWPARAMS_)) {
        state = p->fState;
        frame = p->Frame;
    }
    return il_draw(il, p->i, p->hdcDst, p->x, p->y, p->cx, p->cy, p->xBitmap, p->yBitmap, p->rgbBk, p->rgbFg,
                   p->fStyle, state, frame);
}

API(comctl32, HICON, ImageList_GetIcon, (HIMAGELIST h, int i, UINT flags))
{
    il_t *il = il_of(h);
    if (!il || i < 0 || i >= il->n || il->cx <= 0 || il->cy <= 0)
        return NULL;
    aw_icon *ic = aw_icon_alloc(il->cx, il->cy, 0);
    if (!ic)
        return NULL;
    const uint32_t *src = il_img(il, i);
    int ov = (int)((flags & ILD_OVERLAYMASK) >> 8);
    const uint32_t *ovimg = NULL;
    if (ov >= 1 && ov <= 15 && il->overlay[ov - 1] >= 0 && il->overlay[ov - 1] < il->n)
        ovimg = il_img(il, il->overlay[ov - 1]);
    for (size_t k = 0; k < il_npx(il); k++) {
        uint32_t p = src[k];
        if (ovimg)
            p = over(p, ovimg[k]);
        ic->argb[k] = p;
    }
    ic->hotx = il->cx / 2;
    ic->hoty = il->cy / 2;
    return (HICON)ic;
}

API(comctl32, BOOL, ImageList_GetImageRect, (HIMAGELIST h, int i, RECT *rc))
{
    il_t *il = il_of(h);
    if (!il || !rc || i < 0 || i >= il->n)
        return FALSE;
    rc->left = i * il->cx;
    rc->top = 0;
    rc->right = rc->left + il->cx;
    rc->bottom = il->cy;
    return TRUE;
}

/* bitmaps of the images as they are now: a row of cx-wide cells, the mask white where transparent */
API(comctl32, BOOL, ImageList_GetImageInfo, (HIMAGELIST h, int i, IMAGEINFO_ *info))
{
    il_t *il = il_of(h);
    if (!il || !info || i < 0 || i >= il->n || il->cx <= 0 || il->cy <= 0)
        return FALSE;
    int w = il->cx * il->n;
    aw_surface *si = il->info_img ? gdi_bitmap_surface(il->info_img) : NULL;
    if (!si || si->w != w || si->h != il->cy) {
        if (il->info_img)
            __aw_gdi32_DeleteObject(il->info_img);
        if (il->info_mask)
            __aw_gdi32_DeleteObject(il->info_mask);
        il->info_img = __aw_gdi32_CreateBitmap(w, il->cy, 1, 32, NULL);
        il->info_mask = __aw_gdi32_CreateBitmap(w, il->cy, 1, 1, NULL);
        si = il->info_img ? gdi_bitmap_surface(il->info_img) : NULL;
    }
    aw_surface *sm = il->info_mask ? gdi_bitmap_surface(il->info_mask) : NULL;
    if (!si || !sm)
        return FALSE;
    for (int k = 0; k < il->n; k++) {
        const uint32_t *src = il_img(il, k);
        for (int y = 0; y < il->cy; y++) {
            uint32_t *di = surface_row(si, y) + k * il->cx;
            uint32_t *dm = surface_row(sm, y) + k * il->cx;
            for (int x = 0; x < il->cx; x++) {
                uint32_t p = src[(size_t)y * (size_t)il->cx + (size_t)x];
                int masked = (il->flags & ILC_MASK) && !(p >> 24);
                di[x] = masked ? 0 : (is_32(il) ? p : (p & 0x00FFFFFFu));
                dm[x] = masked ? 0x00FFFFFFu : 0;
            }
        }
    }
    info->hbmImage = il->info_img;
    info->hbmMask = (il->flags & ILC_MASK) ? il->info_mask : NULL;
    info->Unused1 = info->Unused2 = 0;
    return __aw_comctl32_ImageList_GetImageRect(h, i, &info->rcImage);
}

API(comctl32, HIMAGELIST, ImageList_Duplicate, (HIMAGELIST h))
{
    il_t *il = il_of(h);
    if (!il)
        return NULL;
    il_t *d = il_new(il->cx, il->cy, il->flags, il->n, il->grow);
    if (!d)
        return NULL;
    if (il->n && il_append(d, il->n) < 0) {
        __aw_comctl32_ImageList_Destroy((HIMAGELIST)d);
        return NULL;
    }
    if (il->n)
        memcpy(d->px, il->px, (size_t)il->n * il_npx(il) * sizeof(uint32_t));
    d->bk = il->bk;
    memcpy(d->overlay, il->overlay, sizeof d->overlay);
    return (HIMAGELIST)d;
}

API(comctl32, BOOL, ImageList_Copy, (HIMAGELIST hdst, int idst, HIMAGELIST hsrc, int isrc, UINT flags))
{
    il_t *d = il_of(hdst), *s = il_of(hsrc);
    if (!d || !s || d->cx != s->cx || d->cy != s->cy)
        return FALSE;
    if (idst < 0 || idst >= d->n || isrc < 0 || isrc >= s->n)
        return FALSE;
    size_t bytes = il_npx(d) * sizeof(uint32_t);
    if (flags & ILCF_SWAP) {
        uint32_t *tmp = malloc(bytes ? bytes : 1);
        if (!tmp)
            return FALSE;
        memcpy(tmp, il_img(d, idst), bytes);
        memmove(il_img(d, idst), il_img(s, isrc), bytes);
        memcpy(il_img(s, isrc), tmp, bytes);
        free(tmp);
    } else {
        memmove(il_img(d, idst), il_img(s, isrc), bytes);
    }
    return TRUE;
}

/* a one-image list: image i1 of h1 with image i2 of h2 over it at (dx, dy) */
API(comctl32, HIMAGELIST, ImageList_Merge, (HIMAGELIST h1, int i1, HIMAGELIST h2, int i2, int dx, int dy))
{
    il_t *a = il_of(h1), *b = il_of(h2);
    if (!a || !b || i1 < 0 || i1 >= a->n || i2 < 0 || i2 >= b->n)
        return NULL;
    int x1 = 0, y1 = 0, x2 = dx, y2 = dy;
    if (dx < 0) {
        x1 = -dx;
        x2 = 0;
    }
    if (dy < 0) {
        y1 = -dy;
        y2 = 0;
    }
    int w = x1 + a->cx > x2 + b->cx ? x1 + a->cx : x2 + b->cx;
    int h = y1 + a->cy > y2 + b->cy ? y1 + a->cy : y2 + b->cy;
    il_t *m = il_new(w, h, a->flags | ILC_MASK, 1, 1);
    if (!m || il_append(m, 1) < 0) {
        if (m)
            __aw_comctl32_ImageList_Destroy((HIMAGELIST)m);
        return NULL;
    }
    uint32_t *dst = il_img(m, 0);
    const uint32_t *sa = il_img(a, i1), *sb = il_img(b, i2);
    for (int y = 0; y < a->cy; y++)
        memcpy(dst + (size_t)(y + y1) * (size_t)w + (size_t)x1, sa + (size_t)y * (size_t)a->cx,
               (size_t)a->cx * sizeof(uint32_t));
    for (int y = 0; y < b->cy; y++)
        for (int x = 0; x < b->cx; x++) {
            uint32_t *p = dst + (size_t)(y + y2) * (size_t)w + (size_t)(x + x2);
            *p = over(*p, sb[(size_t)y * (size_t)b->cx + (size_t)x]);
        }
    return (HIMAGELIST)m;
}

API(comctl32, HIMAGELIST, ImageList_LoadImageW, (HINSTANCE hi, LPCWSTR name, int cx, int grow, COLORREF key,
                                                 UINT type, UINT flags))
{
    HANDLE img = __aw_user32_LoadImageW(hi, name, type, type == IL_IMAGE_BITMAP ? 0 : cx,
                                        type == IL_IMAGE_BITMAP ? 0 : cx, flags);
    if (!img)
        return NULL;
    HIMAGELIST h = NULL;
    if (type == IL_IMAGE_BITMAP) {
        aw_surface *s = gdi_bitmap_surface((HBITMAP)img);
        if (s) {
            if (cx <= 0)
                cx = s->h;
            UINT f = ILC_COLOR32 | (key != CLR_NONE ? ILC_MASK : 0);
            h = __aw_comctl32_ImageList_Create(cx, s->h, f, cx > 0 ? s->w / cx : 0, grow);
            if (h) {
                if (key != CLR_NONE)
                    __aw_comctl32_ImageList_AddMasked(h, (HBITMAP)img, key);
                else
                    __aw_comctl32_ImageList_Add(h, (HBITMAP)img, NULL);
            }
        }
        __aw_gdi32_DeleteObject(img);
    } else {
        aw_icon *ic = aw_icon_from_handle((HICON)img);
        if (ic) {
            if (cx <= 0)
                cx = ic->w;
            h = __aw_comctl32_ImageList_Create(cx, cx, ILC_COLOR32 | ILC_MASK, 1, grow);
            if (h)
                __aw_comctl32_ImageList_ReplaceIcon(h, -1, (HICON)img);
        }
        __aw_user32_DestroyIcon((HICON)img);
    }
    return h;
}

API(comctl32, HIMAGELIST, ImageList_LoadImageA, (HINSTANCE hi, LPCSTR name, int cx, int grow, COLORREF key,
                                                 UINT type, UINT flags))
{
    if (IS_INTRESOURCE(name))
        return __aw_comctl32_ImageList_LoadImageW(hi, (LPCWSTR)name, cx, grow, key, type, flags);
    WCHAR *w = ctl_wstr(name);
    if (!w)
        return NULL;
    HIMAGELIST h = __aw_comctl32_ImageList_LoadImageW(hi, w, cx, grow, key, type, flags);
    ctl_wfree(w);
    return h;
}
ALIAS(comctl32, ImageList_LoadImage, __aw_comctl32_ImageList_LoadImageA)

/* ------------------------------------------------------------------ for the controls */
BOOL ctl_il_draw(HIMAGELIST h, int i, HDC hdc, int x, int y, int disabled)
{
    il_t *il = il_of(h);
    if (!il || i < 0 || i >= il->n)
        return FALSE;
    return il_draw(il, i, hdc, x, y, 0, 0, 0, 0, CLR_NONE, CLR_NONE, ILD_TRANSPARENT,
                   disabled ? (ILS_SATURATE | ILS_ALPHA) : 0, disabled ? 110 : 0);
}

BOOL ctl_il_size(HIMAGELIST h, int *cx, int *cy)
{
    il_t *il = il_of(h);
    if (!il)
        return FALSE;
    *cx = il->cx;
    *cy = il->cy;
    return TRUE;
}
