/* anywin runtime - comctl32 msctls_statusbar32 (STATUSCLASSNAME), CreateStatusWindowA/W and
 * DrawStatusTextA/W.
 *
 * A status bar has up to 256 parts laid out from SB_SETPARTS right edges (-1: up to the right
 * edge of the control), plus the simple-mode part (SB_SIMPLE, part index 255 = SB_SIMPLEID).
 * Each part holds a caption (UTF-16; the A messages convert, ANSI being UTF-8 in this runtime),
 * its SBT_* drawing flags, an icon and a tooltip text. SBT_OWNERDRAW parts keep the program's
 * 32/64-bit value instead of a caption and are drawn by the parent through WM_DRAWITEM
 * (CtlType 0, itemID = part, itemData = the value), as comctl32 does. In a caption a tab moves
 * the rest to the centre and a second tab to the right edge, unless SBT_NOTABPARSING.
 *
 * Geometry follows comctl32: the height is the larger of the font height plus its internal
 * leading and SB_SETMINHEIGHT (at least SM_CYSIZE), plus the 2-pixel border; SB_GETBORDERS gives
 * 0, 2, 2. Unless CCS_NORESIZE is set the control places itself across the bottom of the parent's
 * client area at creation and on WM_SIZE (a parent forwards its own). SBARS_SIZEGRIP draws the
 * grip and makes that corner size the parent (WM_NCHITTEST HTBOTTOMRIGHT, the press forwarded to
 * the parent). Clicks are reported as NM_CLICK / NM_DBLCLK / NM_RCLICK / NM_RDBLCLK with an
 * NMMOUSE whose dwItemSpec is the part. Not implemented: the tooltips of SBARS_TOOLTIPS (the
 * texts are stored and returned). */
#include "ctl.h"
#include <stdlib.h>
#include <string.h>

#define SB_SIMPLEID 0x00FF
#define SB_GETICON (WM_USER + 20)
#define SB_SETBKCOLOR CCM_SETBKCOLOR
#define SBN_FIRST 0xFFFFFC90 /* (0U - 880U) */
#define SBN_SIMPLEMODECHANGE (SBN_FIRST - 0)
#define SB_MAX_PARTS 256

#define SB_SIZE_RESTORED 0
#define SB_SIZE_MAXIMIZED 2
#define SB_HTBOTTOMRIGHT 17
#define SB_WM_NCLBUTTONDOWN 0x00A1
#define SB_SM_CXVSCROLL 2
#define SB_SM_CYSIZE 31
#define SB_SM_CYBORDER 6
#define SB_WS_MAXIMIZE 0x01000000
#define SB_CCS_NORESIZE 0x00000004
#define SB_CCS_NOPARENTALIGN 0x00000008
#define SB_CCS_TOP 0x00000001
#define SB_DI_NORMAL 3

#define SB_HORZ_BORDER 0
#define SB_VERT_BORDER 2
#define SB_HORZ_GAP 2
#define SB_TEXT_PAD 3

typedef struct {
    LPVOID lpCreateParams;
    HINSTANCE hInstance;
    HMENU hMenu;
    HWND hwndParent;
    int cy, cx, y, x;
    LONG style;
    LPCWSTR lpszName;
    LPCWSTR lpszClass;
    DWORD dwExStyle;
} sb_createstruct;

typedef struct {
    NMHDR hdr;
    DWORD_PTR dwItemSpec;
    DWORD_PTR dwItemData;
    POINT pt;
    LPARAM dwHitInfo;
} sb_nmmouse;

typedef struct {
    int right;      /* SB_SETPARTS coordinate, -1 = the right edge */
    WCHAR *text;    /* owned; NULL for owner-drawn parts */
    LPARAM data;    /* SBT_OWNERDRAW value */
    UINT style;     /* SBT_* */
    HICON icon;
    WCHAR *tip;
    RECT rc;
} sb_part;

