/* anywin runtime - comctl32 ToolbarWindow32 (TOOLBARCLASSNAME) and CreateToolbarEx.
 *
 * Buttons hold an image index (LOWORD; the image list id in HIWORD is ignored, one list of each
 * kind is kept), a command id, TBSTATE_* / BTNS_* bytes, application data and a caption: an
 * index into the toolbar's string pool (TB_ADDSTRING) or a copy of a string the program passed
 * by pointer, as comctl32 keeps it. TBBUTTON arrays are read with the stride TB_BUTTONSTRUCTSIZE
 * set (the full structure by default: 32 bytes on x64, 20 on x86).
 *
 * Layout follows comctl32: every button has the common size (the larger of TB_SETBUTTONSIZE and
 * what the images and the longest caption need) unless it is BTNS_AUTOSIZE or has a TBIF_SIZE
 * width; separators are iBitmap pixels wide (8 by default); BTNS_DROPDOWN with
 * TBSTYLE_EX_DRAWDDARROWS adds a separate arrow part and BTNS_WHOLEDROPDOWN an arrow inside the
 * button. Rows break at TBSTATE_WRAP and, with TBSTYLE_WRAPABLE, at the client width.
 * TBSTYLE_LIST puts the caption right of the image. Unless CCS_NORESIZE is set, TB_AUTOSIZE and
 * WM_SIZE (a parent forwards its own) place the toolbar across the top of the parent's client
 * area (CCS_BOTTOM: the bottom; CCS_NOPARENTALIGN keeps the position) with its height; this is
 * also done at creation. The 2-pixel divider line (no CCS_NODIVIDER) is drawn inside the client
 * area, above the buttons.
 *
 * Mouse: a press on an enabled button shows it pressed and captures the mouse; the release over
 * the same button toggles a BTNS_CHECK button (BTNS_CHECKGROUP checks it and unchecks the rest of
 * its group) and sends WM_COMMAND (MAKEWPARAM(id, BN_CLICKED), toolbar) to the notification window
 * (the parent or TB_SETPARENT's), followed by NM_CLICK (NMMOUSE), as comctl32. A press on the
 * arrow part of a dropdown button, or anywhere on a dropdown button without a separate arrow,
 * sends TBN_DROPDOWN (NMTOOLBAR; TBDDRET_TREATPRESSED makes it an ordinary press). Hot tracking
 * (TBSTYLE_FLAT) highlights the enabled button under the mouse and sends TBN_HOTITEMCHANGE
 * (nonzero answer: no change). NM_CUSTOMDRAW (NMTBCUSTOMDRAW): prepaint, item prepaint /
 * postpaint, postpaint; CDRF_SKIPDEFAULT and the item's clrText are honoured.
 *
 * Images come from TB_SETIMAGELIST (hot: TB_SETHOTIMAGELIST, disabled: TB_SETDISABLEDIMAGELIST;
 * without one, a disabled image is drawn grayed and faded) or from TB_ADDBITMAP / TB_LOADIMAGES,
 * which add to a list the toolbar creates and owns (bitmap pixels of light gray, the button face
 * of the classic palette, are transparent, as CreateMappedBitmap + the button-face mask do).
 * The comctl32 bitmaps (HINST_COMMCTRL: IDB_STD_*, IDB_VIEW_*, IDB_HIST_*) are not shipped:
 * their images are added as transparent images so the indices stay right. Not implemented:
 * tooltips (TB_GETTOOLTIPS returns NULL), customization (TB_CUSTOMIZE, TB_SAVERESTORE, drag
 * reordering), insert marks, keyboard navigation and accelerators (TB_MAPACCELERATOR). */
#include "ctl.h"
#include <stdlib.h>
#include <string.h>

#ifndef WM_CAPTURECHANGED
#define WM_CAPTURECHANGED 0x0215
#endif
#define TB_SIZE_RESTORED 0
#define TB_TME_LEAVE 0x00000002
#define TB_SWP_NOSIZE 0x0001
#define TB_SWP_NOMOVE 0x0002

#define CCS_TOP 0x00000001
#define CCS_NOMOVEY 0x00000002
#define CCS_BOTTOM 0x00000003
#define CCS_NORESIZE 0x00000004
#define CCS_NOPARENTALIGN 0x00000008
#define CCS_ADJUSTABLE 0x00000020
#define CCS_NODIVIDER 0x00000040
#define CCS_VERT 0x00000080

#define BTNS_BUTTON TBSTYLE_BUTTON
#define BTNS_SEP TBSTYLE_SEP
#define BTNS_CHECK TBSTYLE_CHECK
#define BTNS_GROUP TBSTYLE_GROUP
#define BTNS_DROPDOWN TBSTYLE_DROPDOWN
#define BTNS_AUTOSIZE TBSTYLE_AUTOSIZE
#define BTNS_NOPREFIX TBSTYLE_NOPREFIX
#define BTNS_SHOWTEXT 0x0040
#define BTNS_WHOLEDROPDOWN 0x0080
#define TBSTATE_ELLIPSES 0x40
#define TBSTATE_MARKED 0x80

#define TBSTYLE_EX_DRAWDDARROWS 0x00000001
#define TBSTYLE_EX_MIXEDBUTTONS 0x00000008
#define TBSTYLE_EX_HIDECLIPPEDBUTTONS 0x00000010
#define TBSTYLE_EX_DOUBLEBUFFER 0x00000080

#define TB_ISBUTTONHIGHLIGHTED (WM_USER + 14)
#define TB_REPLACEBITMAP (WM_USER + 46)
#define TB_SAVERESTOREW (WM_USER + 76)
#define TB_SETDISABLEDIMAGELIST (WM_USER + 54)
#define TB_GETDISABLEDIMAGELIST (WM_USER + 55)
#define TB_GETBUTTONINFOW (WM_USER + 63)
#define TB_SETBUTTONINFOW (WM_USER + 64)
#define TB_GETBUTTONINFOA (WM_USER + 65)
#define TB_SETBUTTONINFOA (WM_USER + 66)
#define TB_SETDRAWTEXTFLAGS (WM_USER + 70)
#define TB_GETHOTITEM (WM_USER + 71)
#define TB_SETHOTITEM (WM_USER + 72)
#define TB_GETBITMAPFLAGS (WM_USER + 41)
#define TB_GETMAXSIZE (WM_USER + 83)
#define TB_GETPADDING (WM_USER + 86)
#define TB_SETPADDING (WM_USER + 87)
#define TB_GETSTRINGW (WM_USER + 91)
#define TB_GETSTRINGA (WM_USER + 92)
#define TB_SETHOTITEM2 (WM_USER + 94)
#define TB_SETLISTGAP (WM_USER + 96)
#define TB_GETIMAGELISTCOUNT (WM_USER + 98)
#define TB_GETIDEALSIZE (WM_USER + 99)
#define TB_GETITEMDROPDOWNRECT (WM_USER + 103)
#define TB_SETUNICODEFORMAT CCM_SETUNICODEFORMAT
#define TB_GETUNICODEFORMAT CCM_GETUNICODEFORMAT

#define TBIF_IMAGE 0x00000001
#define TBIF_TEXT 0x00000002
#define TBIF_STATE 0x00000004
#define TBIF_STYLE 0x00000008
#define TBIF_LPARAM 0x00000010
#define TBIF_COMMAND 0x00000020
#define TBIF_SIZE 0x00000040
#define TBIF_BYINDEX 0x80000000

#define TBN_GETBUTTONINFOA (TBN_FIRST - 0)
#define TBN_BEGINDRAG (TBN_FIRST - 1)
#define TBN_ENDDRAG (TBN_FIRST - 2)
#define TBDDRET_DEFAULT 0
#define TBDDRET_NODEFAULT 1
#define TBDDRET_TREATPRESSED 2

#define HICF_MOUSE 0x00000001
#define HICF_ENTERING 0x00000010
#define HICF_LEAVING 0x00000020

#define CDIS_SELECTED 0x0001
#define CDIS_GRAYED 0x0002
#define CDIS_DISABLED 0x0004
#define CDIS_CHECKED 0x0008
#define CDIS_FOCUS 0x0010
#define CDIS_DEFAULT 0x0020
#define CDIS_HOT 0x0040
#define CDIS_MARKED 0x0080
#define CDIS_INDETERMINATE 0x0100

#define TB_HINST_COMMCTRL ((HINSTANCE)(intptr_t)-1)
#define IDB_STD_SMALL_COLOR 0
#define IDB_STD_LARGE_COLOR 1
#define IDB_VIEW_SMALL_COLOR 4
#define IDB_VIEW_LARGE_COLOR 5
#define IDB_HIST_SMALL_COLOR 8
#define IDB_HIST_LARGE_COLOR 9
#define IDB_HIST_NORMAL 12
#define IDB_HIST_HOT 13
#define IDB_HIST_DISABLED 14
#define IDB_HIST_PRESSED 15

#define TB_DEF_BMP_CX 16
#define TB_DEF_BMP_CY 15
#define TB_DEF_BTN_CX 23
#define TB_DEF_BTN_CY 22
#define TB_DEF_PAD_CX 7
#define TB_DEF_PAD_CY 6
#define TB_SEP_W 8
#define TB_DDARROW_W 11
#define TB_TOP 2
#define TB_BOTTOM 2
#define TB_DIVIDER 2
#define TB_LISTGAP 4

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
} tb_createstruct;

typedef struct {
    HINSTANCE hInst;
    UINT_PTR nID;
} TBADDBITMAP_;

