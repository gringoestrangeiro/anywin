/* comctl32 status bar (msctls_statusbar32), CreateStatusWindowW/A and DrawStatusTextW: placement at
 * the bottom of the parent (at creation and when the parent's size changes), parts (SB_SETPARTS,
 * SB_GETPARTS, SB_GETRECT, SB_GETBORDERS), captions in A and W (SB_SETTEXT, SB_GETTEXT,
 * SB_GETTEXTLENGTH, WM_SETTEXT / WM_GETTEXT, SBT_* flags), owner draw (WM_DRAWITEM), simple mode
 * (SB_SIMPLE, SBN_SIMPLEMODECHANGE), icons, minimum height, background colour and click
 * notifications. Built for x86 and x64 (tests/comctl32_statusbar.sh). */
#include <windows.h>
#include <commctrl.h>
#include <stdio.h>
#include <string.h>

static int fails;
#define CHK(c, ...) do { if (c) printf("ok   "); else { printf("FAIL "); fails++; } printf(__VA_ARGS__); printf("\n"); } while (0)

static HWND sb;
static int n_draw, draw_ok, n_simple, n_click;
static DRAWITEMSTRUCT last_draw;
static DWORD_PTR click_part = 999;

static LRESULT CALLBACK parent_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_SIZE:
        if (sb)
            SendMessageW(sb, WM_SIZE, w, l);
        return 0;
    case WM_DRAWITEM: {
        DRAWITEMSTRUCT *d = (DRAWITEMSTRUCT *)l;
        if (d->hwndItem == sb) {
            n_draw++;
            last_draw = *d;
            if (d->hDC && d->rcItem.right > d->rcItem.left && w == 300)
                draw_ok++;
        }
        return TRUE;
    }
    case WM_NOTIFY: {
        NMHDR *n = (NMHDR *)l;
        if (n->hwndFrom == sb && n->code == SBN_SIMPLEMODECHANGE)
            n_simple++;
        if (n->hwndFrom == sb && n->code == NM_CLICK) {
            n_click++;
            click_part = ((NMMOUSE *)l)->dwItemSpec;
        }
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}