typedef struct {
    HWND hwnd, notify;
    sb_part *parts;
    int n;
    sb_part simple;
    int is_simple;
    int min_h;
    int height;
    COLORREF bk;
    int unicode;
    int in_size;
} sb_t;

static sb_t *sb_of(HWND hwnd) { return (sb_t *)ctl_get(hwnd); }
static DWORD sb_style(sb_t *s) { return (DWORD)__aw_user32_GetWindowLongW(s->hwnd, GWL_STYLE); }

static int grip_w(void) { return __aw_user32_GetSystemMetrics(SB_SM_CXVSCROLL) + 1; }

/* ------------------------------------------------------------------ geometry */
static int sb_compute_height(sb_t *s)
{
    HDC hdc = __aw_user32_GetDC(s->hwnd);
    TEXTMETRICW tm;
    int th = 13, lead = 2;
    if (hdc) {
        HGDIOBJ old = __aw_gdi32_SelectObject(hdc, ctl_font(s->hwnd));
        if (__aw_gdi32_GetTextMetricsW(hdc, &tm)) {
            th = tm.tmHeight;
            lead = tm.tmInternalLeading ? tm.tmInternalLeading : 2;
        }
        __aw_gdi32_SelectObject(hdc, old);
        __aw_user32_ReleaseDC(s->hwnd, hdc);
    }
    int h = th + lead + 2 * __aw_user32_GetSystemMetrics(SB_SM_CYBORDER);
    if (h < s->min_h)
        h = s->min_h;
    return h + SB_VERT_BORDER;
}

static void sb_bounds(sb_t *s)
{
    RECT cr;
    __aw_user32_GetClientRect(s->hwnd, &cr);
    RECT r = cr;
    r.top += SB_VERT_BORDER;
    if (sb_style(s) & SBARS_SIZEGRIP)
        r.right -= grip_w();
    s->simple.rc = r;
    s->simple.rc.left = SB_HORZ_BORDER;
    for (int i = 0; i < s->n; i++) {
        sb_part *p = &s->parts[i];
        p->rc = r;
        p->rc.left = i == 0 ? SB_HORZ_BORDER : s->parts[i - 1].rc.right + SB_HORZ_GAP;
        p->rc.right = p->right == -1 ? r.right : p->right;
        if (p->right == -1 && i + 1 == s->n && (sb_style(s) & SBARS_SIZEGRIP))
            p->rc.right = cr.right; /* the last part runs under the grip, which is drawn over it */
        if (p->rc.right < p->rc.left)
            p->rc.right = p->rc.left;
    }
}

/* across the bottom of the parent (CCS_TOP: the top) unless CCS_NORESIZE */
static void sb_place(sb_t *s)
{
    DWORD style = sb_style(s);
    s->height = sb_compute_height(s);
    if ((style & SB_CCS_NORESIZE) || s->in_size)
        return;
    HWND parent = __aw_user32_GetParent(s->hwnd);
    RECT pr;
    if (!parent || !__aw_user32_GetClientRect(parent, &pr))
        return;
    int y = (style & 3) == SB_CCS_TOP ? pr.top : pr.bottom - s->height;
    UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;
    if (style & SB_CCS_NOPARENTALIGN)
        flags |= 0x0002; /* SWP_NOMOVE */
    HWND h = s->hwnd;
    s->in_size = 1;
    __aw_user32_SetWindowPos(h, NULL, pr.left, y, pr.right - pr.left, s->height, flags);
    if ((s = sb_of(h)) != NULL) {
        s->in_size = 0;
        sb_bounds(s);
    }
}

static sb_part *sb_part_of(sb_t *s, int i)
{
    if (i == SB_SIMPLEID)
        return &s->simple;
    if (i < 0 || i >= s->n)
        return NULL;
    return &s->parts[i];
}