typedef struct {
    UINT cbSize;
    DWORD dwMask;
    int idCommand;
    int iImage;
    BYTE fsState;
    BYTE fsStyle;
    WORD cx;
    DWORD_PTR lParam;
    LPWSTR pszText;
    int cchText;
} TBBUTTONINFO_;

typedef struct {
    NMHDR hdr;
    int iItem;
    TBBUTTON tbButton;
    int cchText;
    LPWSTR pszText;
    RECT rcButton;
} NMTOOLBAR_;

typedef struct {
    NMHDR hdr;
    DWORD_PTR dwItemSpec;
    DWORD_PTR dwItemData;
    POINT pt;
    LPARAM dwHitInfo;
} NMMOUSE_;

typedef struct {
    NMHDR hdr;
    int idOld;
    int idNew;
    DWORD dwFlags;
} NMTBHOTITEM_;

typedef struct {
    NMCUSTOMDRAW nmcd;
    HBRUSH hbrMonoDither;
    HBRUSH hbrLines;
    HPEN hpenLines;
    COLORREF clrText;
    COLORREF clrMark;
    COLORREF clrTextHighlight;
    COLORREF clrBtnFace;
    COLORREF clrBtnHighlight;
    COLORREF clrHighlightHotTrack;
    RECT rcText;
    int nStringBkMode;
    int nHLStringBkMode;
    int iListGap;
} NMTBCUSTOMDRAW_;

AWU(int, LoadStringW, (HINSTANCE, UINT, LPWSTR, int))
AWG(BOOL, SetWindowOrgEx, (HDC, int, int, POINT *))

typedef struct {
    int image;
    int id;
    BYTE state, style;
    DWORD_PTR data;
    INT_PTR istr;   /* string pool index, or -1 */
    WCHAR *text;    /* own copy of a caption given by pointer (wins over istr) */
    int cx;         /* TBIF_SIZE width, 0 = computed */
    RECT rc;        /* layout, client coordinates (empty when hidden) */
} tb_btn;

typedef struct {
    HWND hwnd, notify;
    tb_btn *b;
    int n, cap;
    WCHAR **strs;
    int nstr, capstr;
    int struct_size;
    int bmp_cx, bmp_cy;     /* TB_SETBITMAPSIZE */
    int req_cx, req_cy;     /* TB_SETBUTTONSIZE */
    int btn_cx, btn_cy;     /* computed common button size */
    int min_w, max_w;       /* TB_SETBUTTONWIDTH */
    int pad_cx, pad_cy;
    int indent, list_gap;
    int max_text_rows;
    int rows;
    int total_w, total_h;   /* extent of the laid out buttons */
    DWORD exstyle;
    HIMAGELIST il[3];       /* normal, hot, disabled */
    HIMAGELIST own_il;      /* created by TB_ADDBITMAP */
    struct { HINSTANCE hi; UINT_PTR id; int first; } *added; /* TB_ADDBITMAP calls, to find repeats */
    int nadded;
    int hot;                /* index, -1 */
    int pressed;            /* index of the button pressed with the mouse, -1 */
    int pressed_shown;
    int tracking;
    int unicode;
    int in_autosize;
    UINT dt_mask, dt_flags;
    HWND tooltips;
} tb_t;

static tb_t *tb_of(HWND hwnd) { return (tb_t *)ctl_get(hwnd); }
static DWORD tb_style(tb_t *t) { return (DWORD)__aw_user32_GetWindowLongW(t->hwnd, GWL_STYLE); }

/* ------------------------------------------------------------------ strings and buttons */
static const WCHAR *btn_text(tb_t *t, const tb_btn *b)
{
    if (b->text)
        return b->text;
    if (b->istr >= 0 && b->istr < t->nstr)
        return t->strs[b->istr];
    return NULL;
}

static int has_string_ptr(INT_PTR s) { return s != -1 && !IS_INTRESOURCE(s); }

static void btn_set_text(tb_btn *b, const void *s, int unicode)
{
    ctl_wfree(b->text);
    b->text = NULL;
    if (s)
        b->text = unicode ? ctl_wdup((const WCHAR *)s) : ctl_wstr((const char *)s);
}

static int tb_add_string(tb_t *t, const WCHAR *s, int len)
{
    if (t->nstr == t->capstr) {
        int nc = t->capstr ? t->capstr * 2 : 8;
        WCHAR **ns = realloc(t->strs, (size_t)nc * sizeof *ns);
        if (!ns)
            return -1;
        t->strs = ns;
        t->capstr = nc;
    }
    WCHAR *c = malloc((size_t)(len + 1) * sizeof(WCHAR));
    if (!c)
        return -1;
    memcpy(c, s, (size_t)len * sizeof(WCHAR));
    c[len] = 0;
    t->strs[t->nstr] = c;
    return t->nstr++;
}

/* TB_ADDSTRING: a resource string split at its last character, or a double-nul-terminated list */
static LRESULT tb_add_strings(tb_t *t, HINSTANCE hi, LPARAM lp, int unicode)
{
    int first = -1;
    if (hi) {
        WCHAR buf[1024];
        int len = __aw_user32_LoadStringW(hi, (UINT)lp, buf, 1024);
        if (len <= 0)
            return -1;
        WCHAR delim = buf[len - 1];
        int start = 0;
        for (int i = 0; i < len; i++) {
            if (buf[i] == delim) {
                int k = tb_add_string(t, buf + start, i - start);
                if (first < 0)
                    first = k;
                start = i + 1;
            }
        }
        if (start < len) {
            int k = tb_add_string(t, buf + start, len - start);
            if (first < 0)
                first = k;
        }
        return first;
    }
    if (!lp)
        return -1;
    if (unicode) {
        const WCHAR *p = (const WCHAR *)lp;
        while (*p) {
            int len = ctl_wlen(p);
            int k = tb_add_string(t, p, len);
            if (first < 0)
                first = k;
            p += len + 1;
        }
    } else {
        const char *p = (const char *)lp;
        while (*p) {
            size_t len = strlen(p);
            WCHAR *w = ctl_wstr(p);
            if (w) {
                int k = tb_add_string(t, w, ctl_wlen(w));
                if (first < 0)
                    first = k;
                ctl_wfree(w);
            }
            p += len + 1;
        }
    }
    return first;
}

static int tb_index_of(tb_t *t, int id)
{
    for (int i = 0; i < t->n; i++)
        if (t->b[i].id == id)
            return i;
    return -1;
}

static int tb_stride(tb_t *t)
{
    int s = t->struct_size;
    if (s < (int)offsetof(TBBUTTON, dwData))
        s = (int)sizeof(TBBUTTON);
    return s;
}

static const TBBUTTON *tb_button_at(tb_t *t, const BYTE *arr, int k, TBBUTTON *tmp)
{
    int s = tb_stride(t);
    memset(tmp, 0, sizeof *tmp);
    tmp->iString = -1;
    memcpy(tmp, arr + (size_t)k * (size_t)s, (size_t)(s < (int)sizeof *tmp ? s : (int)sizeof *tmp));
    return tmp;
}

static void tb_layout(tb_t *t);
static void tb_changed(tb_t *t)
{
    tb_layout(t);
    __aw_user32_InvalidateRect(t->hwnd, NULL, TRUE);
}

static BOOL tb_insert(tb_t *t, int at, const BYTE *arr, int count, int unicode)
{
    if (count <= 0 || !arr)
        return FALSE;
    if (at < 0 || at > t->n)
        at = t->n;
    if (t->n + count > t->cap) {
        int nc = t->cap ? t->cap : 8;
        while (nc < t->n + count)
            nc *= 2;
        tb_btn *nb = realloc(t->b, (size_t)nc * sizeof *nb);
        if (!nb)
            return FALSE;
        t->b = nb;
        t->cap = nc;
    }
    memmove(&t->b[at + count], &t->b[at], (size_t)(t->n - at) * sizeof *t->b);
    for (int k = 0; k < count; k++) {
        TBBUTTON tmp;
        const TBBUTTON *src = tb_button_at(t, arr, k, &tmp);
        tb_btn *b = &t->b[at + k];
        memset(b, 0, sizeof *b);
        b->image = src->iBitmap;
        b->id = src->idCommand;
        b->state = src->fsState;
        b->style = src->fsStyle;
        b->data = src->dwData;
        b->istr = -1;
        if (has_string_ptr(src->iString))
            btn_set_text(b, (const void *)src->iString, unicode);
        else
            b->istr = src->iString;
    }
    t->n += count;
    if (t->hot >= at)
        t->hot += count;
    if (t->pressed >= at)
        t->pressed += count;
    tb_changed(t);
    return TRUE;
}

static BOOL tb_delete(tb_t *t, int i)
{
    if (i < 0 || i >= t->n)
        return FALSE;
    ctl_wfree(t->b[i].text);
    memmove(&t->b[i], &t->b[i + 1], (size_t)(t->n - i - 1) * sizeof *t->b);
    t->n--;
    if (t->hot == i)
        t->hot = -1;
    else if (t->hot > i)
        t->hot--;
    if (t->pressed == i)
        t->pressed = -1;
    else if (t->pressed > i)
        t->pressed--;
    tb_changed(t);
    return TRUE;
}

/* ------------------------------------------------------------------ layout */
static void tb_image_size(tb_t *t, int *cx, int *cy)
{
    if (!ctl_il_size(t->il[0], cx, cy)) {
        *cx = t->bmp_cx;
        *cy = t->bmp_cy;
    }
}

static int btn_has_image(tb_t *t, const tb_btn *b)
{
    return t->il[0] && b->image >= 0 && (b->image & 0xFFFF) < __aw_comctl32_ImageList_GetImageCount(t->il[0]);
}

