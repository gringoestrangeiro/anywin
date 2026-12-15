/* anywin surfaces (gui.h surface_*): 32bpp 0x00RRGGBB pixel buffers with a dirty rectangle.
 * Rectangles follow Win32 conventions: right and bottom are exclusive. */
#include "gui.h"

static void dirty_union(aw_surface *s, const RECT *c)
{
    if (!s->has_dirty) {
        s->dirty = *c;
        s->has_dirty = 1;
        return;
    }
    if (c->left < s->dirty.left)
        s->dirty.left = c->left;
    if (c->top < s->dirty.top)
        s->dirty.top = c->top;
    if (c->right > s->dirty.right)
        s->dirty.right = c->right;
    if (c->bottom > s->dirty.bottom)
        s->dirty.bottom = c->bottom;
}

aw_surface *surface_new(int w, int h)
{
    if (w < 0)
        w = 0;
    if (h < 0)
        h = 0;
    aw_surface *s = calloc(1, sizeof *s);
    if (!s)
        aw_fatal("surface: out of memory");
    s->px = calloc((size_t)w * (size_t)h + 1, sizeof(uint32_t));
    if (!s->px)
        aw_fatal("surface: out of memory");
    s->w = w;
    s->h = h;
    s->stride = w;
    s->owns_px = 1;
    return s;
}

aw_surface *surface_wrap(uint32_t *px, int w, int h, int stride)
{
    aw_surface *s = calloc(1, sizeof *s);
    if (!s)
        aw_fatal("surface: out of memory");
    s->px = px;
    s->w = w;
    s->h = h;
    s->stride = stride;
    s->owns_px = 0;
    return s;
}

void surface_free(aw_surface *s)
{
    if (!s)
        return;
    if (s->owns_px)
        free(s->px);
    free(s->mem);
    if (s->copy) {
        free(s->copy->bits);
        free(s->copy->seen);
        free(s->copy);
    }
    free(s);
}

void surface_resize(aw_surface *s, int w, int h)
{
    if (w < 0)
        w = 0;
    if (h < 0)
        h = 0;
    if (!s->owns_px) {
        /* wrapped memory keeps its stride; the owner guarantees the storage */
        s->w = w;
        s->h = h;
        return;
    }
    uint32_t *np = malloc(((size_t)w * (size_t)h + 1) * sizeof(uint32_t));
    if (!np)
        aw_fatal("surface: out of memory");
    for (size_t i = 0; i < (size_t)w * (size_t)h; i++)
        np[i] = 0x00FFFFFFu;
    int cw = s->w < w ? s->w : w, ch = s->h < h ? s->h : h;
    for (int y = 0; y < ch; y++)
        memcpy(np + (size_t)y * (size_t)w, surface_row(s, y), sizeof(uint32_t) * (size_t)cw);
    free(s->px);
    s->px = np;
    s->w = w;
    s->h = h;
    s->stride = w;
    if (s->has_dirty) {
        RECT all = {0, 0, w, h};
        RECT d = s->dirty;
        if (d.left < all.left)
            d.left = all.left;
        if (d.top < all.top)
            d.top = all.top;
        if (d.right > all.right)
            d.right = all.right;
        if (d.bottom > all.bottom)
            d.bottom = all.bottom;
        if (d.left < d.right && d.top < d.bottom)
            s->dirty = d;
        else
            s->has_dirty = 0;
    }
}

static size_t copy_row(const aw_surface *s, int y)
{
    return (size_t)(s->copy->top_down ? y : s->h - 1 - y) * (size_t)s->copy->stride;
}

void surface_copy_in(aw_surface *s)
{
    aw_surface_copy *c = s->copy;
    if (!c || !memcmp(c->bits, c->seen, (size_t)c->stride * (size_t)s->h))
        return;
    for (int y = 0; y < s->h; y++) {
        size_t at = copy_row(s, y);
        if (!memcmp(c->bits + at, c->seen + at, (size_t)c->stride))
            continue;
        const uint8_t *b = c->bits + at;
        uint32_t *px = surface_row(s, y);
        for (int x = 0; x < s->w; x++, b += 3)
            px[x] = b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16);
        memcpy(c->seen + at, c->bits + at, (size_t)c->stride);
    }
}

static void copy_out(aw_surface *s, const RECT *r)
{
    aw_surface_copy *c = s->copy;
    for (int y = r->top; y < r->bottom; y++) {
        size_t at = copy_row(s, y) + (size_t)r->left * 3;
        const uint32_t *px = surface_row(s, y);
        uint8_t *b = c->bits + at, *o = c->seen + at;
        for (int x = r->left; x < r->right; x++, b += 3, o += 3) {
            b[0] = o[0] = (uint8_t)px[x];
            b[1] = o[1] = (uint8_t)(px[x] >> 8);
            b[2] = o[2] = (uint8_t)(px[x] >> 16);
        }
    }
}

void surface_mark_dirty(aw_surface *s, const RECT *r)
{
    if (!s || !r)
        return;
    RECT c = *r;
    if (c.left < 0)
        c.left = 0;
    if (c.top < 0)
        c.top = 0;
    if (c.right > s->w)
        c.right = s->w;
    if (c.bottom > s->h)
        c.bottom = s->h;
    if (c.left >= c.right || c.top >= c.bottom)
        return;
    if (s->copy)
        copy_out(s, &c);
    dirty_union(s, &c);
}