static void sb_invalidate_part(sb_t *s, sb_part *p)
{
    if (p == &s->simple ? s->is_simple : !s->is_simple)
        __aw_user32_InvalidateRect(s->hwnd, &p->rc, TRUE);
}

static void part_clear_text(sb_part *p)
{
    ctl_wfree(p->text);
    p->text = NULL;
    p->data = 0;
}

static void part_free(sb_part *p)
{
    part_clear_text(p);
    ctl_wfree(p->tip);
    p->tip = NULL;
}

/* ------------------------------------------------------------------ drawing */
/* the caption with its tab stops: before the first tab left, then centred, then right */
static void draw_caption(HDC hdc, HFONT font, const WCHAR *text, RECT r, UINT style, COLORREF color)
{
    if (!text)
        return;
    if (style & SBT_NOTABPARSING) {
        ctl_text(hdc, font, text, r, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX, color);
        return;
    }
    static const UINT align[3] = {DT_LEFT, DT_CENTER, DT_RIGHT};
    const WCHAR *p = text;
    for (int k = 0; k < 3 && p; k++) {
        const WCHAR *tab = p;
        while (*tab && *tab != '\t')
            tab++;
        int len = (int)(tab - p);
        if (k == 2) { /* the rest, tabs and all */
            while (*tab)
                tab++;
            len = (int)(tab - p);
        }
        if (len > 0) {
            WCHAR *seg = malloc((size_t)(len + 1) * sizeof(WCHAR));
            if (seg) {
                memcpy(seg, p, (size_t)len * sizeof(WCHAR));
                seg[len] = 0;
                ctl_text(hdc, font, seg, r, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | align[k], color);
                free(seg);
            }
        }
        p = *tab == '\t' && k < 2 ? tab + 1 : NULL;
    }
}

static void draw_frame(HDC hdc, RECT *r, UINT style)
{
    if (style & SBT_NOBORDERS)
        return;
    __aw_user32_DrawEdge(hdc, r, (style & SBT_POPOUT) ? BDR_RAISEDINNER : BDR_SUNKENOUTER, BF_RECT | BF_ADJUST);
}

static void sb_draw_part(sb_t *s, HDC hdc, sb_part *p, int index, HFONT font)
{
    RECT r = p->rc;
    if (r.right <= r.left)
        return;
    draw_frame(hdc, &r, p->style);
    if (p->style & SBT_OWNERDRAW) {
        DRAWITEMSTRUCT dis;
        memset(&dis, 0, sizeof dis);
        dis.CtlType = 0;
        dis.CtlID = (UINT)__aw_user32_GetDlgCtrlID(s->hwnd);
        dis.itemID = (UINT)index;
        dis.hwndItem = s->hwnd;
        dis.hDC = hdc;
        dis.rcItem = r;
        dis.itemData = (DWORD_PTR)p->data;
        if (s->notify)
            __aw_user32_SendMessageW(s->notify, WM_DRAWITEM, dis.CtlID, (LPARAM)&dis);
        return;
    }
    r.left += SB_TEXT_PAD;
    if (p->icon) {
        int ih = r.bottom - r.top;
        int sz = ih < 16 ? ih : 16;
        __aw_user32_DrawIconEx(hdc, r.left, r.top + (ih - sz) / 2, p->icon, sz, sz, 0, NULL, SB_DI_NORMAL);
        r.left += sz + 2;
    }
    r.right -= SB_TEXT_PAD;
    draw_caption(hdc, font, p->text, r, p->style, __aw_user32_GetSysColor(COLOR_BTNTEXT));
}

static void diag(HDC hdc, HBRUSH br, int x1, int y1, int o)
{
    /* the pixels (x1 - o + i, y1 - i), i = 0..o: a line from bottom-left to top-right */
    for (int i = 0; i <= o; i++) {
        RECT px = {x1 - o + i, y1 - i, x1 - o + i + 1, y1 - i + 1};
        __aw_user32_FillRect(hdc, &px, br);
    }
}