/* whether the caption is shown (TBSTYLE_EX_MIXEDBUTTONS: list style shows only BTNS_SHOWTEXT) */
static int btn_shows_text(tb_t *t, const tb_btn *b, DWORD style)
{
    const WCHAR *s = btn_text(t, b);
    if (!s || !s[0] || t->max_text_rows <= 0)
        return 0;
    if ((t->exstyle & TBSTYLE_EX_MIXEDBUTTONS) && (style & TBSTYLE_LIST) && !(b->style & BTNS_SHOWTEXT))
        return 0;
    return 1;
}

static int btn_arrow_w(tb_t *t, const tb_btn *b)
{
    if ((b->style & BTNS_WHOLEDROPDOWN) || ((b->style & BTNS_DROPDOWN) && (t->exstyle & TBSTYLE_EX_DRAWDDARROWS)))
        return TB_DDARROW_W;
    return 0;
}

static void tb_layout(tb_t *t)
{
    DWORD style = tb_style(t);
    HDC hdc = __aw_user32_GetDC(t->hwnd);
    HFONT font = ctl_font(t->hwnd);
    int icx, icy;
    tb_image_size(t, &icx, &icy);
    int fh = ctl_font_height(t->hwnd);
    int any_text = 0, max_tw = 0;
    int *tw = calloc((size_t)(t->n ? t->n : 1), sizeof(int));
    for (int i = 0; i < t->n; i++) {
        tb_btn *b = &t->b[i];
        if ((b->style & BTNS_SEP) || !btn_shows_text(t, b, style))
            continue;
        SIZE sz = {0, 0};
        if (hdc)
            ctl_get_text_size(hdc, font, btn_text(t, b), -1, &sz);
        if (tw)
            tw[i] = sz.cx;
        any_text = 1;
        if (sz.cx > max_tw)
            max_tw = sz.cx;
    }
    int list = (style & TBSTYLE_LIST) != 0;
    int need_cx, need_cy;
    if (list) {
        need_cx = icx + (any_text ? TB_LISTGAP + max_tw : 0) + t->pad_cx;
        need_cy = (icy > (any_text ? fh : 0) ? icy : fh) + t->pad_cy;
    } else {
        need_cx = (icx > max_tw ? icx : max_tw) + t->pad_cx;
        need_cy = icy + (any_text ? fh + 1 : 0) + t->pad_cy;
    }
    t->btn_cx = t->req_cx > need_cx ? t->req_cx : need_cx;
    t->btn_cy = t->req_cy > need_cy ? t->req_cy : need_cy;
    if (t->min_w > 0 && t->btn_cx < t->min_w)
        t->btn_cx = t->min_w;
    if (t->max_w > 0 && t->btn_cx > t->max_w)
        t->btn_cx = t->max_w;

    RECT cr;
    __aw_user32_GetClientRect(t->hwnd, &cr);
    int top = TB_TOP + ((style & CCS_NODIVIDER) ? 0 : TB_DIVIDER);
    int x = t->indent, y = top, rows = t->n ? 1 : 0, maxx = 0;
    int wrap_w = cr.right;
    for (int i = 0; i < t->n; i++) {
        tb_btn *b = &t->b[i];
        if (b->state & TBSTATE_HIDDEN) {
            memset(&b->rc, 0, sizeof b->rc);
            continue;
        }
        int w;
        if (b->style & BTNS_SEP) {
            w = b->image > 0 ? b->image : TB_SEP_W;
        } else if (b->cx > 0) {
            w = b->cx;
        } else if (b->style & BTNS_AUTOSIZE) {
            int t_w = tw ? tw[i] : 0;
            int has_img = btn_has_image(t, b);
            if (list)
                w = (has_img ? icx : 0) + (t_w ? (has_img ? TB_LISTGAP : 0) + t_w : 0) + t->pad_cx;
            else
                w = ((has_img ? icx : 0) > t_w ? (has_img ? icx : 0) : t_w) + t->pad_cx;
            /* sized to its content: the TB_SETBUTTONWIDTH minimum is for the common width only */
        } else {
            w = t->btn_cx;
        }
        if (!(b->style & BTNS_SEP))
            w += btn_arrow_w(t, b);
        if ((style & TBSTYLE_WRAPABLE) && x > t->indent && x + w > wrap_w && wrap_w > 0) {
            x = t->indent;
            y += t->btn_cy;
            rows++;
        }
        b->rc.left = x;
        b->rc.top = y;
        b->rc.right = x + w;
        b->rc.bottom = y + t->btn_cy;
        x += w;
        if (x > maxx)
            maxx = x;
        if ((b->state & TBSTATE_WRAP) && i + 1 < t->n) {
            x = t->indent;
            y += t->btn_cy;
            rows++;
        }
    }
    free(tw);
    t->rows = rows;
    t->total_w = maxx;
    t->total_h = rows * t->btn_cy;
    if (hdc)
        __aw_user32_ReleaseDC(t->hwnd, hdc);
}

/* the window height the buttons need */
static int tb_height(tb_t *t)
{
    DWORD style = tb_style(t);
    int rows = t->rows > 0 ? t->rows : 1;
    int h = TB_TOP + rows * t->btn_cy + TB_BOTTOM;
    if (!(style & CCS_NODIVIDER))
        h += TB_DIVIDER;
    if (style & WS_BORDER)
        h += 2;
    return h;
}

/* TB_AUTOSIZE / WM_SIZE: across the top (or bottom) of the parent's client area */
static void tb_autosize(tb_t *t)
{
    DWORD style = tb_style(t);
    HWND parent = __aw_user32_GetParent(t->hwnd);
    if (!parent || (style & CCS_NORESIZE) || t->in_autosize)
        return;
    RECT pr, wr;
    __aw_user32_GetClientRect(parent, &pr);
    tb_layout(t);
    int cx = pr.right - pr.left, cy = tb_height(t);
    int x = pr.left, y = pr.top;
    UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;
    if ((style & CCS_BOTTOM) == CCS_NOMOVEY || (style & CCS_BOTTOM) == CCS_BOTTOM) {
        __aw_user32_GetWindowRect(t->hwnd, &wr);
        __aw_user32_MapWindowPoints(NULL, parent, (POINT *)&wr, 2);
        if ((style & CCS_BOTTOM) == CCS_NOMOVEY)
            y = wr.top;
        else
            y = pr.bottom - cy;
    }
    if (style & CCS_NOPARENTALIGN)
        flags |= TB_SWP_NOMOVE;
    t->in_autosize = 1;
    HWND h = t->hwnd;
    __aw_user32_SetWindowPos(h, NULL, x, y, cx, cy, flags);
    if ((t = tb_of(h)) != NULL) {
        t->in_autosize = 0;
        tb_layout(t);
    }
}

static int tb_hit(tb_t *t, POINT pt)
{
    for (int i = 0; i < t->n; i++) {
        tb_btn *b = &t->b[i];
        if (b->state & TBSTATE_HIDDEN)
            continue;
        if (pt.x >= b->rc.left && pt.x < b->rc.right && pt.y >= b->rc.top && pt.y < b->rc.bottom)
            return (b->style & BTNS_SEP) ? -i - 1 : i;
    }
    return -(t->n) - 1;
}

static int tb_button_at_pt(tb_t *t, POINT pt)
{
    int i = tb_hit(t, pt);
    return i >= 0 ? i : -1;
}

/* the arrow part of a BTNS_DROPDOWN button with TBSTYLE_EX_DRAWDDARROWS */
static int in_arrow_part(tb_t *t, const tb_btn *b, POINT pt)
{
    if (!(b->style & BTNS_DROPDOWN) || (b->style & BTNS_WHOLEDROPDOWN) || !(t->exstyle & TBSTYLE_EX_DRAWDDARROWS))
        return 0;
    return pt.x >= b->rc.right - TB_DDARROW_W;
}

/* ------------------------------------------------------------------ notifications */
static LRESULT tb_notify(tb_t *t, NMHDR *n, UINT code)
{
    n->hwndFrom = t->hwnd;
    n->idFrom = (UINT_PTR)__aw_user32_GetDlgCtrlID(t->hwnd);
    n->code = code;
    if (!t->notify)
        return 0;
    return __aw_user32_SendMessageW(t->notify, WM_NOTIFY, (WPARAM)n->idFrom, (LPARAM)n);
}

static void fill_tbbutton(tb_t *t, const tb_btn *b, TBBUTTON *o)
{
    memset(o, 0, sizeof *o);
    o->iBitmap = b->image;
    o->idCommand = b->id;
    o->fsState = b->state;
    o->fsStyle = b->style;
    o->dwData = b->data;
    o->iString = b->text ? (INT_PTR)b->text : b->istr;
    (void)t;
}

static LRESULT tb_notify_toolbar(tb_t *t, UINT code, int i)
{
    NMTOOLBAR_ nm;
    memset(&nm, 0, sizeof nm);
    if (i >= 0 && i < t->n) {
        nm.iItem = t->b[i].id;
        fill_tbbutton(t, &t->b[i], &nm.tbButton);
        nm.rcButton = t->b[i].rc;
    } else {
        nm.iItem = -1;
    }
    return tb_notify(t, &nm.hdr, code);
}

static void tb_notify_mouse(tb_t *t, UINT code, int i, POINT pt)
{
    NMMOUSE_ nm;
    memset(&nm, 0, sizeof nm);
    nm.dwHitInfo = i;
    if (i >= 0 && i < t->n) {
        nm.dwItemSpec = (DWORD_PTR)(UINT)t->b[i].id;
        nm.dwItemData = t->b[i].data;
    } else {
        nm.dwItemSpec = (DWORD_PTR)-1;
    }
    nm.pt = pt;
    __aw_user32_ClientToScreen(t->hwnd, &nm.pt);
    tb_notify(t, &nm.hdr, code);
}

