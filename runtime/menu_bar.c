/* anywin - the menu bar of a top-level window: layout, painting, hover highlight and the related
 * user32 calls. user32's non-client code asks for the height and has the bar painted through the
 * aw_menubar_* hooks; menu_popup.c tracks the bar (aw_menubar_track). A bar is made of rows of
 * SM_CYMENU pixels: items that do not fit wrap to the next row. Owner-draw and bitmap items take
 * room but are not drawn. */
#include "menu_int.h"

#define BAR_ROW_H 20 /* GetSystemMetrics(SM_CYMENU) */
#define BAR_PAD 7
#define BAR_SEP_W 8
#define BAR_DT_CENTER 0x0001
#define BAR_DT_VCENTER 0x0004
#define BAR_DT_SINGLELINE 0x0020
#define BAR_DT_CALCRECT 0x0400
#define BAR_RGB(r, g, b) ((COLORREF)((r) | ((g) << 8) | ((b) << 16)))

extern int WINAPI __aw_user32_DrawTextW(HDC, LPCWSTR, int, RECT *, UINT);
extern DWORD WINAPI __aw_user32_GetSysColor(int);
extern BOOL WINAPI __aw_user32_SetWindowPos(HWND, HWND, int, int, int, int, UINT);

static HWND g_sel_wnd, g_hot_wnd; /* the window whose bar has a tracked / hovered item */
static int g_sel = -1, g_hot = -1;

/* Item rectangles relative to the bar's top-left, for a bar `width` pixels wide. r holds m->n
 * entries or is NULL. Returns the bar's height: 0 for an empty menu. */
static int bar_layout(const aw_menu *m, int width, RECT *r)
{
    if (!m || !m->n)
        return 0;
    HDC dc = __aw_gdi32_CreateCompatibleDC(NULL);
    if (!dc)
        return BAR_ROW_H;
    __aw_gdi32_SelectObject(dc, __aw_gdi32_GetStockObject(17 /* DEFAULT_GUI_FONT */));
    int x = 0, y = 0, row = 0, justify = -1;
    for (int i = 0; i < m->n; i++) {
        const aw_mitem *it = &m->it[i];
        int w = 2 * BAR_PAD;
        if (it->fType & MFT_SEPARATOR) {
            w = BAR_SEP_W;
        } else if (it->text && *it->text) {
            RECT t = {0, 0, 0, 0};
            __aw_user32_DrawTextW(dc, it->text, -1, &t, BAR_DT_SINGLELINE | BAR_DT_CALCRECT);
            w += t.right - t.left;
        }
        if (i > row && ((it->fType & (MFT_MENUBREAK | MFT_MENUBARBREAK)) || (width > 0 && x + w > width))) {
            x = 0;
            y += BAR_ROW_H;
            row = i;
        }
        if ((it->fType & MFT_RIGHTJUSTIFY) && justify < 0)
            justify = i;
        if (r)
            r[i] = (RECT){x, y, x + w, y + BAR_ROW_H};
        x += w;
    }
    __aw_gdi32_DeleteDC(dc);
    /* a right-justified item and those after it end at the right edge */
    if (r && justify >= 0 && x < width)
        for (int i = justify > row ? justify : row; i < m->n; i++) {
            r[i].left += width - x;
            r[i].right += width - x;
        }
    return y + BAR_ROW_H;
}

/* The items in screen coordinates (the bar sits right above the client area, inside the border).
 * Returns a malloc'd array of m->n rectangles or NULL; *origin gets the bar's top-left. */
static RECT *bar_rects(HWND hwnd, const aw_menu *m, POINT *origin)
{
    RECT wr;
    POINT p = {0, 0};
    if (!m || !m->n || !__aw_user32_GetWindowRect(hwnd, &wr) || !__aw_user32_ClientToScreen(hwnd, &p))
        return NULL;
    RECT *r = malloc((size_t)m->n * sizeof *r);
    if (!r)
        return NULL;
    int h = bar_layout(m, (wr.right - wr.left) - 2 * (p.x - wr.left), r);
    for (int i = 0; i < m->n; i++) {
        r[i].left += p.x;
        r[i].right += p.x;
        r[i].top += p.y - h;
        r[i].bottom += p.y - h;
    }
    if (origin) {
        origin->x = p.x;
        origin->y = p.y - h;
    }
    return r;
}

