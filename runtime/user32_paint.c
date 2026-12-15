/* user32 core - update regions, paint messages, DCs, back-buffer flushing (S5).
 * Update regions are in client coordinates (origin at the client's top-left), like Windows. */
#include "user32_int.h"

#define ERR_INVALID_WINDOW 1400
#define RDW_INVALIDATE 0x0001
#define RDW_INTERNALPAINT 0x0002
#define RDW_ERASE 0x0004
#define RDW_VALIDATE 0x0008
#define RDW_NOERASE 0x0020
#define RDW_NOCHILDREN 0x0040
#define RDW_ALLCHILDREN 0x0080
#define RDW_UPDATENOW 0x0100
#define RDW_ERASENOW 0x0200
#define DCX_WINDOW 0x0001

static aw_win *from(HWND h) { return aw_win_from_hwnd(h); }

static void client_size(const aw_win *w, int *cw, int *ch)
{
    *cw = w->client.right - w->client.left;
    *ch = w->client.bottom - w->client.top;
    if (*cw < 0) *cw = 0;
    if (*ch < 0) *ch = 0;
}

static RECT client_rect(const aw_win *w)
{
    int cw, ch;
    client_size(w, &cw, &ch);
    RECT r = {0, 0, cw, ch};
    return r;
}

/* ------------------------------------------------------------------ invalidation */
/* the visible children of a window without WS_CLIPCHILDREN, where they meet area (its client coords) */
static void invalidate_children_rect(aw_win *w, const RECT *area, int erase)
{
    if (w->style & WS_CLIPCHILDREN)
        return;
    for (HWND c = w->first_child; c;) {
        aw_win *cw = from(c);
        if (!cw)
            break;
        if (cw->visible) {
            RECT r = *area, cr = cw->rect;
            if (r.left < cr.left) r.left = cr.left;
            if (r.top < cr.top) r.top = cr.top;
            if (r.right > cr.right) r.right = cr.right;
            if (r.bottom > cr.bottom) r.bottom = cr.bottom;
            if (r.left < r.right && r.top < r.bottom) {
                RECT local = {r.left - cr.left, r.top - cr.top, r.right - cr.left, r.bottom - cr.top};
                aw_invalidate(cw, &local, erase);
            }
        }
        c = cw->next_sib;
    }
}
static void invalidate_self(aw_win *w, const RECT *r, int erase, RECT *done)
{
    memset(done, 0, sizeof *done);
    if (!w || w->destroyed)
        return;
    RECT cr = client_rect(w), rc;
    if (r) {
        rc = *r;
        if (rc.left < cr.left) rc.left = cr.left;
        if (rc.top < cr.top) rc.top = cr.top;
        if (rc.right > cr.right) rc.right = cr.right;
        if (rc.bottom > cr.bottom) rc.bottom = cr.bottom;
    } else {
        rc = cr;
    }
    if (rc.left >= rc.right || rc.top >= rc.bottom)
        return;
    rgn_union_rect(&w->update, &rc);
    if (erase)
        w->erase_pending = 1;
    *done = rc;
}

/* As on Windows, invalidating a window without WS_CLIPCHILDREN also invalidates its children there:
 * the window paints over them, so they paint again after it. Painting alone invalidates nothing. */
void aw_invalidate(aw_win *w, const RECT *r, int erase)
{
    RECT rc;
    invalidate_self(w, r, erase, &rc);
    if (rc.left < rc.right && rc.top < rc.bottom)
        invalidate_children_rect(w, &rc, erase);
}

void aw_invalidate_rgn(aw_win *w, const aw_region *r, int erase)
{
    if (!w || !r)
        return;
    for (int i = 0; i < r->n; i++)
        aw_invalidate(w, &r->r[i], erase);
}

static void validate(aw_win *w, const RECT *r)
{
    if (!r) {
        rgn_clear(&w->update);
        w->erase_pending = 0;
        return;
    }
    rgn_subtract_rect(&w->update, r);
    if (rgn_is_empty(&w->update))
        w->erase_pending = 0;
}

/* ------------------------------------------------------------------ WM_PAINT generation */
static int paint_pending(aw_win *w)
{
    return !w->destroyed && w->used && !w->is_message && (!rgn_is_empty(&w->update) || w->erase_pending) &&
           aw_is_visible(w);
}