static void invalidate_btn(tb_t *t, int i)
{
    if (i >= 0 && i < t->n)
        __aw_user32_InvalidateRect(t->hwnd, &t->b[i].rc, TRUE);
}

/* moves the hot item; TBN_HOTITEMCHANGE may refuse. Returns the (possibly unchanged) tb */
static tb_t *tb_set_hot(tb_t *t, int i, DWORD flags)
{
    if (i >= 0 && (i >= t->n || (t->b[i].style & BTNS_SEP) || !(t->b[i].state & TBSTATE_ENABLED) ||
                   (t->b[i].state & TBSTATE_HIDDEN)))
        i = -1;
    if (i == t->hot)
        return t;
    NMTBHOTITEM_ nm;
    memset(&nm, 0, sizeof nm);
    nm.idOld = t->hot >= 0 ? t->b[t->hot].id : 0;
    nm.idNew = i >= 0 ? t->b[i].id : 0;
    nm.dwFlags = flags | (t->hot < 0 ? HICF_ENTERING : 0) | (i < 0 ? HICF_LEAVING : 0);
    HWND h = t->hwnd;
    LRESULT r = tb_notify(t, &nm.hdr, TBN_HOTITEMCHANGE);
    if (!(t = tb_of(h)))
        return NULL;
    if (r)
        return t;
    invalidate_btn(t, t->hot);
    t->hot = i;
    invalidate_btn(t, t->hot);
    return t;
}

/* a release over the pressed button */
static void tb_click(tb_t *t, int i)
{
    tb_btn *b = &t->b[i];
    if (b->style & BTNS_CHECK) {
        if ((b->style & BTNS_GROUP) == BTNS_GROUP) {
            if (!(b->state & TBSTATE_CHECKED)) {
                for (int k = i - 1; k >= 0 && (t->b[k].style & TBSTYLE_CHECKGROUP) == TBSTYLE_CHECKGROUP; k--)
                    if (t->b[k].state & TBSTATE_CHECKED) {
                        t->b[k].state &= (BYTE)~TBSTATE_CHECKED;
                        invalidate_btn(t, k);
                    }
                for (int k = i + 1; k < t->n && (t->b[k].style & TBSTYLE_CHECKGROUP) == TBSTYLE_CHECKGROUP; k++)
                    if (t->b[k].state & TBSTATE_CHECKED) {
                        t->b[k].state &= (BYTE)~TBSTATE_CHECKED;
                        invalidate_btn(t, k);
                    }
                b->state |= TBSTATE_CHECKED;
            }
        } else {
            b->state ^= TBSTATE_CHECKED;
        }
        invalidate_btn(t, i);
    }
}

/* ------------------------------------------------------------------ painting */
static void draw_arrow(HDC hdc, int cx, int cy, COLORREF c)
{
    /* a 5x3 down-pointing triangle centred on (cx, cy) */
    for (int r = 0; r < 3; r++)
        ctl_hline(hdc, cx - 2 + r, cx + 3 - r, cy - 1 + r, c);
}

static void tb_paint_button(tb_t *t, HDC hdc, int i, DWORD style, HFONT font, int custom)
{
    tb_btn *b = &t->b[i];
    RECT r = b->rc;
    int flat = (style & TBSTYLE_FLAT) != 0;
    if (b->style & BTNS_SEP) {
        if (flat && !(style & TBSTYLE_WRAPABLE && (b->state & TBSTATE_WRAP))) {
            int mx = (r.left + r.right) / 2 - 1;
            ctl_vline(hdc, mx, r.top + 1, r.bottom - 1, __aw_user32_GetSysColor(COLOR_BTNSHADOW));
            ctl_vline(hdc, mx + 1, r.top + 1, r.bottom - 1, __aw_user32_GetSysColor(COLOR_BTNHIGHLIGHT));
        }
        return;
    }
    int enabled = (b->state & TBSTATE_ENABLED) != 0;
    int hot = i == t->hot && enabled && flat;
    int pressed = (b->state & TBSTATE_PRESSED) != 0;
    int checked = (b->state & TBSTATE_CHECKED) != 0;
    int indet = (b->state & TBSTATE_INDETERMINATE) != 0;
    int arrow_w = btn_arrow_w(t, b);
    int split = arrow_w && !(b->style & BTNS_WHOLEDROPDOWN);
    RECT body = r;
    if (split)
        body.right -= arrow_w;

    NMTBCUSTOMDRAW_ cd;
    memset(&cd, 0, sizeof cd);
    cd.clrText = __aw_user32_GetSysColor(enabled ? COLOR_BTNTEXT : COLOR_GRAYTEXT);
    cd.clrBtnFace = __aw_user32_GetSysColor(COLOR_BTNFACE);
    cd.clrBtnHighlight = __aw_user32_GetSysColor(COLOR_BTNHIGHLIGHT);
    cd.clrHighlightHotTrack = __aw_user32_GetSysColor(COLOR_HIGHLIGHT);
    cd.clrTextHighlight = __aw_user32_GetSysColor(COLOR_HIGHLIGHTTEXT);
    cd.clrMark = __aw_user32_GetSysColor(COLOR_HIGHLIGHT);
    cd.nStringBkMode = 1;
    cd.nHLStringBkMode = 2;
    cd.iListGap = t->list_gap;
    LRESULT cdr = 0;
    if (custom) {
        cd.nmcd.dwDrawStage = CDDS_ITEMPREPAINT;
        cd.nmcd.hdc = hdc;
        cd.nmcd.rc = r;
        cd.nmcd.dwItemSpec = (DWORD_PTR)(UINT)b->id;
        cd.nmcd.lItemlParam = (LPARAM)b->data;
        cd.nmcd.uItemState = (pressed ? CDIS_SELECTED : 0) | (checked ? CDIS_CHECKED : 0) |
                             (enabled ? 0 : CDIS_DISABLED) | (hot ? CDIS_HOT : 0) |
                             (indet ? CDIS_INDETERMINATE : 0) | ((b->state & TBSTATE_MARKED) ? CDIS_MARKED : 0);
        cdr = tb_notify(t, &cd.nmcd.hdr, NM_CUSTOMDRAW);
        if (cdr & CDRF_SKIPDEFAULT)
            goto post;
    }

    /* frame */
    if (b->state & TBSTATE_MARKED) {
        HBRUSH br = __aw_gdi32_CreateSolidBrush(cd.clrMark);
        if (br) {
            __aw_user32_FillRect(hdc, &r, br);
            __aw_gdi32_DeleteObject(br);
        }
    }
    if (checked && !pressed) {
        /* the dithered face of a checked button: halfway between face and highlight */
        COLORREF f = cd.clrBtnFace, h = cd.clrBtnHighlight;
        COLORREF m = (((f & 0xFF) + (h & 0xFF)) / 2) | (((((f >> 8) & 0xFF) + ((h >> 8) & 0xFF)) / 2) << 8) |
                     (((((f >> 16) & 0xFF) + ((h >> 16) & 0xFF)) / 2) << 16);
        HBRUSH br = __aw_gdi32_CreateSolidBrush(m);
        if (br) {
            RECT in = body;
            in.left++;
            in.top++;
            in.right--;
            in.bottom--;
            __aw_user32_FillRect(hdc, &in, br);
            __aw_gdi32_DeleteObject(br);
        }
    }
    {
        RECT e = body;
        if (pressed || checked)
            __aw_user32_DrawEdge(hdc, &e, flat ? BDR_SUNKENOUTER : EDGE_SUNKEN, BF_RECT);
        else if (hot)
            __aw_user32_DrawEdge(hdc, &e, BDR_RAISEDINNER, BF_RECT);
        else if (!flat)
            __aw_user32_DrawEdge(hdc, &e, EDGE_RAISED, BF_RECT);
        if (split) {
            RECT a = r;
            a.left = body.right;
            if (pressed && t->pressed_shown == 2)
                __aw_user32_DrawEdge(hdc, &a, flat ? BDR_SUNKENOUTER : EDGE_SUNKEN, BF_RECT);
            else if (hot || pressed || checked)
                __aw_user32_DrawEdge(hdc, &a, BDR_RAISEDINNER, BF_RECT);
            else if (!flat)
                __aw_user32_DrawEdge(hdc, &a, EDGE_RAISED, BF_RECT);
            draw_arrow(hdc, (a.left + a.right) / 2, (a.top + a.bottom) / 2,
                       __aw_user32_GetSysColor(enabled ? COLOR_BTNTEXT : COLOR_GRAYTEXT));
        }
    }
    int off = (pressed || checked) ? 1 : 0;
    if (b->style & BTNS_WHOLEDROPDOWN) {
        draw_arrow(hdc, body.right - TB_DDARROW_W / 2 - 1 + off, (body.top + body.bottom) / 2 + off,
                   __aw_user32_GetSysColor(enabled ? COLOR_BTNTEXT : COLOR_GRAYTEXT));
        body.right -= TB_DDARROW_W;
    }

    /* image and caption */
    {
        int icx, icy;
        tb_image_size(t, &icx, &icy);
        int has_img = btn_has_image(t, b);
        int show_text = btn_shows_text(t, b, style);
        const WCHAR *text = show_text ? btn_text(t, b) : NULL;
        int list = (style & TBSTYLE_LIST) != 0;
        RECT tr = body;
        int ix, iy;
        if (list) {
            ix = body.left + t->pad_cx / 2;
            if (!text)
                ix = body.left + (body.right - body.left - icx) / 2;
            iy = body.top + (body.bottom - body.top - icy) / 2;
            tr.left = has_img ? ix + icx + t->list_gap : body.left + t->pad_cx / 2;
            tr.right = body.right - t->pad_cx / 2;
        } else {
            ix = body.left + (body.right - body.left - icx) / 2;
            iy = text ? body.top + t->pad_cy / 2 : body.top + (body.bottom - body.top - icy) / 2;
            tr.top = has_img ? iy + icy + 1 : body.top + t->pad_cy / 2;
            tr.bottom = body.bottom - 1;
            tr.left += 2;
            tr.right -= 2;
        }
        if (has_img) {
            int idx = b->image & 0xFFFF;
            HIMAGELIST il = t->il[0];
            int disabled = !enabled || indet;
            if (hot && t->il[1] && idx < __aw_comctl32_ImageList_GetImageCount(t->il[1]))
                il = t->il[1];
            if (disabled && t->il[2] && idx < __aw_comctl32_ImageList_GetImageCount(t->il[2])) {
                il = t->il[2];
                disabled = 0;
            }
            ctl_il_draw(il, idx, hdc, ix + off, iy + off, disabled);
        }
        if (text) {
            UINT fmt = DT_SINGLELINE | DT_END_ELLIPSIS | (list ? DT_LEFT | DT_VCENTER : DT_CENTER | DT_TOP);
            if ((style & TBSTYLE_NOPREFIX) || (b->style & BTNS_NOPREFIX))
                fmt |= DT_NOPREFIX;
            fmt = (fmt & ~t->dt_mask) | (t->dt_flags & t->dt_mask);
            tr.left += off;
            tr.right += off;
            tr.top += off;
            tr.bottom += off;
            if (!enabled) {
                RECT sr = tr;
                sr.left++;
                sr.top++;
                sr.right++;
                sr.bottom++;
                ctl_text(hdc, font, text, sr, fmt, __aw_user32_GetSysColor(COLOR_BTNHIGHLIGHT));
            }
            ctl_text(hdc, font, text, tr, fmt, cd.clrText);
        }
    }
post:
    if (custom && (cdr & CDRF_NOTIFYPOSTPAINT)) {
        cd.nmcd.dwDrawStage = CDDS_ITEMPOSTPAINT;
        tb_notify(t, &cd.nmcd.hdr, NM_CUSTOMDRAW);
    }
}