/* the classic grip: three groups of one light and two dark diagonal lines */
static void draw_grip(HDC hdc, const RECT *cr)
{
    HBRUSH hi = __aw_gdi32_CreateSolidBrush(__aw_user32_GetSysColor(COLOR_BTNHIGHLIGHT));
    HBRUSH sh = __aw_gdi32_CreateSolidBrush(__aw_user32_GetSysColor(COLOR_BTNSHADOW));
    int x1 = cr->right - 1, y1 = cr->bottom - 1, w = grip_w() - 2;
    for (int o = 1; o <= w; o += 4) {
        if (hi)
            diag(hdc, hi, x1, y1, o);
        if (sh && o + 1 <= w)
            diag(hdc, sh, x1, y1, o + 1);
        if (sh && o + 2 <= w)
            diag(hdc, sh, x1, y1, o + 2);
    }
    if (hi)
        __aw_gdi32_DeleteObject(hi);
    if (sh)
        __aw_gdi32_DeleteObject(sh);
}

static void sb_paint(sb_t *s, HDC given)
{
    PAINTSTRUCT ps;
    HWND hwnd = s->hwnd;
    HDC hdc = given ? given : __aw_user32_BeginPaint(hwnd, &ps);
    if (!hdc)
        return;
    RECT cr;
    __aw_user32_GetClientRect(hwnd, &cr);
    if (s->bk == CLR_DEFAULT) {
        HBRUSH face = __aw_user32_GetSysColorBrush(COLOR_BTNFACE);
        if (face)
            __aw_user32_FillRect(hdc, &cr, face);
    } else {
        HBRUSH br = __aw_gdi32_CreateSolidBrush(s->bk);
        if (br) {
            __aw_user32_FillRect(hdc, &cr, br);
            __aw_gdi32_DeleteObject(br);
        }
    }
    HFONT font = ctl_font(hwnd);
    if (s->is_simple) {
        sb_draw_part(s, hdc, &s->simple, SB_SIMPLEID, font);
    } else {
        for (int i = 0; s && i < s->n; i++) {
            sb_draw_part(s, hdc, &s->parts[i], i, font);
            if (s->parts[i].style & SBT_OWNERDRAW)
                s = sb_of(hwnd); /* the parent may have destroyed us */
        }
    }
    if (s && (sb_style(s) & SBARS_SIZEGRIP)) {
        HWND parent = __aw_user32_GetParent(hwnd);
        if (!parent || !(__aw_user32_GetWindowLongW(parent, GWL_STYLE) & SB_WS_MAXIMIZE))
            draw_grip(hdc, &cr);
    }
    if (!given)
        __aw_user32_EndPaint(hwnd, &ps);
}

/* ------------------------------------------------------------------ text messages */
static LRESULT sb_set_text(sb_t *s, WPARAM wp, LPARAM lp, int unicode)
{
    int i = (int)(wp & 0xFF);
    UINT style = (UINT)(wp & 0xFF00);
    sb_part *p = sb_part_of(s, i);
    if (!p)
        return FALSE;
    part_clear_text(p);
    p->style = style;
    if (style & SBT_OWNERDRAW) {
        p->data = lp;
    } else if (lp) {
        p->text = unicode ? ctl_wdup((const WCHAR *)lp) : ctl_wstr((const char *)lp);
    }
    sb_invalidate_part(s, p);
    return TRUE;
}

static int text_len(const WCHAR *t, int unicode)
{
    if (!t)
        return 0;
    if (unicode)
        return ctl_wlen(t);
    char *u = aw_w2u(t, -1);
    int n = u ? (int)strlen(u) : 0;
    free(u);
    return n;
}