/* Windows with a pending paint whose ancestors have none; parents are painted before children. */
int aw_gen_paint(HWND *out)
{
    DWORD me = aw_current_tid();
    for (int i = 0; i < aw_win_limit; i++) {
        aw_win *w = aw_win_slot(i);
        if (!w->used || w->tid != me || !paint_pending(w))
            continue;
        int blocked = 0;
        for (aw_win *p = w->parent ? from(w->parent) : NULL; p && !blocked; p = p->parent ? from(p->parent) : NULL)
            if (paint_pending(p))
                blocked = 1;
        if (!blocked) {
            *out = w->hwnd;
            return 1;
        }
    }
    return 0;
}

/* Runs WM_PAINT now (UpdateWindow) and drops whatever the handler left invalid. */
void aw_paint_now(aw_win *w)
{
    if (!w || !paint_pending(w))
        return;
    if (w->nc_invalid) {
        w->nc_invalid = 0;
        aw_nc_paint(w);
    }
    aw_call_proc(w, WM_PAINT, 0, 0, w->unicode);
    aw_win *ww = from(w->hwnd);
    if (ww) {
        rgn_clear(&ww->update);
        ww->erase_pending = 0;
    }
}

/* ------------------------------------------------------------------ scrolling */
extern BOOL WINAPI __aw_user32_HideCaret(HWND);
extern BOOL WINAPI __aw_user32_ShowCaret(HWND);

/* Copies the pixels of region dst (surface coords) from (x - dx, y - dy). */
static void move_pixels(aw_surface *s, const aw_region *dst, int dx, int dy)
{
    if (rgn_is_empty(dst))
        return;
    RECT bb;
    rgn_bbox(dst, &bb);
    size_t w = (size_t)(bb.right - bb.left), h = (size_t)(bb.bottom - bb.top);
    uint32_t *tmp = malloc(w * h * sizeof *tmp); /* source and destination overlap */
    if (!tmp)
        return;
    for (int y = bb.top; y < bb.bottom; y++) {
        int sy = y - dy;
        if (sy < 0 || sy >= s->h)
            continue;
        for (int x = bb.left; x < bb.right; x++)
            if (x - dx >= 0 && x - dx < s->w)
                tmp[(size_t)(y - bb.top) * w + (x - bb.left)] = surface_row(s, sy)[x - dx];
    }
    for (int i = 0; i < dst->n; i++) {
        RECT r = dst->r[i];
        for (int y = r.top; y < r.bottom; y++)
            memcpy(surface_row(s, y) + r.left, tmp + (size_t)(y - bb.top) * w + (r.left - bb.left),
                   (size_t)(r.right - r.left) * sizeof *tmp);
        surface_mark_dirty(s, &r);
    }
    free(tmp);
}

/* ScrollWindow: moves the pixels of `scroll` (client coords; NULL: the whole client area, and then the
 * child windows move too) by (dx, dy), clipped to `clip`, and invalidates with erase what the copy
 * could not provide. A pending update area moves with its content. */