static void tb_erase(tb_t *t, HDC hdc, const RECT *cr)
{
    DWORD style = tb_style(t);
    int done = 0;
    if (style & TBSTYLE_TRANSPARENT) {
        HWND parent = __aw_user32_GetParent(t->hwnd);
        if (parent) {
            POINT pt = {0, 0}, old;
            __aw_user32_MapWindowPoints(t->hwnd, parent, &pt, 1);
            __aw_gdi32_SetWindowOrgEx(hdc, pt.x, pt.y, &old);
            done = __aw_user32_SendMessageW(parent, WM_ERASEBKGND, (WPARAM)hdc, 0) != 0;
            __aw_gdi32_SetWindowOrgEx(hdc, old.x, old.y, NULL);
        }
    }
    if (!done) {
        HBRUSH face = __aw_user32_GetSysColorBrush(COLOR_BTNFACE);
        if (face)
            __aw_user32_FillRect(hdc, cr, face);
    }
    if (!(style & CCS_NODIVIDER)) {
        ctl_hline(hdc, cr->left, cr->right, 0, __aw_user32_GetSysColor(COLOR_BTNSHADOW));
        ctl_hline(hdc, cr->left, cr->right, 1, __aw_user32_GetSysColor(COLOR_BTNHIGHLIGHT));
    }
}

static void tb_paint(tb_t *t)
{
    PAINTSTRUCT ps;
    HWND hwnd = t->hwnd;
    HDC hdc = __aw_user32_BeginPaint(hwnd, &ps);
    if (!hdc)
        return;
    RECT cr;
    __aw_user32_GetClientRect(hwnd, &cr);
    DWORD style = tb_style(t);
    tb_erase(t, hdc, &cr);
    NMTBCUSTOMDRAW_ cd;
    memset(&cd, 0, sizeof cd);
    cd.nmcd.dwDrawStage = CDDS_PREPAINT;
    cd.nmcd.hdc = hdc;
    cd.nmcd.rc = cr;
    LRESULT r = tb_notify(t, &cd.nmcd.hdr, NM_CUSTOMDRAW);
    if (!(t = tb_of(hwnd))) {
        __aw_user32_EndPaint(hwnd, &ps);
        return;
    }
    if (!(r & CDRF_SKIPDEFAULT)) {
        HFONT font = ctl_font(hwnd);
        int custom = (r & CDRF_NOTIFYITEMDRAW) != 0;
        for (int i = 0; t && i < t->n; i++) {
            if (t->b[i].state & TBSTATE_HIDDEN)
                continue;
            RECT x;
            const RECT *br = &t->b[i].rc;
            x.left = br->left > ps.rcPaint.left ? br->left : ps.rcPaint.left;
            x.right = br->right < ps.rcPaint.right ? br->right : ps.rcPaint.right;
            x.top = br->top > ps.rcPaint.top ? br->top : ps.rcPaint.top;
            x.bottom = br->bottom < ps.rcPaint.bottom ? br->bottom : ps.rcPaint.bottom;
            if (x.left >= x.right || x.top >= x.bottom)
                continue;
            tb_paint_button(t, hdc, i, style, font, custom);
            if (custom)
                t = tb_of(hwnd);
        }
    }
    if (t && (r & CDRF_NOTIFYPOSTPAINT)) {
        cd.nmcd.dwDrawStage = CDDS_POSTPAINT;
        tb_notify(t, &cd.nmcd.hdr, NM_CUSTOMDRAW);
    }
    __aw_user32_EndPaint(hwnd, &ps);
}

/* ------------------------------------------------------------------ bitmaps */
static HIMAGELIST tb_default_list(tb_t *t)
{
    if (!t->il[0]) {
        t->own_il = __aw_comctl32_ImageList_Create(t->bmp_cx, t->bmp_cy, 0x20 /* ILC_COLOR32 */ | 1 /* ILC_MASK */, 16, 16);
        t->il[0] = t->own_il;
    }
    return t->il[0];
}

static int std_image_count(UINT_PTR id)
{
    switch (id) {
    case IDB_STD_SMALL_COLOR:
    case IDB_STD_LARGE_COLOR:
        return 15;
    case IDB_VIEW_SMALL_COLOR:
    case IDB_VIEW_LARGE_COLOR:
        return 12;
    case IDB_HIST_SMALL_COLOR:
    case IDB_HIST_LARGE_COLOR:
    case IDB_HIST_NORMAL:
    case IDB_HIST_HOT:
    case IDB_HIST_DISABLED:
    case IDB_HIST_PRESSED:
        return 5;
    default:
        return 0;
    }
}

static LRESULT tb_add_bitmap_new(tb_t *t, HIMAGELIST il, const TBADDBITMAP_ *ab);

/* TB_ADDBITMAP: returns the index of the first image added, -1 on failure */
static LRESULT tb_add_bitmap(tb_t *t, int count, const TBADDBITMAP_ *ab)
{
    if (!ab)
        return -1;
    HIMAGELIST il = tb_default_list(t);
    if (!il)
        return -1;
    /* the same bitmap added again: its first index, as comctl32 */
    for (int k = 0; k < t->nadded; k++)
        if (t->added[k].hi == ab->hInst && t->added[k].id == ab->nID)
            return t->added[k].first;
    int before = __aw_comctl32_ImageList_GetImageCount(il);
    LRESULT r = tb_add_bitmap_new(t, il, ab);
    if (r >= 0) {
        void *na = realloc(t->added, (size_t)(t->nadded + 1) * sizeof *t->added);
        if (na) {
            t->added = na;
            t->added[t->nadded].hi = ab->hInst;
            t->added[t->nadded].id = ab->nID;
            t->added[t->nadded].first = before;
            t->nadded++;
        }
    }
    (void)count;
    return r;
}

static LRESULT tb_add_bitmap_new(tb_t *t, HIMAGELIST il, const TBADDBITMAP_ *ab)
{
    if (ab->hInst == TB_HINST_COMMCTRL) {
        int n = std_image_count(ab->nID);
        if (!n)
            return -1;
        int first = __aw_comctl32_ImageList_GetImageCount(il);
        __aw_comctl32_ImageList_SetImageCount(il, (UINT)(first + n));
        tb_changed(t);
        return first;
    }
    HBITMAP bmp;
    int own = 0;
    if (!ab->hInst) {
        bmp = (HBITMAP)ab->nID;
    } else {
        bmp = (HBITMAP)__aw_user32_LoadImageW(ab->hInst, (LPCWSTR)ab->nID, 0 /* IMAGE_BITMAP */, 0, 0, 0);
        own = 1;
    }
    if (!bmp)
        return -1;
    int first = __aw_comctl32_ImageList_AddMasked(il, bmp, 0x00C0C0C0);
    if (own)
        __aw_gdi32_DeleteObject(bmp);
    tb_changed(t);
    return first;
}

/* ------------------------------------------------------------------ button info */
static int tb_info_index(tb_t *t, WPARAM wp, const TBBUTTONINFO_ *bi)
{
    if (bi->dwMask & TBIF_BYINDEX)
        return (int)wp >= 0 && (int)wp < t->n ? (int)wp : -1;
    return tb_index_of(t, (int)wp);
}