int aw_bar_item_at(HWND hwnd, HMENU menu, int x, int y)
{
    aw_menu *m = aw_menu_get(menu);
    RECT *r = bar_rects(hwnd, m, NULL);
    int found = -1;
    for (int i = 0; r && i < m->n && found < 0; i++)
        if (x >= r[i].left && x < r[i].right && y >= r[i].top && y < r[i].bottom)
            found = i;
    free(r);
    return found;
}

int aw_bar_item_rect(HWND hwnd, HMENU menu, int item, RECT *screen)
{
    aw_menu *m = aw_menu_get(menu);
    if (!m || item < 0 || item >= m->n)
        return 0;
    RECT *r = bar_rects(hwnd, m, NULL);
    if (!r)
        return 0;
    *screen = r[item];
    free(r);
    return 1;
}

void aw_bar_set_selected(HWND hwnd, int item)
{
    HWND old = g_sel_wnd;
    g_sel_wnd = item >= 0 ? hwnd : NULL;
    g_sel = item;
    g_hot_wnd = NULL;
    g_hot = -1;
    if (old && old != hwnd)
        aw_menubar_redraw(old);
    aw_menubar_redraw(hwnd);
}

/* ---------------------------------------------------------------- hooks of user32 */
int aw_menu_is_valid(HMENU menu) { return aw_menu_get(menu) != NULL; }

int aw_menubar_height(HWND hwnd, HMENU menu, int width)
{
    (void)hwnd;
    aw_menu *m = aw_menu_get(menu);
    if (!m || !m->n)
        return 0;
    RECT *r = malloc((size_t)m->n * sizeof *r);
    int h = r ? bar_layout(m, width, r) : BAR_ROW_H;
    free(r);
    return h;
}

/* The pointer is at (x, y), screen coordinates, over the bar of hwnd; hwnd NULL: over no bar */
void aw_menubar_hover(HWND hwnd, HMENU menu, int x, int y)
{
    int item = hwnd ? aw_bar_item_at(hwnd, menu, x, y) : -1;
    HWND now = item >= 0 ? hwnd : NULL;
    if (now == g_hot_wnd && item == g_hot)
        return;
    HWND old = g_hot_wnd;
    g_hot_wnd = now;
    g_hot = item;
    if (old && old != now)
        aw_menubar_redraw(old);
    if (now)
        aw_menubar_redraw(now);
}

static void bar_fill(HDC dc, const RECT *r, COLORREF c)
{
    HBRUSH br = __aw_gdi32_CreateSolidBrush(c);
    if (br) {
        __aw_user32_FillRect(dc, r, br);
        __aw_gdi32_DeleteObject(br);
    }
}

/* bar: the non-client area above the client area, in window coordinates (already filled) */
void aw_menubar_paint(HWND hwnd, HMENU menu, HDC dc, const RECT *bar)
{
    aw_menu *m = aw_menu_get(menu);
    POINT origin;
    RECT wr;
    RECT *r = bar_rects(hwnd, m, &origin);
    if (!r || !__aw_user32_GetWindowRect(hwnd, &wr)) {
        free(r);
        return;
    }
    (void)bar;
    HGDIOBJ old_font = __aw_gdi32_SelectObject(dc, __aw_gdi32_GetStockObject(17 /* DEFAULT_GUI_FONT */));
    __aw_gdi32_SetBkMode(dc, 1 /* TRANSPARENT */);
    for (int i = 0; i < m->n; i++) {
        const aw_mitem *it = &m->it[i];
        if (it->fType & MFT_SEPARATOR)
            continue;
        RECT c = {r[i].left - wr.left, r[i].top - wr.top, r[i].right - wr.left, r[i].bottom - wr.top};
        int grayed = (it->fState & MFS_GRAYED) != 0;
        COLORREF text = __aw_user32_GetSysColor(grayed ? 17 /* COLOR_GRAYTEXT */ : 7 /* COLOR_MENUTEXT */);
        if (hwnd == g_sel_wnd && i == g_sel) {
            bar_fill(dc, &c, grayed ? BAR_RGB(230, 230, 230) : BAR_RGB(0, 120, 215));
            if (!grayed)
                text = BAR_RGB(255, 255, 255);
        } else if (hwnd == g_hot_wnd && i == g_hot && !grayed) {
            bar_fill(dc, &c, BAR_RGB(204, 232, 255));
        }
        __aw_gdi32_SetTextColor(dc, text);
        if (it->text)
            __aw_user32_DrawTextW(dc, it->text, -1, &c, BAR_DT_CENTER | BAR_DT_VCENTER | BAR_DT_SINGLELINE);
    }
    __aw_gdi32_SelectObject(dc, old_font);
    free(r);
}