API(user32, BOOL, ScrollWindow, (HWND h, int dx, int dy, const RECT *scroll, const RECT *clip))
{
    aw_win *w = from(h);
    if (!w) {
        aw_set_last_error(ERR_INVALID_WINDOW);
        return FALSE;
    }
    if (!dx && !dy)
        return TRUE;
    RECT cr = client_rect(w);
    aw_region src, cl, inv, stale;
    rgn_init(&src);
    rgn_init(&cl);
    rgn_init(&inv);
    rgn_init(&stale);
    rgn_set_rect(&src, &cr);
    if (scroll)
        rgn_intersect_rect(&src, scroll);
    rgn_set_rect(&cl, &cr);
    if (clip)
        rgn_intersect_rect(&cl, clip);
    /* the area that loses its content or receives other content */
    rgn_copy(&inv, &src);
    rgn_offset(&inv, dx, dy);
    rgn_union(&inv, &src);
    rgn_intersect(&inv, &cl);
    rgn_copy(&stale, &w->update);
    rgn_intersect(&stale, &src);

    BOOL caret = __aw_user32_HideCaret(h);
    aw_win *top = aw_top_ancestor(w);
    if (top && top->surf && aw_is_visible(w)) {
        aw_region vis, good, from_rgn;
        rgn_init(&vis);
        rgn_init(&good);
        rgn_init(&from_rgn);
        int ox, oy;
        aw_win_client_origin(w, &ox, &oy);
        aw_visible_region(w, &vis);
        if (scroll) /* the children stay where they are: their pixels are not content to move */
            for (HWND c = w->first_child; c;) {
                aw_win *cw = from(c);
                if (!cw)
                    break;
                if (cw->visible) {
                    RECT r = {cw->rect.left + ox, cw->rect.top + oy, cw->rect.right + ox, cw->rect.bottom + oy};
                    rgn_subtract_rect(&vis, &r);
                }
                c = cw->next_sib;
            }
        /* destination pixels whose source is visible and painted */
        rgn_copy(&from_rgn, &src);
        rgn_subtract(&from_rgn, &stale);
        rgn_offset(&from_rgn, ox, oy);
        rgn_intersect(&from_rgn, &vis);
        rgn_offset(&from_rgn, dx, dy);
        rgn_copy(&good, &cl);
        rgn_offset(&good, ox, oy);
        rgn_intersect(&good, &vis);
        rgn_intersect(&good, &from_rgn);
        move_pixels(top->surf, &good, dx, dy);
        rgn_offset(&good, -ox, -oy);
        rgn_subtract(&inv, &good);
        for (int i = 0; i < good.n; i++) /* the pixels moved over any child there */
            invalidate_children_rect(w, &good.r[i], 0);
        rgn_free(&vis);
        rgn_free(&good);
        rgn_free(&from_rgn);
    }
    rgn_offset(&stale, dx, dy);
    rgn_intersect(&stale, &cl);
    rgn_union(&inv, &stale);
    aw_invalidate_rgn(w, &inv, 1);
    rgn_free(&src);
    rgn_free(&cl);
    rgn_free(&inv);
    rgn_free(&stale);

    if (!scroll)
        for (HWND c = w->first_child; c;) {
            aw_win *cw = from(c);
            if (!cw)
                break;
            HWND next = cw->next_sib;
            /* SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE */
            __aw_user32_SetWindowPos(c, NULL, cw->rect.left + dx, cw->rect.top + dy, 0, 0, 0x0001 | 0x0004 | 0x0010);
            c = next;
        }
    if (caret)
        __aw_user32_ShowCaret(h);
    return TRUE;
}

/* ------------------------------------------------------------------ DCs */
/* A GDI DC on the window's back buffer, clipped to vis (surface coords). */
HDC aw_dc_for(aw_win *w, const aw_region *vis, int window_dc)
{
    aw_win *top = aw_top_ancestor(w);
    if (!top || !top->surf)
        return NULL;
    int ox, oy;
    if (window_dc)
        aw_win_origin(w, &ox, &oy);
    else
        aw_win_client_origin(w, &ox, &oy);
    return gdi_create_window_dc(w->hwnd, top->surf, ox, oy, vis);
}

/* Background erase of clip (surface coords) with a brush: system colours go straight to pixels. */
void aw_erase_bkgnd(aw_win *w, aw_win *top, const aw_region *clip, HBRUSH brush)
{
    if (!top || !top->surf || !clip)
        return;
    if (IS_INTRESOURCE(brush)) {
        uint32_t px = aw_px(aw_syscolor((int)(uintptr_t)brush - 1));
        aw_surface *s = top->surf;
        for (int i = 0; i < clip->n; i++) {
            RECT c = clip->r[i];
            if (c.left < 0) c.left = 0;
            if (c.top < 0) c.top = 0;
            if (c.right > s->w) c.right = s->w;
            if (c.bottom > s->h) c.bottom = s->h;
            if (c.left >= c.right || c.top >= c.bottom)
                continue;
            for (int y = c.top; y < c.bottom; y++) {
                uint32_t *row = surface_row(s, y);
                for (int x = c.left; x < c.right; x++)
                    row[x] = px;
            }
            surface_mark_dirty(s, &c);
        }
        return;
    }
    HDC hdc = aw_dc_for(w, clip, 0);
    if (!hdc)
        return;
    RECT cr = client_rect(w);
    __aw_user32_FillRect(hdc, &cr, brush);
    gdi_delete_window_dc(hdc);
}