static int copy_text_out(const WCHAR *s, void *buf, int cch, int unicode)
{
    if (!s)
        s = ctl_empty_w;
    if (unicode) {
        int n = ctl_wlen(s);
        if (buf && cch > 0) {
            int c = n < cch - 1 ? n : cch - 1;
            memcpy(buf, s, (size_t)c * sizeof(WCHAR));
            ((WCHAR *)buf)[c] = 0;
        }
        return n;
    }
    char *u = aw_w2u(s, -1);
    int n = u ? (int)strlen(u) : 0;
    if (buf && cch > 0) {
        int c = n < cch - 1 ? n : cch - 1;
        if (u)
            memcpy(buf, u, (size_t)c);
        ((char *)buf)[c] = 0;
    }
    free(u);
    return n;
}

static LRESULT tb_get_info(tb_t *t, WPARAM wp, TBBUTTONINFO_ *bi, int unicode)
{
    if (!bi || bi->cbSize < offsetof(TBBUTTONINFO_, pszText))
        return -1;
    int i = tb_info_index(t, wp, bi);
    if (i < 0)
        return -1;
    tb_btn *b = &t->b[i];
    if (bi->dwMask & TBIF_COMMAND)
        bi->idCommand = b->id;
    if (bi->dwMask & TBIF_IMAGE)
        bi->iImage = b->image;
    if (bi->dwMask & TBIF_LPARAM)
        bi->lParam = b->data;
    if (bi->dwMask & TBIF_SIZE)
        bi->cx = (WORD)(b->rc.right - b->rc.left);
    if (bi->dwMask & TBIF_STATE)
        bi->fsState = b->state;
    if (bi->dwMask & TBIF_STYLE)
        bi->fsStyle = b->style;
    /* only a caption set by pointer: comctl32 does not look into the string pool here */
    if ((bi->dwMask & TBIF_TEXT) && bi->pszText && bi->cbSize >= sizeof(TBBUTTONINFO_))
        copy_text_out(b->text, bi->pszText, bi->cchText, unicode);
    return i;
}

static LRESULT tb_set_info(tb_t *t, WPARAM wp, const TBBUTTONINFO_ *bi, int unicode)
{
    if (!bi || bi->cbSize < offsetof(TBBUTTONINFO_, pszText))
        return FALSE;
    int i = tb_info_index(t, wp, bi);
    if (i < 0)
        return FALSE;
    tb_btn *b = &t->b[i];
    if (bi->dwMask & TBIF_COMMAND)
        b->id = bi->idCommand;
    if (bi->dwMask & TBIF_IMAGE)
        b->image = bi->iImage;
    if (bi->dwMask & TBIF_LPARAM)
        b->data = bi->lParam;
    if (bi->dwMask & TBIF_SIZE)
        b->cx = bi->cx;
    if (bi->dwMask & TBIF_STATE)
        b->state = bi->fsState;
    if (bi->dwMask & TBIF_STYLE)
        b->style = bi->fsStyle;
    if ((bi->dwMask & TBIF_TEXT) && bi->cbSize >= sizeof(TBBUTTONINFO_)) {
        if (bi->pszText && has_string_ptr((INT_PTR)bi->pszText)) {
            btn_set_text(b, bi->pszText, unicode);
            b->istr = -1;
        } else {
            btn_set_text(b, NULL, unicode);
            b->istr = (INT_PTR)bi->pszText;
        }
    }
    tb_changed(t);
    return TRUE;
}

/* ------------------------------------------------------------------ state messages */
static LRESULT tb_set_state_bit(tb_t *t, int id, BYTE bit, int on)
{
    int i = tb_index_of(t, id);
    if (i < 0)
        return FALSE;
    tb_btn *b = &t->b[i];
    BYTE old = b->state;
    if (on)
        b->state |= bit;
    else
        b->state &= (BYTE)~bit;
    if (bit == TBSTATE_CHECKED && on && (b->style & TBSTYLE_CHECKGROUP) == TBSTYLE_CHECKGROUP) {
        for (int k = i - 1; k >= 0 && (t->b[k].style & TBSTYLE_CHECKGROUP) == TBSTYLE_CHECKGROUP; k--)
            t->b[k].state &= (BYTE)~TBSTATE_CHECKED;
        for (int k = i + 1; k < t->n && (t->b[k].style & TBSTYLE_CHECKGROUP) == TBSTYLE_CHECKGROUP; k++)
            t->b[k].state &= (BYTE)~TBSTATE_CHECKED;
        __aw_user32_InvalidateRect(t->hwnd, NULL, TRUE);
    }
    if (bit == TBSTATE_ENABLED && !on && t->hot == i)
        t->hot = -1;
    if (old != b->state) {
        if (bit == TBSTATE_HIDDEN)
            tb_changed(t);
        else
            invalidate_btn(t, i);
    }
    return TRUE;
}

static LRESULT tb_test_state(tb_t *t, int id, BYTE bit)
{
    int i = tb_index_of(t, id);
    if (i < 0)
        return -1;
    return (t->b[i].state & bit) ? TRUE : FALSE;
}

/* ------------------------------------------------------------------ mouse */
static void tb_track_leave(tb_t *t)
{
    if (t->tracking)
        return;
    TRACKMOUSEEVENT tme;
    tme.cbSize = sizeof tme;
    tme.dwFlags = TB_TME_LEAVE;
    tme.hwndTrack = t->hwnd;
    tme.dwHoverTime = 0;
    if (__aw_user32_TrackMouseEvent(&tme))
        t->tracking = 1;
}

static void tb_press(tb_t *t, int i, int part)
{
    t->pressed = i;
    t->pressed_shown = part;
    t->b[i].state |= TBSTATE_PRESSED;
    invalidate_btn(t, i);
}

static void tb_unpress(tb_t *t)
{
    if (t->pressed >= 0 && t->pressed < t->n) {
        t->b[t->pressed].state &= (BYTE)~TBSTATE_PRESSED;
        invalidate_btn(t, t->pressed);
    }
    t->pressed = -1;
    t->pressed_shown = 0;
}

static void tb_lbuttondown(tb_t *t, POINT pt)
{
    HWND h = t->hwnd;
    int i = tb_button_at_pt(t, pt);
    if (i < 0 || !(t->b[i].state & TBSTATE_ENABLED))
        return;
    if (tb_style(t) & TBSTYLE_FLAT) { /* the pressed button becomes the hot one */
        if (!(t = tb_set_hot(t, i, HICF_MOUSE | 0x80 /* HICF_LMOUSE */)) || i >= t->n)
            return;
    }
    tb_btn *b = &t->b[i];
    int dropdown = (b->style & BTNS_WHOLEDROPDOWN) ||
                   ((b->style & BTNS_DROPDOWN) && (!(t->exstyle & TBSTYLE_EX_DRAWDDARROWS) || in_arrow_part(t, b, pt)));
    if (dropdown) {
        tb_press(t, i, 2);
        __aw_user32_UpdateWindow(h);
        LRESULT r = tb_notify_toolbar(t, TBN_DROPDOWN, i);
        if (!(t = tb_of(h)))
            return;
        tb_unpress(t);
        if (r != TBDDRET_TREATPRESSED)
            return;
        i = tb_button_at_pt(t, pt);
        if (i < 0)
            return;
    }
    tb_notify_toolbar(t, TBN_BEGINDRAG, i);
    if (!(t = tb_of(h)) || i >= t->n)
        return;
    tb_press(t, i, 1);
    __aw_user32_SetCapture(h);
}

static void tb_lbuttonup(tb_t *t, POINT pt)
{
    HWND h = t->hwnd;
    int hit = tb_button_at_pt(t, pt);
    if (t->pressed >= 0) {
        int i = t->pressed;
        int id = t->b[i].id;
        tb_unpress(t);
        if (__aw_user32_GetCapture() == h)
            __aw_user32_ReleaseCapture();
        if (!(t = tb_of(h)))
            return;
        int clicked = hit == i && (t->b[i].state & TBSTATE_ENABLED);
        if (clicked)
            tb_click(t, i);
        NMHDR n;
        tb_notify(t, &n, NM_RELEASEDCAPTURE);
        if (!(t = tb_of(h)))
            return;
        tb_notify_toolbar(t, TBN_ENDDRAG, i < t->n ? i : -1);
        if (!(t = tb_of(h)))
            return;
        if (clicked && t->notify)
            __aw_user32_SendMessageW(t->notify, WM_COMMAND, MAKEWPARAM(id, 0 /* BN_CLICKED */), (LPARAM)h);
        if (!(t = tb_of(h)))
            return;
    }
    tb_notify_mouse(t, NM_CLICK, hit, pt);
}

static void tb_mousemove(tb_t *t, POINT pt)
{
    int i = tb_button_at_pt(t, pt);
    if (t->pressed >= 0) {
        int over = i == t->pressed;
        tb_btn *b = &t->b[t->pressed];
        int shown = (b->state & TBSTATE_PRESSED) != 0;
        if (over != shown) {
            if (over)
                b->state |= TBSTATE_PRESSED;
            else
                b->state &= (BYTE)~TBSTATE_PRESSED;
            invalidate_btn(t, t->pressed);
        }
    }
    if (tb_style(t) & TBSTYLE_FLAT) {
        tb_track_leave(t);
        tb_set_hot(t, i, HICF_MOUSE);
    }
}