static LRESULT sb_get_text(sb_t *s, WPARAM wp, LPARAM lp, int unicode)
{
    sb_part *p = sb_part_of(s, (int)(wp & 0xFF));
    if (!p)
        return 0;
    if (p->style & SBT_OWNERDRAW)
        return p->data;
    int len = text_len(p->text, unicode);
    if (lp) {
        if (unicode) {
            WCHAR *dst = (WCHAR *)lp;
            if (p->text)
                memcpy(dst, p->text, (size_t)(len + 1) * sizeof(WCHAR));
            else
                dst[0] = 0;
        } else {
            char *dst = (char *)lp;
            char *u = p->text ? aw_w2u(p->text, -1) : NULL;
            if (u) {
                memcpy(dst, u, (size_t)len + 1);
                free(u);
            } else {
                dst[0] = 0;
            }
        }
    }
    return MAKELONG(len, p->style);
}

static LRESULT sb_set_parts(sb_t *s, int n, const int *coords)
{
    if (n < 1 || n > SB_MAX_PARTS || !coords)
        return FALSE;
    if (n != s->n) {
        for (int i = n; i < s->n; i++)
            part_free(&s->parts[i]);
        sb_part *np = realloc(s->parts, (size_t)n * sizeof *np);
        if (!np)
            return FALSE;
        for (int i = s->n; i < n; i++)
            memset(&np[i], 0, sizeof np[i]);
        s->parts = np;
        s->n = n;
    }
    for (int i = 0; i < n; i++)
        s->parts[i].right = coords[i];
    sb_bounds(s);
    __aw_user32_InvalidateRect(s->hwnd, NULL, TRUE);
    return TRUE;
}

static void sb_notify_mouse(sb_t *s, UINT code, LPARAM lp)
{
    sb_nmmouse nm;
    memset(&nm, 0, sizeof nm);
    POINT pt = {(short)LOWORD(lp), (short)HIWORD(lp)};
    nm.dwItemSpec = (DWORD_PTR)-1;
    if (s->is_simple) {
        nm.dwItemSpec = SB_SIMPLEID;
    } else {
        for (int i = 0; i < s->n; i++) {
            const RECT *r = &s->parts[i].rc;
            if (pt.x >= r->left && pt.x < r->right && pt.y >= r->top && pt.y < r->bottom) {
                nm.dwItemSpec = (DWORD_PTR)i;
                break;
            }
        }
    }
    nm.pt = pt;
    nm.hdr.hwndFrom = s->hwnd;
    nm.hdr.idFrom = (UINT_PTR)__aw_user32_GetDlgCtrlID(s->hwnd);
    nm.hdr.code = code;
    if (s->notify)
        __aw_user32_SendMessageW(s->notify, WM_NOTIFY, (WPARAM)nm.hdr.idFrom, (LPARAM)&nm);
}