/* ---------------------------------------------------------------- user32 calls */
API(user32, BOOL, DrawMenuBar, (HWND hwnd))
{
    if (!__aw_user32_IsWindow(hwnd)) {
        aw_set_last_error(1400 /* ERROR_INVALID_WINDOW_HANDLE */);
        return FALSE;
    }
    /* SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED */
    __aw_user32_SetWindowPos(hwnd, NULL, 0, 0, 0, 0, 0x0001 | 0x0002 | 0x0004 | 0x0010 | 0x0020);
    aw_menubar_redraw(hwnd);
    return TRUE;
}

typedef struct {
    DWORD cbSize;
    RECT rcBar;
    HMENU hMenu;
    HWND hwndMenu;
    BOOL fBarFocused : 1, fFocused : 1;
} aw_menubarinfo;
_Static_assert(sizeof(aw_menubarinfo) == (sizeof(void *) == 8 ? 48 : 32), "MENUBARINFO layout");

/* idItem 0: the bar itself; n: item n, counted from 1. Only the menu bar (OBJID_MENU) is described. */
API(user32, BOOL, GetMenuBarInfo, (HWND hwnd, LONG object, LONG item, aw_menubarinfo *info))
{
    if (!info || info->cbSize != sizeof *info || object != -3 /* OBJID_MENU */) {
        aw_set_last_error(87 /* ERROR_INVALID_PARAMETER */);
        return FALSE;
    }
    HMENU menu = __aw_user32_IsWindow(hwnd) ? __aw_user32_GetMenu(hwnd) : NULL;
    aw_menu *m = aw_menu_get(menu);
    if (!m || item < 0 || item > m->n) {
        aw_set_last_error(87);
        return FALSE;
    }
    POINT origin;
    RECT *r = bar_rects(hwnd, m, &origin);
    RECT rc = {0, 0, 0, 0};
    if (r && item) {
        rc = r[item - 1];
    } else if (r) {
        RECT wr;
        __aw_user32_GetWindowRect(hwnd, &wr);
        rc.left = origin.x;
        rc.top = origin.y;
        rc.right = wr.right - (origin.x - wr.left);
        rc.bottom = r[m->n - 1].bottom;
    }
    free(r);
    info->rcBar = rc;
    info->hMenu = menu;
    info->hwndMenu = NULL;
    info->fBarFocused = hwnd == g_sel_wnd;
    info->fFocused = hwnd == g_sel_wnd && (item == 0 || item - 1 == g_sel);
    return TRUE;
}

/* an item of the window's menu bar, or of a popup that is on screen */
API(user32, BOOL, GetMenuItemRect, (HWND hwnd, HMENU menu, UINT item, RECT *rc))
{
    if (!rc || !aw_menu_get(menu)) {
        aw_set_last_error(87 /* ERROR_INVALID_PARAMETER */);
        return FALSE;
    }
    if (hwnd && __aw_user32_IsWindow(hwnd) && __aw_user32_GetMenu(hwnd) == menu)
        return aw_bar_item_rect(hwnd, menu, (int)item, rc) != 0;
    return aw_popup_item_rect(menu, item, rc) != 0;
}