/* ------------------------------------------------------------------ messages */
static LRESULT tb_msg(HWND hwnd, tb_t *t, UINT msg, WPARAM wp, LPARAM lp, int *handled)
{
    *handled = 1;
    switch (msg) {
    case TB_BUTTONSTRUCTSIZE:
        t->struct_size = (int)wp;
        return 0;
    case TB_ADDBUTTONSA:
    case TB_ADDBUTTONSW:
        return tb_insert(t, t->n, (const BYTE *)lp, (int)wp, msg == TB_ADDBUTTONSW);
    case TB_INSERTBUTTONA:
    case TB_INSERTBUTTONW:
        return tb_insert(t, (int)wp, (const BYTE *)lp, 1, msg == TB_INSERTBUTTONW);
    case TB_DELETEBUTTON:
        return tb_delete(t, (int)wp);
    case TB_BUTTONCOUNT:
        return t->n;
    case TB_GETBUTTON:
        if ((int)wp < 0 || (int)wp >= t->n || !lp)
            return FALSE;
        {
            TBBUTTON tmp;
            fill_tbbutton(t, &t->b[(int)wp], &tmp);
            int s = tb_stride(t);
            memcpy((void *)lp, &tmp, (size_t)(s < (int)sizeof tmp ? s : (int)sizeof tmp));
        }
        return TRUE;
    case TB_COMMANDTOINDEX:
        return tb_index_of(t, (int)wp);
    case TB_ENABLEBUTTON:
        return tb_set_state_bit(t, (int)wp, TBSTATE_ENABLED, LOWORD(lp) != 0);
    case TB_CHECKBUTTON:
        return tb_set_state_bit(t, (int)wp, TBSTATE_CHECKED, LOWORD(lp) != 0);
    case TB_PRESSBUTTON:
        return tb_set_state_bit(t, (int)wp, TBSTATE_PRESSED, LOWORD(lp) != 0);
    case TB_HIDEBUTTON:
        return tb_set_state_bit(t, (int)wp, TBSTATE_HIDDEN, LOWORD(lp) != 0);
    case TB_INDETERMINATE:
        return tb_set_state_bit(t, (int)wp, TBSTATE_INDETERMINATE, LOWORD(lp) != 0);
    case TB_MARKBUTTON:
        return tb_set_state_bit(t, (int)wp, TBSTATE_MARKED, LOWORD(lp) != 0);
    case TB_ISBUTTONENABLED:
        return tb_test_state(t, (int)wp, TBSTATE_ENABLED);
    case TB_ISBUTTONCHECKED:
        return tb_test_state(t, (int)wp, TBSTATE_CHECKED);
    case TB_ISBUTTONPRESSED:
        return tb_test_state(t, (int)wp, TBSTATE_PRESSED);
    case TB_ISBUTTONHIDDEN:
        return tb_test_state(t, (int)wp, TBSTATE_HIDDEN);
    case TB_ISBUTTONINDETERMINATE:
        return tb_test_state(t, (int)wp, TBSTATE_INDETERMINATE);
    case TB_ISBUTTONHIGHLIGHTED:
        return tb_test_state(t, (int)wp, TBSTATE_MARKED);
    case TB_SETSTATE: {
        int i = tb_index_of(t, (int)wp);
        if (i < 0)
            return FALSE;
        BYTE old = t->b[i].state;
        t->b[i].state = (BYTE)LOWORD(lp);
        if ((old ^ t->b[i].state) & TBSTATE_HIDDEN)
            tb_changed(t);
        else
            invalidate_btn(t, i);
        return TRUE;
    }
    case TB_GETSTATE: {
        int i = tb_index_of(t, (int)wp);
        return i < 0 ? -1 : t->b[i].state;
    }
    case TB_ADDBITMAP:
        return tb_add_bitmap(t, (int)wp, (const TBADDBITMAP_ *)lp);
    case TB_LOADIMAGES: {
        TBADDBITMAP_ ab;
        ab.hInst = (HINSTANCE)lp;
        ab.nID = wp;
        tb_add_bitmap(t, 0, &ab);
        return t->il[0] ? __aw_comctl32_ImageList_GetImageCount(t->il[0]) : 0;
    }
    case TB_ADDSTRINGA:
    case TB_ADDSTRINGW: {
        LRESULT r = tb_add_strings(t, (HINSTANCE)wp, lp, msg == TB_ADDSTRINGW);
        tb_changed(t);
        return r;
    }
    case TB_GETSTRINGA:
    case TB_GETSTRINGW: {
        int idx = (int)HIWORD(wp), cch = (int)LOWORD(wp);
        if (idx < 0 || idx >= t->nstr)
            return -1;
        return copy_text_out(t->strs[idx], (void *)lp, cch, msg == TB_GETSTRINGW);
    }
    case TB_GETITEMRECT:
        if ((int)wp < 0 || (int)wp >= t->n || !lp || (t->b[(int)wp].state & TBSTATE_HIDDEN))
            return FALSE;
        *(RECT *)lp = t->b[(int)wp].rc;
        return TRUE;
    case TB_GETRECT: {
        int i = tb_index_of(t, (int)wp);
        if (i < 0 || !lp)
            return FALSE;
        *(RECT *)lp = t->b[i].rc;
        return TRUE;
    }
    case TB_GETITEMDROPDOWNRECT: {
        if ((int)wp < 0 || (int)wp >= t->n || !lp)
            return FALSE;
        tb_btn *b = &t->b[(int)wp];
        if (!(b->style & BTNS_DROPDOWN))
            return FALSE;
        RECT r = b->rc;
        if (btn_arrow_w(t, b))
            r.left = r.right - TB_DDARROW_W;
        *(RECT *)lp = r;
        return TRUE;
    }
    case TB_SETBUTTONSIZE:
        t->req_cx = LOWORD(lp) ? (short)LOWORD(lp) : TB_DEF_BTN_CX;
        t->req_cy = HIWORD(lp) ? (short)HIWORD(lp) : TB_DEF_BTN_CY;
        tb_changed(t);
        return TRUE;
    case TB_GETBUTTONSIZE:
        return MAKELONG(t->btn_cx, t->btn_cy);
    case TB_SETBITMAPSIZE:
        t->bmp_cx = (short)LOWORD(lp);
        t->bmp_cy = (short)HIWORD(lp);
        if (t->own_il && t->il[0] == t->own_il && !__aw_comctl32_ImageList_GetImageCount(t->own_il))
            __aw_comctl32_ImageList_SetIconSize(t->own_il, t->bmp_cx, t->bmp_cy);
        tb_changed(t);
        return TRUE;
    case TB_GETBITMAPFLAGS:
        return 0;
    case TB_AUTOSIZE:
        tb_autosize(t);
        return 0;
    case TB_SETIMAGELIST:
    case TB_SETHOTIMAGELIST:
    case TB_SETDISABLEDIMAGELIST: {
        int k = msg == TB_SETIMAGELIST ? 0 : msg == TB_SETHOTIMAGELIST ? 1 : 2;
        HIMAGELIST old = t->il[k];
        t->il[k] = (HIMAGELIST)lp;
        if (k == 0 && old == t->own_il && old != t->il[0]) {
            /* the program's list replaces the one TB_ADDBITMAP made; that one is returned, as comctl32 */
            t->own_il = NULL;
        }
        if (k == 0)
            tb_changed(t);
        else
            __aw_user32_InvalidateRect(hwnd, NULL, TRUE);
        return (LRESULT)(uintptr_t)old;
    }
    case TB_GETIMAGELIST:
        return (LRESULT)(uintptr_t)t->il[0];
    case TB_GETHOTIMAGELIST:
        return (LRESULT)(uintptr_t)t->il[1];
    case TB_GETDISABLEDIMAGELIST:
        return (LRESULT)(uintptr_t)t->il[2];
    case TB_GETIMAGELISTCOUNT:
        return 1;
    case TB_SETSTYLE:
        __aw_user32_SetWindowLongW(hwnd, GWL_STYLE, (LONG)lp);
        tb_changed(t);
        return 0;
    case TB_GETSTYLE:
        return (LRESULT)tb_style(t);
    case TB_SETEXTENDEDSTYLE: {
        DWORD old = t->exstyle, mask = wp ? (DWORD)wp : 0xFFFFFFFFu;
        t->exstyle = (t->exstyle & ~mask) | ((DWORD)lp & mask);
        tb_changed(t);
        return old;
    }
    case TB_GETEXTENDEDSTYLE:
        return t->exstyle;
    case TB_GETBUTTONTEXTA:
    case TB_GETBUTTONTEXTW: {
        int i = tb_index_of(t, (int)wp);
        if (i < 0)
            return -1;
        const WCHAR *s = btn_text(t, &t->b[i]);
        if (!s)
            return -1;
        return copy_text_out(s, (void *)lp, lp ? 0x7FFFFFFF : 0, msg == TB_GETBUTTONTEXTW);
    }
    case TB_GETBUTTONINFOA:
    case TB_GETBUTTONINFOW:
        return tb_get_info(t, wp, (TBBUTTONINFO_ *)lp, msg == TB_GETBUTTONINFOW);
    case TB_SETBUTTONINFOA:
    case TB_SETBUTTONINFOW:
        return tb_set_info(t, wp, (const TBBUTTONINFO_ *)lp, msg == TB_SETBUTTONINFOW);
    case TB_SETCMDID:
        if ((int)wp < 0 || (int)wp >= t->n)
            return FALSE;
        t->b[(int)wp].id = (int)lp;
        return TRUE;
    case TB_CHANGEBITMAP: {
        int i = tb_index_of(t, (int)wp);
        if (i < 0)
            return FALSE;
        t->b[i].image = (int)lp;
        invalidate_btn(t, i);
        return TRUE;
    }
    case TB_GETBITMAP: {
        int i = tb_index_of(t, (int)wp);
        return i < 0 ? -1 : t->b[i].image;
    }
    case TB_HITTEST: {
        POINT *p = (POINT *)lp;
        return p ? tb_hit(t, *p) : -1;
    }
    case TB_GETHOTITEM:
        return t->hot;
    case TB_SETHOTITEM:
    case TB_SETHOTITEM2: {
        int old = t->hot;
        tb_set_hot(t, (int)wp, 0);
        return old;
    }
    case TB_SETINDENT:
        t->indent = (int)wp;
        tb_changed(t);
        return TRUE;
    case TB_SETMAXTEXTROWS:
        t->max_text_rows = (int)wp;
        tb_changed(t);
        return TRUE;
    case TB_GETTEXTROWS:
        return t->max_text_rows;
    case TB_SETROWS:
        if (lp) {
            RECT *r = (RECT *)lp;
            r->left = 0;
            r->top = 0;
            r->right = t->total_w;
            r->bottom = t->total_h;
        }
        return 0;
    case TB_GETROWS:
        return t->rows;
    case TB_SETBUTTONWIDTH:
        t->min_w = (short)LOWORD(lp);
        t->max_w = (short)HIWORD(lp);
        tb_changed(t);
        return TRUE;
    case TB_SETPADDING: {
        LRESULT old = MAKELONG(t->pad_cx, t->pad_cy);
        t->pad_cx = (short)LOWORD(lp);
        t->pad_cy = (short)HIWORD(lp);
        tb_changed(t);
        return old;
    }
    case TB_GETPADDING:
        return MAKELONG(t->pad_cx, t->pad_cy);
    case TB_SETLISTGAP:
        t->list_gap = (int)wp;
        tb_changed(t);
        return 0;
    case TB_SETDRAWTEXTFLAGS: {
        DWORD old = t->dt_flags;
        t->dt_mask = (UINT)wp;
        t->dt_flags = (t->dt_flags & ~(UINT)wp) | ((UINT)lp & (UINT)wp);
        __aw_user32_InvalidateRect(hwnd, NULL, TRUE);
        return old;
    }
    case TB_GETMAXSIZE:
    case TB_GETIDEALSIZE: {
        SIZE *s = (SIZE *)lp;
        if (!s)
            return FALSE;
        if (msg == TB_GETIDEALSIZE) {
            if (wp)
                s->cy = t->total_h;
            else
                s->cx = t->total_w;
        } else {
            s->cx = t->total_w;
            s->cy = t->total_h;
        }
        return TRUE;
    }
    case TB_SETPARENT: {
        HWND old = t->notify;
        t->notify = (HWND)wp;
        return (LRESULT)(uintptr_t)old;
    }
    case TB_GETTOOLTIPS:
        return (LRESULT)(uintptr_t)t->tooltips;
    case TB_SETTOOLTIPS:
        t->tooltips = (HWND)wp;
        return 0;
    case TB_SAVERESTOREA:
    case TB_SAVERESTOREW:
        return FALSE;
    case TB_REPLACEBITMAP:
        return FALSE;
    case CCM_SETUNICODEFORMAT: {
        int old = t->unicode;
        t->unicode = wp != 0;
        return old;
    }
    case CCM_GETUNICODEFORMAT:
        return t->unicode;
    case CCM_SETVERSION:
        return 6;
    case CCM_GETVERSION:
        return 6;
    case WM_PAINT:
        tb_paint(t);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        if (wp == TB_SIZE_RESTORED && !t->in_autosize && !(tb_style(t) & CCS_NORESIZE)) {
            tb_autosize(t);
        } else {
            tb_changed(t);
        }
        *handled = 0;
        return 0;
    case WM_STYLECHANGED:
        tb_changed(t);
        *handled = 0;
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: {
        POINT pt = {(short)LOWORD(lp), (short)HIWORD(lp)};
        tb_lbuttondown(t, pt);
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT pt = {(short)LOWORD(lp), (short)HIWORD(lp)};
        tb_lbuttonup(t, pt);
        return 0;
    }
    case WM_RBUTTONUP: {
        POINT pt = {(short)LOWORD(lp), (short)HIWORD(lp)};
        tb_notify_mouse(t, NM_RCLICK, tb_button_at_pt(t, pt), pt);
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT pt = {(short)LOWORD(lp), (short)HIWORD(lp)};
        tb_mousemove(t, pt);
        return 0;
    }
    case WM_MOUSELEAVE:
        t->tracking = 0;
        if (t->pressed < 0)
            tb_set_hot(t, -1, HICF_MOUSE);
        return 0;
    case WM_CAPTURECHANGED:
        if ((HWND)lp != hwnd && t->pressed >= 0)
            tb_unpress(t);
        return 0;
    case WM_GETDLGCODE:
        return 0;
    default:
        *handled = 0;
        return 0;
    }
}