/* ------------------------------------------------------------------ messages */
static LRESULT sb_msg(HWND hwnd, sb_t *s, UINT msg, WPARAM wp, LPARAM lp, int *handled)
{
    *handled = 1;
    switch (msg) {
    case SB_SETTEXTA:
    case SB_SETTEXTW:
        return sb_set_text(s, wp, lp, msg == SB_SETTEXTW);
    case SB_GETTEXTA:
    case SB_GETTEXTW:
        return sb_get_text(s, wp, lp, msg == SB_GETTEXTW);
    case SB_GETTEXTLENGTHA:
    case SB_GETTEXTLENGTHW: {
        sb_part *p = sb_part_of(s, (int)(wp & 0xFF));
        if (!p)
            return 0;
        if (p->style & SBT_OWNERDRAW)
            return MAKELONG(0, p->style);
        return MAKELONG(text_len(p->text, msg == SB_GETTEXTLENGTHW), p->style);
    }
    case SB_SETPARTS:
        return sb_set_parts(s, (int)wp, (const int *)lp);
    case SB_GETPARTS: {
        int *out = (int *)lp;
        if (out)
            for (int i = 0; i < s->n && i < (int)wp; i++)
                out[i] = s->parts[i].right;
        return s->n;
    }
    case SB_GETBORDERS: {
        int *b = (int *)lp;
        if (!b)
            return FALSE;
        b[0] = SB_HORZ_BORDER;
        b[1] = SB_VERT_BORDER;
        b[2] = SB_HORZ_GAP;
        return TRUE;
    }
    case SB_SETMINHEIGHT: {
        int m = __aw_user32_GetSystemMetrics(SB_SM_CYSIZE);
        s->min_h = (int)wp > m ? (int)wp : m;
        s->height = sb_compute_height(s);
        return TRUE;
    }
    case SB_SIMPLE: {
        int on = wp != 0;
        if (on != s->is_simple) {
            s->is_simple = on;
            NMHDR n;
            n.hwndFrom = hwnd;
            n.idFrom = (UINT_PTR)__aw_user32_GetDlgCtrlID(hwnd);
            n.code = SBN_SIMPLEMODECHANGE;
            if (s->notify)
                __aw_user32_SendMessageW(s->notify, WM_NOTIFY, (WPARAM)n.idFrom, (LPARAM)&n);
            if ((s = sb_of(hwnd)) != NULL)
                __aw_user32_InvalidateRect(hwnd, NULL, TRUE);
        }
        return TRUE;
    }
    case SB_ISSIMPLE:
        return s->is_simple;
    case SB_GETRECT: {
        RECT *r = (RECT *)lp;
        if (!r)
            return FALSE;
        if (s->is_simple) {
            *r = s->simple.rc;
            return TRUE;
        }
        if ((int)wp < 0 || (int)wp >= s->n)
            return FALSE;
        *r = s->parts[(int)wp].rc;
        return TRUE;
    }
    case SB_SETICON: {
        sb_part *p = (int)wp == -1 ? &s->simple : sb_part_of(s, (int)wp);
        if (!p)
            return FALSE;
        p->icon = (HICON)lp;
        sb_invalidate_part(s, p);
        return TRUE;
    }
    case SB_GETICON: {
        sb_part *p = (int)wp == -1 ? &s->simple : sb_part_of(s, (int)wp);
        return p ? (LRESULT)(uintptr_t)p->icon : 0;
    }
    case SB_SETTIPTEXTA:
    case SB_SETTIPTEXTW: {
        sb_part *p = sb_part_of(s, (int)wp);
        if (!p)
            return 0;
        ctl_wfree(p->tip);
        p->tip = NULL;
        if (lp)
            p->tip = msg == SB_SETTIPTEXTW ? ctl_wdup((const WCHAR *)lp) : ctl_wstr((const char *)lp);
        return 0;
    }
    case SB_GETTIPTEXTA:
    case SB_GETTIPTEXTW: {
        sb_part *p = sb_part_of(s, (int)LOWORD(wp));
        int cch = (int)HIWORD(wp);
        if (!lp || cch <= 0)
            return 0;
        const WCHAR *t = p && p->tip ? p->tip : ctl_empty_w;
        if (msg == SB_GETTIPTEXTW) {
            int n = ctl_wlen(t);
            if (n > cch - 1)
                n = cch - 1;
            memcpy((void *)lp, t, (size_t)n * sizeof(WCHAR));
            ((WCHAR *)lp)[n] = 0;
        } else {
            char *u = aw_w2u(t, -1);
            int n = u ? (int)strlen(u) : 0;
            if (n > cch - 1)
                n = cch - 1;
            if (u)
                memcpy((void *)lp, u, (size_t)n);
            ((char *)lp)[n] = 0;
            free(u);
        }
        return 0;
    }
    case SB_SETBKCOLOR: {
        COLORREF old = s->bk;
        s->bk = (COLORREF)lp;
        __aw_user32_InvalidateRect(hwnd, NULL, TRUE);
        return old;
    }
    case CCM_SETUNICODEFORMAT: {
        int old = s->unicode;
        s->unicode = wp != 0;
        return old;
    }
    case CCM_GETUNICODEFORMAT:
        return s->unicode;
    case WM_SETTEXT:
        if (s->n < 1)
            return FALSE;
        part_clear_text(&s->parts[0]);
        s->parts[0].style = 0;
        if (lp)
            s->parts[0].text = ctl_wdup((const WCHAR *)lp);
        sb_invalidate_part(s, &s->parts[0]);
        return TRUE;
    case WM_GETTEXT: {
        WCHAR *buf = (WCHAR *)lp;
        const WCHAR *t = s->n > 0 && s->parts[0].text ? s->parts[0].text : ctl_empty_w;
        int n = ctl_wlen(t);
        if (!buf || (int)wp <= 0)
            return 0;
        if (n > (int)wp - 1)
            n = (int)wp - 1;
        memcpy(buf, t, (size_t)n * sizeof(WCHAR));
        buf[n] = 0;
        return n;
    }
    case WM_GETTEXTLENGTH:
        return s->n > 0 && s->parts[0].text ? ctl_wlen(s->parts[0].text) : 0;
    case WM_PAINT:
        sb_paint(s, (HDC)wp);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        if ((wp == SB_SIZE_RESTORED || wp == SB_SIZE_MAXIMIZED) && !s->in_size && !(sb_style(s) & SB_CCS_NORESIZE)) {
            sb_place(s);
            if ((s = sb_of(hwnd)) != NULL)
                __aw_user32_InvalidateRect(hwnd, NULL, TRUE);
            return TRUE;
        }
        sb_bounds(s);
        __aw_user32_InvalidateRect(hwnd, NULL, TRUE);
        return 0;
    case WM_STYLECHANGED:
        sb_bounds(s);
        __aw_user32_InvalidateRect(hwnd, NULL, TRUE);
        *handled = 0;
        return 0;
    case WM_NCHITTEST:
        if (sb_style(s) & SBARS_SIZEGRIP) {
            HWND parent = __aw_user32_GetParent(hwnd);
            if (!parent || !(__aw_user32_GetWindowLongW(parent, GWL_STYLE) & SB_WS_MAXIMIZE)) {
                POINT pt = {(short)LOWORD(lp), (short)HIWORD(lp)};
                RECT cr;
                __aw_user32_GetClientRect(hwnd, &cr);
                __aw_user32_ScreenToClient(hwnd, &pt);
                if (pt.x >= cr.right - grip_w() && pt.y >= cr.top && pt.x < cr.right && pt.y < cr.bottom)
                    return SB_HTBOTTOMRIGHT;
            }
        }
        *handled = 0;
        return 0;
    case SB_WM_NCLBUTTONDOWN:
        if (wp == SB_HTBOTTOMRIGHT) {
            HWND parent = __aw_user32_GetParent(hwnd);
            if (parent)
                __aw_user32_PostMessageW(parent, SB_WM_NCLBUTTONDOWN, wp, lp);
            return 0;
        }
        *handled = 0;
        return 0;
    case WM_LBUTTONUP:
        sb_notify_mouse(s, NM_CLICK, lp);
        return 0;
    case WM_LBUTTONDBLCLK:
        sb_notify_mouse(s, NM_DBLCLK, lp);
        return 0;
    case WM_RBUTTONUP:
        sb_notify_mouse(s, NM_RCLICK, lp);
        return 0;
    case WM_RBUTTONDBLCLK:
        sb_notify_mouse(s, NM_RDBLCLK, lp);
        return 0;
    default:
        *handled = 0;
        return 0;
    }
}