API(user32, HDC, BeginPaint, (HWND h, PAINTSTRUCT *ps))
{
    aw_win *w = from(h);
    if (!w || !ps)
        return NULL;
    memset(ps, 0, sizeof *ps);
    aw_win *top = aw_top_ancestor(w);
    if (!top || !top->surf)
        return NULL;
    aw_region vis;
    rgn_init(&vis);
    aw_visible_region(w, &vis);
    int ox, oy;
    aw_win_client_origin(w, &ox, &oy);
    /* update region in surface coords, intersected with what is visible */
    aw_region upd;
    rgn_init(&upd);
    for (int i = 0; i < w->update.n; i++) {
        RECT r = w->update.r[i];
        r.left += ox; r.right += ox; r.top += oy; r.bottom += oy;
        rgn_union_rect(&upd, &r);
    }
    rgn_intersect(&vis, &upd);
    rgn_free(&upd);
    RECT bb = {0, 0, 0, 0};
    rgn_bbox(&w->update, &bb);
    ps->rcPaint = bb;
    ps->fErase = w->erase_pending ? TRUE : FALSE;
    rgn_copy(&w->clip, &vis);
    w->clip_active = 1;
    HDC hdc = gdi_create_window_dc(w->hwnd, top->surf, ox, oy, &vis);
    rgn_free(&vis);
    ps->hdc = hdc;
    validate(w, NULL);
    if (ps->fErase) {
        aw_call_proc(w, WM_ERASEBKGND, (WPARAM)(uintptr_t)hdc, 0, w->unicode);
    }
    return hdc;
}

API(user32, BOOL, EndPaint, (HWND h, const PAINTSTRUCT *ps))
{
    aw_win *w = from(h);
    if (ps && ps->hdc && gdi_is_window_dc(ps->hdc))
        gdi_delete_window_dc(ps->hdc);
    if (w) {
        w->clip_active = 0;
        rgn_clear(&w->clip);
    }
    return TRUE;
}

/* visible region and origin of a live GetDC DC, recomputed after geometry changes */
static void live_dc_refresh(HDC hdc, HWND h)
{
    aw_win *w = from(h);
    if (!w)
        return;
    aw_region vis;
    rgn_init(&vis);
    int ox, oy;
    aw_visible_region(w, &vis);
    aw_win_client_origin(w, &ox, &oy);
    gdi_window_dc_reset(hdc, ox, oy, &vis);
    rgn_free(&vis);
}

API(user32, HDC, GetDCEx, (HWND h, HRGN clip, DWORD flags))
{
    (void)clip;
    aw_win *w = from(h);
    if (!w)
        return NULL;
    aw_region vis;
    rgn_init(&vis);
    if (flags & DCX_WINDOW) {
        RECT wr;
        aw_win_surf_rect(w, &wr);
        rgn_set_rect(&vis, &wr);
        aw_clip_chain(w, &vis);
        HDC hdc = aw_dc_for(w, &vis, 1);
        rgn_free(&vis);
        return hdc;
    }
    aw_visible_region(w, &vis);
    HDC hdc = aw_dc_for(w, &vis, 0);
    rgn_free(&vis);
    if (hdc) {
        aw_live_dc_refresh = live_dc_refresh;
        gdi_window_dc_set_live(hdc);
    }
    return hdc;
}

extern HDC WINAPI __aw_gdi32_CreateDCW(LPCWSTR, LPCWSTR, LPCWSTR, const void *); /* stk_gdi.c */
extern BOOL WINAPI __aw_gdi32_DeleteDC(HDC);

API(user32, HDC, GetDC, (HWND h))
{
    if (!h) /* the screen: a display DC that answers GetDeviceCaps; drawing on it does not reach the screen */
        return __aw_gdi32_CreateDCW(u"DISPLAY", NULL, NULL, NULL);
    return __aw_user32_GetDCEx(h, NULL, 0);
}

API(user32, HDC, GetWindowDC, (HWND h))
{
    if (!h)
        return NULL;
    return __aw_user32_GetDCEx(h, NULL, DCX_WINDOW);
}

API(user32, int, ReleaseDC, (HWND h, HDC hdc))
{
    if (!hdc)
        return 0;
    if (!h && !gdi_is_window_dc(hdc)) /* GetDC(NULL) */
        return __aw_gdi32_DeleteDC(hdc) ? 1 : 0;
    if (!gdi_is_window_dc(hdc))
        return 0;
    gdi_delete_window_dc(hdc);
    return 1;
}