static void pump(void)
{
    MSG msg;
    while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

static RECT rect_in_parent(HWND child, HWND parent)
{
    RECT r;
    GetWindowRect(child, &r);
    MapWindowPoints(NULL, parent, (POINT *)&r, 2);
    return r;
}

int main(void)
{
    INITCOMMONCONTROLSEX icc = {sizeof icc, ICC_BAR_CLASSES};
    InitCommonControlsEx(&icc);
    WNDCLASSW wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = parent_proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"sbprobe";
    RegisterClassW(&wc);
    HWND main = CreateWindowW(L"sbprobe", L"Status probe", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, 500, 300, NULL,
                              NULL, wc.hInstance, NULL);
    CHK(main != NULL, "main window");

    sb = CreateStatusWindowW(WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, L"Ready", main, 300);
    CHK(sb != NULL && GetDlgCtrlID(sb) == 300, "CreateStatusWindowW");
    pump();
    RECT pr, r = rect_in_parent(sb, main);
    GetClientRect(main, &pr);
    int h = r.bottom - r.top;
    CHK(r.bottom == pr.bottom && r.left == 0 && r.right == pr.right, "placed across the bottom (%ld,%ld,%ld,%ld)", r.left, r.top, r.right, r.bottom);
    CHK(h >= 16 && h <= 40, "a text line high (%d)", h);

    WCHAR wb[128];
    CHK(GetWindowTextW(sb, wb, 128) == 5 && !lstrcmpW(wb, L"Ready"), "window text is part 0");
    LRESULT res = SendMessageW(sb, SB_GETTEXTW, 0, (LPARAM)wb);
    CHK(LOWORD(res) == 5 && HIWORD(res) == 0 && !lstrcmpW(wb, L"Ready"), "SB_GETTEXTW part 0");

    /* parts */
    int edges[3] = {100, 220, -1};
    CHK(SendMessageW(sb, SB_SETPARTS, 3, (LPARAM)edges), "SB_SETPARTS");
    int got[4] = {0, 0, 0, 0};
    CHK(SendMessageW(sb, SB_GETPARTS, 4, (LPARAM)got) == 3 && got[0] == 100 && got[1] == 220 && got[2] == -1, "SB_GETPARTS");
    CHK(SendMessageW(sb, SB_GETPARTS, 0, 0) == 3, "SB_GETPARTS count only");
    int borders[3] = {-1, -1, -1};
    CHK(SendMessageW(sb, SB_GETBORDERS, 0, (LPARAM)borders) && borders[0] == 0 && borders[1] == 2 && borders[2] == 2,
        "SB_GETBORDERS 0,2,2 (%d,%d,%d)", borders[0], borders[1], borders[2]);
    RECT p0, p1, p2;
    CHK(SendMessageW(sb, SB_GETRECT, 0, (LPARAM)&p0) && SendMessageW(sb, SB_GETRECT, 1, (LPARAM)&p1) &&
            SendMessageW(sb, SB_GETRECT, 2, (LPARAM)&p2), "SB_GETRECT");
    CHK(p0.left == 0 && p0.right == 100 && p1.left == 102 && p1.right == 220, "part rectangles (%ld-%ld, %ld-%ld)", p0.left, p0.right, p1.left, p1.right);
    CHK(p0.top == 2, "parts start below the 2-pixel border (%ld)", p0.top);
    CHK(p2.left == 222 && p2.right >= pr.right - 30, "last part runs to the edge (%ld-%ld)", p2.left, p2.right);
    CHK(!SendMessageW(sb, SB_GETRECT, 7, (LPARAM)&p2), "SB_GETRECT out of range");

    /* captions */
    CHK(SendMessageW(sb, SB_SETTEXTW, 1, (LPARAM)L"Two"), "SB_SETTEXTW part 1");
    res = SendMessageW(sb, SB_GETTEXTLENGTHW, 1, 0);
    CHK(LOWORD(res) == 3 && HIWORD(res) == 0, "SB_GETTEXTLENGTHW");
    CHK(SendMessageA(sb, SB_SETTEXTA, 2 | SBT_POPOUT, (LPARAM) "Three\tmid\tend"), "SB_SETTEXTA with SBT_POPOUT");
    char ab[64];
    res = SendMessageA(sb, SB_GETTEXTA, 2, (LPARAM)ab);
    CHK(LOWORD(res) == 13 && HIWORD(res) == SBT_POPOUT && !strcmp(ab, "Three\tmid\tend"), "SB_GETTEXTA returns length and flags");
    res = SendMessageA(sb, SB_GETTEXTLENGTHA, 2, 0);
    CHK(LOWORD(res) == 13 && HIWORD(res) == SBT_POPOUT, "SB_GETTEXTLENGTHA");
    CHK(!SendMessageW(sb, SB_SETTEXTW, 5, (LPARAM)L"x"), "SB_SETTEXT on a part that does not exist fails");
    SetWindowTextW(sb, L"Changed");
    SendMessageW(sb, SB_GETTEXTW, 0, (LPARAM)wb);
    CHK(!lstrcmpW(wb, L"Changed"), "WM_SETTEXT sets part 0");

    /* owner draw */
    n_draw = draw_ok = 0;
    CHK(SendMessageW(sb, SB_SETTEXTW, 1 | SBT_OWNERDRAW, (LPARAM)0x5A5A), "SB_SETTEXT SBT_OWNERDRAW");
    CHK(SendMessageW(sb, SB_GETTEXTW, 1, 0) == 0x5A5A, "SB_GETTEXT returns the owner-draw value");
    InvalidateRect(sb, NULL, TRUE);
    UpdateWindow(sb);
    CHK(n_draw >= 1 && draw_ok >= 1, "WM_DRAWITEM sent to the parent (%d)", n_draw);
    CHK(last_draw.itemID == 1 && last_draw.itemData == 0x5A5A && last_draw.CtlID == 300,
        "DRAWITEMSTRUCT: item 1, data, id (%u %lx %u)", last_draw.itemID, (unsigned long)last_draw.itemData, last_draw.CtlID);
    CHK(last_draw.rcItem.left >= p1.left && last_draw.rcItem.right <= p1.right, "drawn inside part 1");

    /* simple mode */
    n_simple = 0;
    SendMessageW(sb, SB_SIMPLE, TRUE, 0);
    CHK(SendMessageW(sb, SB_ISSIMPLE, 0, 0) && n_simple == 1, "SB_SIMPLE on, SBN_SIMPLEMODECHANGE");
    CHK(SendMessageW(sb, SB_SETTEXTW, SB_SIMPLEID, (LPARAM)L"Simple"), "simple text");
    RECT sr;
    CHK(SendMessageW(sb, SB_GETRECT, 0, (LPARAM)&sr) && sr.left == 0 && sr.right > 220, "simple mode: one wide part (%ld-%ld)", sr.left, sr.right);
    SendMessageW(sb, SB_SIMPLE, FALSE, 0);
    CHK(!SendMessageW(sb, SB_ISSIMPLE, 0, 0) && n_simple == 2, "SB_SIMPLE off");
    SendMessageW(sb, SB_GETTEXTW, 0, (LPARAM)wb);
    CHK(!lstrcmpW(wb, L"Changed"), "the parts kept their captions");

    /* icons, background */
    HICON ic = LoadIconW(NULL, (LPCWSTR)IDI_APPLICATION);
    CHK(SendMessageW(sb, SB_SETICON, 0, (LPARAM)ic), "SB_SETICON");
    CHK((HICON)SendMessageW(sb, SB_GETICON, 0, 0) == ic, "SB_GETICON");
    CHK(SendMessageW(sb, SB_SETBKCOLOR, 0, RGB(200, 220, 240)) == CLR_DEFAULT, "SB_SETBKCOLOR returns CLR_DEFAULT first");
    UpdateWindow(sb);

    /* minimum height and placement after the parent resizes */
    SendMessageW(sb, SB_SETMINHEIGHT, 40, 0);
    SendMessageW(sb, WM_SIZE, 0, 0);
    r = rect_in_parent(sb, main);
    CHK(r.bottom - r.top >= 40, "SB_SETMINHEIGHT + WM_SIZE (%ld)", r.bottom - r.top);
    SetWindowPos(main, NULL, 0, 0, 640, 360, SWP_NOMOVE | SWP_NOZORDER);
    pump();
    GetClientRect(main, &pr);
    r = rect_in_parent(sb, main);
    CHK(r.bottom == pr.bottom && r.right == pr.right, "follows the parent's new size (%ld,%ld vs %ld,%ld)", r.right, r.bottom, pr.right, pr.bottom);

    /* click */
    n_click = 0;
    SendMessageW(sb, SB_GETRECT, 1, (LPARAM)&p1);
    SendMessageW(sb, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(p1.left + 5, p1.top + 3));
    SendMessageW(sb, WM_LBUTTONUP, 0, MAKELPARAM(p1.left + 5, p1.top + 3));
    CHK(n_click == 1 && click_part == 1, "NM_CLICK names part 1 (%d, %ld)", n_click, (long)click_part);

    /* DrawStatusTextW on a memory DC */
    {
        HDC dc = GetDC(main);
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bm = CreateCompatibleBitmap(dc, 100, 30);
        SelectObject(mem, bm);
        RECT dr = {0, 0, 100, 30};
        FillRect(mem, &dr, (HBRUSH)GetStockObject(WHITE_BRUSH));
        DrawStatusTextW(mem, &dr, L"Text", 0);
        COLORREF edge = GetPixel(mem, 0, 10);
        CHK(edge != RGB(255, 255, 255), "DrawStatusTextW draws the sunken frame (%06lx)", (unsigned long)edge);
        DeleteDC(mem);
        DeleteObject(bm);
        ReleaseDC(main, dc);
    }

    DestroyWindow(sb);
    sb = NULL;

    /* CreateStatusWindowA */
    HWND sa = CreateStatusWindowA(WS_CHILD | WS_VISIBLE, "Ansi", main, 301);
    CHK(sa != NULL, "CreateStatusWindowA");
    char tb[32];
    GetWindowTextA(sa, tb, 32);
    CHK(!strcmp(tb, "Ansi"), "ANSI caption (%s)", tb);
    DestroyWindow(sa);

    DestroyWindow(main);
    printf("comctl32_statusbar: %d failures\n", fails);
    return fails != 0;
}