LRESULT WINAPI aw_statusbar_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    sb_t *s = sb_of(hwnd);
    LRESULT res;
    int handled;
    if (msg == WM_CREATE) {
        const sb_createstruct *cs = (const sb_createstruct *)lp;
        s = ctl_alloc(hwnd, sizeof(sb_t));
        if (!s)
            return -1;
        s->hwnd = hwnd;
        s->notify = cs && cs->hwndParent ? cs->hwndParent : __aw_user32_GetParent(hwnd);
        s->parts = calloc(1, sizeof *s->parts);
        if (!s->parts)
            return -1;
        s->n = 1;
        s->parts[0].right = -1;
        s->bk = CLR_DEFAULT;
        s->unicode = 1;
        s->min_h = __aw_user32_GetSystemMetrics(SB_SM_CYSIZE);
        if (cs && cs->lpszName && !IS_INTRESOURCE(cs->lpszName) && cs->lpszName[0])
            s->parts[0].text = ctl_wdup(cs->lpszName);
        sb_place(s);
        if ((s = sb_of(hwnd)) != NULL)
            sb_bounds(s);
        return 0;
    }
    if (msg == WM_NCDESTROY) {
        if (s) {
            for (int i = 0; i < s->n; i++)
                part_free(&s->parts[i]);
            free(s->parts);
            part_free(&s->simple);
        }
        ctl_free(hwnd);
        return __aw_user32_DefWindowProcW(hwnd, msg, wp, lp);
    }
    if (!s)
        return __aw_user32_DefWindowProcW(hwnd, msg, wp, lp);
    if (msg == WM_SETFONT) {
        ctl_common_msg(hwnd, msg, wp, lp, &res);
        s->height = sb_compute_height(s);
        if (lp)
            __aw_user32_InvalidateRect(hwnd, NULL, TRUE);
        return 0;
    }
    if (ctl_common_msg(hwnd, msg, wp, lp, &res))
        return res;
    res = sb_msg(hwnd, s, msg, wp, lp, &handled);
    if (handled)
        return res;
    return __aw_user32_DefWindowProcW(hwnd, msg, wp, lp);
}

