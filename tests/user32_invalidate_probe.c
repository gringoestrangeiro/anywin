/* user32 update regions: propagation to children, no propagation from painting, default control colors */
#include <windows.h>
#include <stdio.h>

static int fails;
#define CHK(c, ...) do { int ok_ = (c); fails += !ok_; printf("%s ", ok_ ? "ok  " : "FAIL"); printf(__VA_ARGS__); printf("\n"); } while (0)

static int paints_parent, paints_child;
static HWND see_through; /* the window that invalidates its parent while painting */

static LRESULT CALLBACK parent_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_PAINT)
        paints_parent++;
    return DefWindowProcW(h, m, wp, lp);
}

static LRESULT CALLBACK child_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_PAINT) {
        paints_child++;
        if (h == see_through) { /* a see-through container: the parent redraws what is behind */
            RECT r;
            GetUpdateRect(h, &r, FALSE);
            MapWindowPoints(h, GetParent(h), (POINT *)&r, 2);
            InvalidateRect(GetParent(h), &r, TRUE);
        }
    }
    return DefWindowProcW(h, m, wp, lp);
}

/* dispatches messages until none are left; 0 when painting never settles */
static int pump(void)
{
    MSG m;
    for (int n = 0; n < 500; n++) {
        if (!PeekMessageW(&m, NULL, 0, 0, PM_REMOVE))
            return 1;
        DispatchMessageW(&m);
    }
    return 0;
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = parent_proc;
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"InvParent";
    RegisterClassW(&wc);
    wc.lpfnWndProc = child_proc;
    wc.lpszClassName = L"InvChild";
    RegisterClassW(&wc);

    for (int clip = 0; clip < 2; clip++) {
        HWND p = CreateWindowExW(0, L"InvParent", L"p", WS_POPUP | WS_VISIBLE | (clip ? WS_CLIPCHILDREN : 0), 10, 10, 300, 200,
                                 NULL, NULL, NULL, NULL);
        HWND c = CreateWindowExW(0, L"InvChild", L"c", WS_CHILD | WS_VISIBLE, 20, 30, 100, 80, p, NULL, NULL, NULL);
        HWND g = CreateWindowExW(0, L"InvChild", L"g", WS_CHILD | WS_VISIBLE, 5, 5, 40, 30, c, NULL, NULL, NULL);
        CHK(pump(), "clip=%d: initial painting settles", clip);

        RECT area = {0, 0, 50, 50}, r;
        InvalidateRect(p, &area, TRUE);
        BOOL cu = GetUpdateRect(c, &r, FALSE);
        if (clip) {
            CHK(!cu && !GetUpdateRect(g, NULL, FALSE), "WS_CLIPCHILDREN: invalidating the parent leaves the children");
        } else {
            CHK(cu && r.left == 0 && r.top == 0 && r.right == 30 && r.bottom == 20,
                "invalidating the parent invalidates the child where they overlap (%ld,%ld,%ld,%ld)", r.left, r.top, r.right, r.bottom);
            CHK(GetUpdateRect(g, NULL, FALSE), "and the grandchild");
        }
        paints_parent = paints_child = 0;
        pump();
        CHK(paints_parent == 1 && paints_child == (clip ? 0 : 2), "clip=%d: one paint each (parent %d, children %d)", clip,
            paints_parent, paints_child);

        InvalidateRect(p, NULL, TRUE);
        ValidateRect(c, NULL);
        ValidateRect(g, NULL);
        paints_parent = paints_child = 0;
        pump();
        CHK(paints_parent == 1 && paints_child == 0, "clip=%d: painting the parent does not invalidate the children (%d, %d)",
            clip, paints_parent, paints_child);

        ValidateRect(p, NULL);
        RedrawWindow(p, NULL, NULL, RDW_INVALIDATE | RDW_NOCHILDREN);
        CHK(!GetUpdateRect(c, NULL, FALSE), "clip=%d: RDW_NOCHILDREN", clip);
        pump();

        see_through = c;
        paints_parent = paints_child = 0;
        InvalidateRect(c, NULL, TRUE);
        CHK(pump() && paints_parent == 1 && paints_child <= 3,
            "clip=%d: a child invalidating its parent from WM_PAINT settles (parent %d, children %d)", clip, paints_parent,
            paints_child);
        see_through = NULL;
        DestroyWindow(p);
        pump();
    }

    HWND w = CreateWindowExW(0, L"InvParent", L"w", WS_POPUP, 0, 0, 50, 50, NULL, NULL, NULL, NULL);
    HDC dc = GetDC(w);
    static const struct { UINT msg; int color; const char *name; } d[] = {
        {WM_CTLCOLORSTATIC, COLOR_BTNFACE, "static"}, {WM_CTLCOLORBTN, COLOR_BTNFACE, "button"},
        {WM_CTLCOLORDLG, COLOR_BTNFACE, "dialog"},    {WM_CTLCOLOREDIT, COLOR_WINDOW, "edit"},
        {WM_CTLCOLORLISTBOX, COLOR_WINDOW, "list box"},
    };
    for (int i = 0; i < (int)(sizeof d / sizeof *d); i++) {
        SetBkColor(dc, RGB(1, 2, 3));
        HBRUSH br = (HBRUSH)DefWindowProcW(w, d[i].msg, (WPARAM)dc, (LPARAM)w);
        CHK(br == GetSysColorBrush(d[i].color) && GetBkColor(dc) == GetSysColor(d[i].color), "default %s colors", d[i].name);
    }
    ReleaseDC(w, dc);
    DestroyWindow(w);

    printf("done fails=%d\n", fails);
    return fails != 0;
}