LRESULT WINAPI aw_toolbar_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    tb_t *t = tb_of(hwnd);
    LRESULT res;
    int handled;
    if (msg == WM_CREATE) {
        const tb_createstruct *cs = (const tb_createstruct *)lp;
        t = ctl_alloc(hwnd, sizeof(tb_t));
        if (!t)
            return -1;
        t->hwnd = hwnd;
        t->notify = cs && cs->hwndParent ? cs->hwndParent : __aw_user32_GetParent(hwnd);
        t->struct_size = (int)sizeof(TBBUTTON);
        t->bmp_cx = TB_DEF_BMP_CX;
        t->bmp_cy = TB_DEF_BMP_CY;
        t->req_cx = TB_DEF_BTN_CX;
        t->req_cy = TB_DEF_BTN_CY;
        t->pad_cx = TB_DEF_PAD_CX;
        t->pad_cy = TB_DEF_PAD_CY;
        t->list_gap = TB_LISTGAP;
        t->max_text_rows = 1;
        t->hot = -1;
        t->pressed = -1;
        t->unicode = 1;
        tb_layout(t);
        tb_autosize(t);
        return 0;
    }
    if (msg == WM_NCDESTROY) {
        if (t) {
            for (int i = 0; i < t->n; i++)
                ctl_wfree(t->b[i].text);
            free(t->b);
            for (int i = 0; i < t->nstr; i++)
                free(t->strs[i]);
            free(t->strs);
            if (t->own_il)
                __aw_comctl32_ImageList_Destroy(t->own_il);
            free(t->added);
        }
        ctl_free(hwnd);
        return __aw_user32_DefWindowProcW(hwnd, msg, wp, lp);
    }
    if (!t)
        return __aw_user32_DefWindowProcW(hwnd, msg, wp, lp);
    if (msg == WM_SETFONT) {
        ctl_common_msg(hwnd, msg, wp, lp, &res);
        tb_changed(t);
        return 0;
    }
    if (ctl_common_msg(hwnd, msg, wp, lp, &res))
        return res;
    res = tb_msg(hwnd, t, msg, wp, lp, &handled);
    if (handled)
        return res;
    return __aw_user32_DefWindowProcW(hwnd, msg, wp, lp);
}

/* ------------------------------------------------------------------ CreateToolbarEx */
API(comctl32, HWND, CreateToolbarEx, (HWND parent, DWORD style, UINT id, int nbitmaps, HINSTANCE bminst,
                                      UINT_PTR bmid, const TBBUTTON *buttons, int nbuttons, int dxbutton,
                                      int dybutton, int dxbitmap, int dybitmap, UINT structsize))
{
    static const WCHAR cls[] = {'T', 'o', 'o', 'l', 'b', 'a', 'r', 'W', 'i', 'n', 'd', 'o', 'w', '3', '2', 0};
    HWND h = __aw_user32_CreateWindowExW(0, cls, NULL, style | WS_CHILD, 0, 0, 100, 30, parent,
                                         (HMENU)(INT_PTR)(INT)id /* GWLP_ID reads back sign-extended */, NULL, NULL);
    if (!h)
        return NULL;
    __aw_user32_SendMessageW(h, TB_BUTTONSTRUCTSIZE, structsize, 0);
    if (dxbitmap < 0)
        dxbitmap = 16;
    if (dybitmap < 0)
        dybitmap = 16;
    if (dxbitmap == 0 || dybitmap == 0)
        dxbitmap = dybitmap = 16;
    __aw_user32_SendMessageW(h, TB_SETBITMAPSIZE, 0, MAKELPARAM(dxbitmap, dybitmap));
    if (dxbutton < 0)
        dxbutton = dxbitmap;
    if (dybutton < 0)
        dybutton = dybitmap;
    /* comctl32 sends TB_SETBITMAPSIZE here as well (a long-standing quirk that programs depend on) */
    if (dxbutton != 0 && dybutton != 0)
        __aw_user32_SendMessageW(h, TB_SETBITMAPSIZE, 0, MAKELPARAM(dxbutton, dybutton));
    if (nbitmaps > 0 || bminst == TB_HINST_COMMCTRL) {
        TBADDBITMAP_ ab;
        ab.hInst = bminst;
        ab.nID = bmid;
        __aw_user32_SendMessageW(h, TB_ADDBITMAP, (WPARAM)nbitmaps, (LPARAM)&ab);
    }
    if (nbuttons > 0)
        __aw_user32_SendMessageW(h, TB_ADDBUTTONSW, (WPARAM)nbuttons, (LPARAM)buttons);
    return h;
}

/* the Windows 3.x form: the same, with the default sizes */
API(comctl32, HWND, CreateToolbar, (HWND parent, DWORD style, UINT id, int nbitmaps, HINSTANCE bminst, UINT_PTR bmid,
                                    const TBBUTTON *buttons, int nbuttons))
{
    return __aw_comctl32_CreateToolbarEx(parent, style, id, nbitmaps, bminst, bmid, buttons, nbuttons, 0, 0, 0, 0,
                                         12 /* the Windows 3.x TBBUTTON, without dwData and iString */);
}