/* ------------------------------------------------------------------ exports */
static const WCHAR sb_class[] = {'m', 's', 'c', 't', 'l', 's', '_', 's', 't', 'a', 't', 'u', 's',
                                 'b', 'a', 'r', '3', '2', 0};

API(comctl32, HWND, CreateStatusWindowW, (LONG style, LPCWSTR text, HWND parent, UINT id))
{
    return __aw_user32_CreateWindowExW(0, sb_class, text, (DWORD)style, (int)0x80000000, (int)0x80000000,
                                       (int)0x80000000, (int)0x80000000, parent, (HMENU)(uintptr_t)id, NULL, NULL);
}

API(comctl32, HWND, CreateStatusWindowA, (LONG style, LPCSTR text, HWND parent, UINT id))
{
    WCHAR *w = text ? ctl_wstr(text) : NULL;
    HWND h = __aw_comctl32_CreateStatusWindowW(style, w, parent, id);
    ctl_wfree(w);
    return h;
}
ALIAS(comctl32, CreateStatusWindow, __aw_comctl32_CreateStatusWindowA)

/* the status bar look outside a status bar: a sunken (SBT_POPOUT: raised, SBT_NOBORDERS: no)
 * frame and the caption with its tab stops */
API(comctl32, void, DrawStatusTextW, (HDC hdc, const RECT *rc, LPCWSTR text, UINT style))
{
    if (!hdc || !rc)
        return;
    RECT r = *rc;
    draw_frame(hdc, &r, style);
    r.left += SB_TEXT_PAD;
    r.right -= SB_TEXT_PAD;
    draw_caption(hdc, NULL, text, r, style, __aw_user32_GetSysColor(COLOR_BTNTEXT)); /* the DC's font */
}

API(comctl32, void, DrawStatusTextA, (HDC hdc, const RECT *rc, LPCSTR text, UINT style))
{
    WCHAR *w = text ? ctl_wstr(text) : NULL;
    __aw_comctl32_DrawStatusTextW(hdc, rc, w, style);
    ctl_wfree(w);
}
ALIAS(comctl32, DrawStatusText, __aw_comctl32_DrawStatusTextA)