API(user32, HWND, WindowFromDC, (HDC hdc))
{
    return gdi_is_window_dc(hdc) ? gdi_dc_window(hdc) : NULL;
}

/* ------------------------------------------------------------------ invalidation API */
API(user32, BOOL, InvalidateRect, (HWND h, const RECT *r, BOOL erase))
{
    aw_win *w = from(h);
    if (!w)
        return FALSE;
    aw_invalidate(w, r, erase);
    return TRUE;
}

API(user32, BOOL, InvalidateRgn, (HWND h, HRGN rgn, BOOL erase))
{
    (void)rgn;
    aw_win *w = from(h);
    if (!w)
        return FALSE;
    aw_invalidate(w, NULL, erase); /* region handles are not read; the whole client is invalidated */
    return TRUE;
}

API(user32, BOOL, ValidateRect, (HWND h, const RECT *r))
{
    aw_win *w = from(h);
    if (!w)
        return FALSE;
    if (!r) {
        validate(w, NULL);
        return TRUE;
    }
    validate(w, r);
    return TRUE;
}

API(user32, BOOL, ValidateRgn, (HWND h, HRGN rgn))
{
    (void)rgn;
    aw_win *w = from(h);
    if (!w)
        return FALSE;
    validate(w, NULL);
    return TRUE;
}

API(user32, BOOL, UpdateWindow, (HWND h))
{
    aw_win *w = from(h);
    if (!w)
        return FALSE;
    aw_paint_now(w);
    return TRUE;
}

static void redraw_children(aw_win *w, const RECT *r, int erase)
{
    for (HWND c = w->first_child; c;) {
        aw_win *cw = from(c);
        if (!cw)
            break;
        aw_invalidate(cw, NULL, erase);
        redraw_children(cw, NULL, erase);
        c = cw->next_sib;
    }
    (void)r;
}

API(user32, BOOL, RedrawWindow, (HWND h, const RECT *r, HRGN rgn, UINT flags))
{
    (void)rgn;
    aw_win *w = from(h);
    if (!w)
        return FALSE;
    if (flags & RDW_VALIDATE)
        validate(w, r);
    if (flags & RDW_INVALIDATE) {
        int erase = (flags & RDW_NOERASE) ? 0 : (flags & RDW_ERASE) ? 1 : 0;
        RECT done;
        if (flags & RDW_NOCHILDREN)
            invalidate_self(w, r, erase, &done);
        else
            aw_invalidate(w, r, erase);
    }
    if (flags & RDW_ALLCHILDREN)
        redraw_children(w, r, (flags & RDW_NOERASE) ? 0 : 1);
    if (flags & (RDW_UPDATENOW | RDW_ERASENOW)) {
        aw_win *ww = from(h);
        if (ww) aw_paint_now(ww);
    }
    return TRUE;
}

API(user32, int, GetUpdateRect, (HWND h, RECT *r, BOOL erase))
{
    (void)erase;
    aw_win *w = from(h);
    if (!w)
        return 0;
    int pending = !rgn_is_empty(&w->update);
    if (r) {
        RECT bb = {0, 0, 0, 0};
        rgn_bbox(&w->update, &bb);
        *r = bb;
    }
    return pending;
}

API(user32, int, GetUpdateRgn, (HWND h, HRGN rgn, BOOL erase))
{
    (void)rgn; (void)erase;
    aw_win *w = from(h);
    return w ? !rgn_is_empty(&w->update) : 0;
}

API(user32, BOOL, LockWindowUpdate, (HWND h))
{
    (void)h;
    return TRUE;
}

/* ------------------------------------------------------------------ back-buffer flush */
/* Sends the dirty part of every visible top-level back buffer to its X window. */
void aw_flush_all(void)
{
    int any = 0;
    for (int i = 0; i < aw_win_limit; i++) {
        aw_win *w = aw_win_slot(i);
        if (!w->used || w->destroyed || w->parent || !w->surf || !w->xwin || !w->visible)
            continue;
        if (!w->surf->has_dirty)
            continue;
        plat_put(w->xwin, w->surf, &w->surf->dirty);
        w->surf->has_dirty = 0;
        memset(&w->surf->dirty, 0, sizeof w->surf->dirty);
        any = 1;
    }
    if (any)
        plat_flush();
}

void aw_atexit_gui_paint(void) { aw_flush_all(); }
