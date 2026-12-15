/* comctl32 toolbar (ToolbarWindow32) and CreateToolbarEx: buttons (TB_ADDBUTTONS, TB_INSERTBUTTON,
 * TB_DELETEBUTTON, TB_GETBUTTON, TB_BUTTONCOUNT, TB_COMMANDTOINDEX), strings (TB_ADDSTRING, pointer
 * captions, TB_GETBUTTONTEXT, TB_GETBUTTONINFO / TB_SETBUTTONINFO), states (enable, check,
 * check groups, hide, press, TB_SETSTATE / TB_GETSTATE), image lists, sizes and geometry
 * (TB_GETITEMRECT, TB_GETRECT, TB_GETBUTTONSIZE, TB_AUTOSIZE at the top of the parent and when the
 * parent's size changes, TB_HITTEST), mouse clicks (WM_COMMAND and NM_CLICK, check toggling,
 * disabled buttons, TBN_DROPDOWN on a dropdown arrow), hot items (TB_SETHOTITEM,
 * TBN_HOTITEMCHANGE), NM_CUSTOMDRAW and the drawn icon. Built for x86 and x64
 * (tests/comctl32_toolbar.sh). */
#include <windows.h>
#include <commctrl.h>
#include <stdio.h>
#include <string.h>

static int fails;
#define CHK(c, ...) do { if (c) printf("ok   "); else { printf("FAIL "); fails++; } printf(__VA_ARGS__); printf("\n"); } while (0)

static char events[512];
static int n_cmd, last_cmd, n_dropdown, last_dropdown, n_hot, hot_old, hot_new, n_cd_pre, n_cd_item;
static HWND last_cmd_from;
static DWORD_PTR click_spec = 12345;

static void ev(const char *s)
{
    if (strlen(events) + strlen(s) + 2 < sizeof events) {
        strcat(events, s);
        strcat(events, " ");
    }
}

static LRESULT CALLBACK parent_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_COMMAND: {
        char b[32];
        n_cmd++;
        last_cmd = LOWORD(w);
        last_cmd_from = (HWND)l;
        sprintf(b, "cmd%d", LOWORD(w));
        ev(b);
        return 0;
    }
    case WM_NOTIFY: {
        NMHDR *n = (NMHDR *)l;
        switch (n->code) {
        case NM_CLICK:
            click_spec = ((NMMOUSE *)l)->dwItemSpec;
            ev("click");
            return 0;
        case NM_RELEASEDCAPTURE:
            ev("released");
            return 0;
        case TBN_DROPDOWN:
            n_dropdown++;
            last_dropdown = ((NMTOOLBARW *)l)->iItem;
            ev("dropdown");
            return TBDDRET_DEFAULT;
        case TBN_HOTITEMCHANGE: {
            NMTBHOTITEM *hi = (NMTBHOTITEM *)l;
            n_hot++;
            hot_old = hi->idOld;
            hot_new = hi->idNew;
            return 0;
        }
        case NM_CUSTOMDRAW: {
            NMTBCUSTOMDRAW *cd = (NMTBCUSTOMDRAW *)l;
            if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) {
                n_cd_pre++;
                return CDRF_NOTIFYITEMDRAW;
            }
            if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
                n_cd_item++;
                return CDRF_DODEFAULT;
            }
            return CDRF_DODEFAULT;
        }
        }
        return 0;
    }
    case WM_SIZE: {
        HWND tb = GetDlgItem(h, 100);
        if (tb)
            SendMessageW(tb, TB_AUTOSIZE, 0, 0);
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

static HBITMAP solid_strip(int n, int w, int h, const COLORREF *cols)
{
    HDC dc = GetDC(NULL);
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP b = CreateCompatibleBitmap(dc, n * w, h);
    HGDIOBJ o = SelectObject(mem, b);
    for (int i = 0; i < n; i++) {
        RECT r = {i * w, 0, (i + 1) * w, h};
        HBRUSH br = CreateSolidBrush(cols[i]);
        FillRect(mem, &r, br);
        DeleteObject(br);
    }
    SelectObject(mem, o);
    DeleteDC(mem);
    ReleaseDC(NULL, dc);
    return b;
}

static void click(HWND tb, int x, int y)
{
    SendMessageW(tb, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
    SendMessageW(tb, WM_LBUTTONUP, 0, MAKELPARAM(x, y));
}

static void click_index(HWND tb, int i)
{
    RECT r;
    SendMessageW(tb, TB_GETITEMRECT, i, (LPARAM)&r);
    click(tb, (r.left + r.right) / 2, (r.top + r.bottom) / 2);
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
    wc.lpszClassName = L"tbprobe";
    RegisterClassW(&wc);
    HWND main = CreateWindowW(L"tbprobe", L"Toolbar probe", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, 500, 300,
                              NULL, NULL, wc.hInstance, NULL);
    CHK(main != NULL, "main window");

    HWND tb = CreateWindowExW(0, TOOLBARCLASSNAMEW, NULL, WS_CHILD | WS_VISIBLE | TBSTYLE_FLAT, 0, 0, 0, 0, main,
                              (HMENU)100, wc.hInstance, NULL);
    CHK(tb != NULL, "CreateWindowEx(ToolbarWindow32)");
    SendMessageW(tb, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
    SendMessageW(tb, TB_SETEXTENDEDSTYLE, 0, TBSTYLE_EX_DRAWDDARROWS);
    CHK(SendMessageW(tb, TB_GETEXTENDEDSTYLE, 0, 0) == TBSTYLE_EX_DRAWDDARROWS, "TB_SETEXTENDEDSTYLE");

    HIMAGELIST il = ImageList_Create(16, 16, ILC_COLOR32 | ILC_MASK, 4, 4);
    COLORREF cols[4] = {RGB(255, 0, 0), RGB(0, 0, 255), RGB(0, 160, 0), RGB(255, 255, 0)};
    HBITMAP strip = solid_strip(4, 16, 16, cols);
    CHK(ImageList_AddMasked(il, strip, RGB(255, 0, 255)) == 0, "image list with four images");
    CHK(SendMessageW(tb, TB_SETIMAGELIST, 0, (LPARAM)il) == 0, "TB_SETIMAGELIST returns the previous (none)");
    CHK((HIMAGELIST)SendMessageW(tb, TB_GETIMAGELIST, 0, 0) == il, "TB_GETIMAGELIST");

    LRESULT s0 = SendMessageW(tb, TB_ADDSTRINGW, 0, (LPARAM)L"New\0Open\0");
    CHK(s0 == 0, "TB_ADDSTRINGW returns the first index (%d)", (int)s0);
    CHK(SendMessageA(tb, TB_ADDSTRINGA, 0, (LPARAM) "Save\0") == 2, "TB_ADDSTRINGA appends");

    TBBUTTON b[8];
    memset(b, 0, sizeof b);
    b[0].iBitmap = 0; b[0].idCommand = 1001; b[0].fsState = TBSTATE_ENABLED; b[0].fsStyle = BTNS_BUTTON; b[0].iString = 0;
    b[1].iBitmap = 0; b[1].idCommand = 0; b[1].fsState = 0; b[1].fsStyle = BTNS_SEP; b[1].iString = -1;
    b[2].iBitmap = 1; b[2].idCommand = 1002; b[2].fsState = TBSTATE_ENABLED; b[2].fsStyle = BTNS_CHECK; b[2].iString = 1;
    b[3].iBitmap = 2; b[3].idCommand = 1003; b[3].fsState = TBSTATE_ENABLED; b[3].fsStyle = BTNS_CHECKGROUP; b[3].iString = -1;
    b[4].iBitmap = 3; b[4].idCommand = 1004; b[4].fsState = TBSTATE_ENABLED; b[4].fsStyle = BTNS_CHECKGROUP; b[4].iString = -1;
    b[5].iBitmap = 0; b[5].idCommand = 1005; b[5].fsState = TBSTATE_ENABLED; b[5].fsStyle = BTNS_DROPDOWN; b[5].iString = (INT_PTR)L"Menu";
    b[6].iBitmap = 1; b[6].idCommand = 1006; b[6].fsState = 0; b[6].fsStyle = BTNS_BUTTON; b[6].iString = 2;
    b[0].dwData = 0xABCD;
    CHK(SendMessageW(tb, TB_ADDBUTTONSW, 7, (LPARAM)b), "TB_ADDBUTTONSW");
    CHK(SendMessageW(tb, TB_BUTTONCOUNT, 0, 0) == 7, "TB_BUTTONCOUNT 7");
    SendMessageW(tb, TB_AUTOSIZE, 0, 0);
    pump();

    /* geometry */
    RECT wr, cr, pr;
    GetWindowRect(tb, &wr);
    MapWindowPoints(NULL, main, (POINT *)&wr, 2);
    GetClientRect(main, &pr);
    CHK(wr.top == 0 && wr.left == 0 && wr.right == pr.right, "TB_AUTOSIZE: across the top of the parent (%ld,%ld,%ld,%ld)", wr.left, wr.top, wr.right, wr.bottom);
    CHK(wr.bottom - wr.top >= 30 && wr.bottom - wr.top <= 70, "height fits the buttons with text (%ld)", wr.bottom - wr.top);
    LRESULT bs = SendMessageW(tb, TB_GETBUTTONSIZE, 0, 0);
    CHK(LOWORD(bs) >= 23 && HIWORD(bs) >= 16 + 6, "TB_GETBUTTONSIZE %dx%d", LOWORD(bs), HIWORD(bs));
    RECT r0, r1, r2;
    CHK(SendMessageW(tb, TB_GETITEMRECT, 0, (LPARAM)&r0), "TB_GETITEMRECT");
    SendMessageW(tb, TB_GETITEMRECT, 1, (LPARAM)&r1);
    SendMessageW(tb, TB_GETITEMRECT, 2, (LPARAM)&r2);
    CHK(r0.right - r0.left == LOWORD(bs) && r0.bottom - r0.top == HIWORD(bs), "button 0 has the button size");
    CHK(r1.left == r0.right && r1.right - r1.left >= 6 && r1.right - r1.left <= 10, "separator next, about 8 wide (%ld)", r1.right - r1.left);
    CHK(r2.left == r1.right, "check button after the separator");
    RECT rg;
    CHK(SendMessageW(tb, TB_GETRECT, 1002, (LPARAM)&rg) && EqualRect(&rg, &r2), "TB_GETRECT by command id");
    RECT r5;
    SendMessageW(tb, TB_GETITEMRECT, 5, (LPARAM)&r5);
    CHK(r5.right - r5.left > LOWORD(bs), "dropdown button is wider (arrow part) (%ld)", r5.right - r5.left);
    GetClientRect(tb, &cr);
    CHK(r0.bottom <= cr.bottom, "buttons inside the client area");
    POINT hp = {(r2.left + r2.right) / 2, (r2.top + r2.bottom) / 2};
    CHK(SendMessageW(tb, TB_HITTEST, 0, (LPARAM)&hp) == 2, "TB_HITTEST on button 2");
    hp.x = (r1.left + r1.right) / 2;
    CHK(SendMessageW(tb, TB_HITTEST, 0, (LPARAM)&hp) < 0, "TB_HITTEST on the separator is negative");

    /* parent resize: the toolbar follows (WM_SIZE forwarded as TB_AUTOSIZE) */
    SetWindowPos(main, NULL, 0, 0, 600, 320, SWP_NOMOVE | SWP_NOZORDER);
    pump();
    GetClientRect(main, &pr);
    GetWindowRect(tb, &wr);
    MapWindowPoints(NULL, main, (POINT *)&wr, 2);
    CHK(wr.right == pr.right && wr.top == 0, "after the parent grew the toolbar spans it (%ld vs %ld)", wr.right, pr.right);

    /* lookup and text */
    CHK(SendMessageW(tb, TB_COMMANDTOINDEX, 1004, 0) == 4, "TB_COMMANDTOINDEX");
    CHK(SendMessageW(tb, TB_COMMANDTOINDEX, 4242, 0) == -1, "TB_COMMANDTOINDEX unknown");
    TBBUTTON got;
    memset(&got, 0, sizeof got);
    CHK(SendMessageW(tb, TB_GETBUTTON, 0, (LPARAM)&got) && got.idCommand == 1001 && got.dwData == 0xABCD && got.iBitmap == 0,
        "TB_GETBUTTON");
    WCHAR wt[64];
    CHK(SendMessageW(tb, TB_GETBUTTONTEXTW, 1001, (LPARAM)wt) == 3 && !lstrcmpW(wt, L"New"), "TB_GETBUTTONTEXTW from the pool");
    CHK(SendMessageW(tb, TB_GETBUTTONTEXTW, 1005, (LPARAM)wt) == 4 && !lstrcmpW(wt, L"Menu"), "pointer caption copied");
    char at[64];
    CHK(SendMessageA(tb, TB_GETBUTTONTEXTA, 1006, (LPARAM)at) == 4 && !strcmp(at, "Save"), "TB_GETBUTTONTEXTA");
    CHK(SendMessageW(tb, TB_GETBUTTONTEXTW, 1001, 0) == 3, "TB_GETBUTTONTEXTW length only");

    TBBUTTONINFOW bi;
    memset(&bi, 0, sizeof bi);
    bi.cbSize = sizeof bi;
    bi.dwMask = TBIF_TEXT | TBIF_IMAGE | TBIF_STATE | TBIF_STYLE | TBIF_LPARAM | TBIF_COMMAND;
    bi.pszText = wt;
    bi.cchText = 64;
    CHK(SendMessageW(tb, TB_GETBUTTONINFOW, 1002, (LPARAM)&bi) == 2, "TB_GETBUTTONINFOW returns the index");
    /* as comctl32: TB_GETBUTTONINFO gives only a caption set by pointer, not one from the string pool */
    CHK(bi.idCommand == 1002 && bi.iImage == 1 && bi.fsStyle == BTNS_CHECK && wt[0] == 0, "TB_GETBUTTONINFOW fields (%d %d %d %d)", bi.idCommand, bi.iImage, bi.fsStyle, wt[0]);
    bi.dwMask = TBIF_TEXT | TBIF_LPARAM;
    bi.pszText = (LPWSTR)L"Opened";
    bi.lParam = 77;
    CHK(SendMessageW(tb, TB_SETBUTTONINFOW, 1002, (LPARAM)&bi), "TB_SETBUTTONINFOW");
    SendMessageW(tb, TB_GETBUTTONTEXTW, 1002, (LPARAM)wt);
    CHK(!lstrcmpW(wt, L"Opened"), "caption changed");
    bi.dwMask = TBIF_LPARAM | TBIF_BYINDEX;
    bi.lParam = 0;
    CHK(SendMessageW(tb, TB_GETBUTTONINFOW, 2, (LPARAM)&bi) == 2 && bi.lParam == 77, "TBIF_BYINDEX");

    /* states */
    CHK(SendMessageW(tb, TB_ISBUTTONENABLED, 1006, 0) == 0, "button 1006 starts disabled");
    CHK(SendMessageW(tb, TB_ENABLEBUTTON, 1006, TRUE) && SendMessageW(tb, TB_ISBUTTONENABLED, 1006, 0), "TB_ENABLEBUTTON");
    SendMessageW(tb, TB_ENABLEBUTTON, 1006, FALSE);
    CHK(SendMessageW(tb, TB_CHECKBUTTON, 1002, TRUE) && SendMessageW(tb, TB_ISBUTTONCHECKED, 1002, 0), "TB_CHECKBUTTON");
    SendMessageW(tb, TB_CHECKBUTTON, 1002, FALSE);
    CHK(!SendMessageW(tb, TB_ISBUTTONCHECKED, 1002, 0), "unchecked");
    SendMessageW(tb, TB_CHECKBUTTON, 1003, TRUE);
    SendMessageW(tb, TB_CHECKBUTTON, 1004, TRUE);
    CHK(!SendMessageW(tb, TB_ISBUTTONCHECKED, 1003, 0) && SendMessageW(tb, TB_ISBUTTONCHECKED, 1004, 0),
        "check group: checking one unchecks the other");
    SendMessageW(tb, TB_CHECKBUTTON, 1004, FALSE);
    CHK(SendMessageW(tb, TB_GETSTATE, 1001, 0) == TBSTATE_ENABLED, "TB_GETSTATE");
    CHK(SendMessageW(tb, TB_SETSTATE, 1001, TBSTATE_ENABLED | TBSTATE_PRESSED) && SendMessageW(tb, TB_ISBUTTONPRESSED, 1001, 0),
        "TB_SETSTATE / TB_ISBUTTONPRESSED");
    SendMessageW(tb, TB_SETSTATE, 1001, TBSTATE_ENABLED);
    CHK(SendMessageW(tb, TB_GETSTATE, 4242, 0) == -1, "TB_GETSTATE unknown id");

    /* clicks */
    events[0] = 0;
    n_cmd = 0;
    click_index(tb, 0);
    CHK(n_cmd == 1 && last_cmd == 1001 && last_cmd_from == tb, "click: WM_COMMAND id 1001 from the toolbar");
    CHK(strstr(events, "cmd1001 click") != NULL, "WM_COMMAND before NM_CLICK (%s)", events);
    CHK(click_spec == 1001, "NM_CLICK dwItemSpec is the command id (%ld)", (long)click_spec);
    click_index(tb, 2);
    CHK(SendMessageW(tb, TB_ISBUTTONCHECKED, 1002, 0) && last_cmd == 1002, "click checks a BTNS_CHECK button");
    click_index(tb, 2);
    CHK(!SendMessageW(tb, TB_ISBUTTONCHECKED, 1002, 0), "second click unchecks it");
    click_index(tb, 3);
    click_index(tb, 4);
    CHK(!SendMessageW(tb, TB_ISBUTTONCHECKED, 1003, 0) && SendMessageW(tb, TB_ISBUTTONCHECKED, 1004, 0), "click in a check group");
    click_index(tb, 4);
    CHK(SendMessageW(tb, TB_ISBUTTONCHECKED, 1004, 0), "clicking the checked group button keeps it checked");
    n_cmd = 0;
    click_index(tb, 6);
    CHK(n_cmd == 0, "a disabled button sends nothing");
    /* press on one button, release on another: no command */
    n_cmd = 0;
    SendMessageW(tb, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM((r0.left + r0.right) / 2, (r0.top + r0.bottom) / 2));
    CHK(SendMessageW(tb, TB_ISBUTTONPRESSED, 1001, 0), "pressed while the button is down");
    SendMessageW(tb, WM_LBUTTONUP, 0, MAKELPARAM((r2.left + r2.right) / 2, (r2.top + r2.bottom) / 2));
    CHK(n_cmd == 0 && !SendMessageW(tb, TB_ISBUTTONPRESSED, 1001, 0), "released elsewhere: no command, not pressed");
    /* dropdown arrow */
    n_cmd = 0;
    n_dropdown = 0;
    SendMessageW(tb, TB_GETITEMRECT, 5, (LPARAM)&r5);
    click(tb, r5.right - 3, (r5.top + r5.bottom) / 2);
    CHK(n_dropdown == 1 && last_dropdown == 1005, "TBN_DROPDOWN on the arrow (%d, %d)", n_dropdown, last_dropdown);
    CHK(n_cmd == 0, "no WM_COMMAND from the arrow");
    click(tb, r5.left + 4, (r5.top + r5.bottom) / 2);
    CHK(n_cmd == 1 && last_cmd == 1005, "the button part sends WM_COMMAND");

    /* hot item */
    SendMessageW(tb, TB_SETHOTITEM, -1, 0);
    n_hot = 0;
    LRESULT prevhot = SendMessageW(tb, TB_SETHOTITEM, 2, 0);
    CHK(prevhot == -1, "TB_SETHOTITEM returns the previous (%d)", (int)prevhot);
    CHK(SendMessageW(tb, TB_GETHOTITEM, 0, 0) == 2, "TB_GETHOTITEM");
    CHK(n_hot == 1 && hot_new == 1002, "TBN_HOTITEMCHANGE (%d, new %d)", n_hot, hot_new);
    SendMessageW(tb, TB_SETHOTITEM, -1, 0);
    CHK(SendMessageW(tb, TB_GETHOTITEM, 0, 0) == -1 && hot_old == 1002, "hot item cleared");

    /* hide, insert, delete */
    SendMessageW(tb, TB_GETITEMRECT, 2, (LPARAM)&r2);
    CHK(SendMessageW(tb, TB_HIDEBUTTON, 1003, TRUE) && SendMessageW(tb, TB_ISBUTTONHIDDEN, 1003, 0), "TB_HIDEBUTTON");
    RECT r4;
    SendMessageW(tb, TB_GETITEMRECT, 4, (LPARAM)&r4);
    CHK(r4.left == r2.right, "the next button moved into the hidden one's place");
    SendMessageW(tb, TB_HIDEBUTTON, 1003, FALSE);
    TBBUTTON ins;
    memset(&ins, 0, sizeof ins);
    ins.iBitmap = 2;
    ins.idCommand = 1010;
    ins.fsState = TBSTATE_ENABLED;
    ins.iString = -1;
    CHK(SendMessageW(tb, TB_INSERTBUTTONW, 1, (LPARAM)&ins) && SendMessageW(tb, TB_COMMANDTOINDEX, 1010, 0) == 1, "TB_INSERTBUTTONW");
    CHK(SendMessageW(tb, TB_BUTTONCOUNT, 0, 0) == 8, "eight buttons");
    CHK(SendMessageW(tb, TB_DELETEBUTTON, 1, 0) && SendMessageW(tb, TB_COMMANDTOINDEX, 1010, 0) == -1, "TB_DELETEBUTTON");
    CHK(SendMessageW(tb, TB_CHANGEBITMAP, 1001, 3) && SendMessageW(tb, TB_GETBITMAP, 1001, 0) == 3, "TB_CHANGEBITMAP / TB_GETBITMAP");
    SendMessageW(tb, TB_CHANGEBITMAP, 1001, 0);

    /* drawing: custom draw notifications and the icon of button 0 */
    n_cd_pre = n_cd_item = 0;
    InvalidateRect(tb, NULL, TRUE);
    UpdateWindow(tb);
    CHK(n_cd_pre >= 1 && n_cd_item >= 6, "NM_CUSTOMDRAW prepaint and item prepaint (%d, %d)", n_cd_pre, n_cd_item);
    {
        HDC dc = GetDC(tb);
        SendMessageW(tb, TB_GETITEMRECT, 0, (LPARAM)&r0);
        int cx = (r0.left + r0.right) / 2;
        COLORREF c = GetPixel(dc, cx, r0.top + 3 + 8);
        CHK(c == RGB(255, 0, 0), "button 0 shows its red image (%06lx)", (unsigned long)c);
        ReleaseDC(tb, dc);
    }

    /* TB_SETBUTTONSIZE / TB_SETBITMAPSIZE / TB_SETPARENT */
    CHK(SendMessageW(tb, TB_SETBUTTONSIZE, 0, MAKELPARAM(60, 50)), "TB_SETBUTTONSIZE");
    bs = SendMessageW(tb, TB_GETBUTTONSIZE, 0, 0);
    CHK(LOWORD(bs) == 60 && HIWORD(bs) == 50, "button size now %dx%d", LOWORD(bs), HIWORD(bs));
    SendMessageW(tb, TB_AUTOSIZE, 0, 0);
    GetWindowRect(tb, &wr);
    CHK(wr.bottom - wr.top >= 50, "TB_AUTOSIZE follows the button height (%ld)", wr.bottom - wr.top);
    CHK((HWND)SendMessageW(tb, TB_SETPARENT, (WPARAM)main, 0) == main, "TB_SETPARENT returns the previous");

    /* a TB_SETBUTTONWIDTH minimum does not stretch buttons that size themselves to their content */
    {
        HWND tb3 = CreateWindowExW(0, TOOLBARCLASSNAMEW, NULL, WS_CHILD | WS_VISIBLE | CCS_NOPARENTALIGN | CCS_NORESIZE, 0, 200,
                                   600, 40, main, (HMENU)103, NULL, NULL);
        SendMessageW(tb3, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
        TBBUTTON ab[2];
        memset(ab, 0, sizeof ab);
        for (int i = 0; i < 2; i++) {
            ab[i].idCommand = 3000 + i;
            ab[i].fsState = TBSTATE_ENABLED;
            ab[i].fsStyle = BTNS_AUTOSIZE;
            ab[i].iString = (INT_PTR)L"ab";
        }
        SendMessageW(tb3, TB_ADDBUTTONSW, 2, (LPARAM)ab);
        SendMessageW(tb3, TB_SETBUTTONWIDTH, 0, MAKELPARAM(500, 0));
        RECT a0, a1;
        SendMessageW(tb3, TB_GETITEMRECT, 0, (LPARAM)&a0);
        SendMessageW(tb3, TB_GETITEMRECT, 1, (LPARAM)&a1);
        CHK(a0.right - a0.left < 100 && a1.left == a0.right && a1.right < 200, "autosize buttons ignore the minimum width (%ld..%ld, %ld..%ld)",
            a0.left, a0.right, a1.left, a1.right);
        DestroyWindow(tb3);
    }

    /* CreateToolbarEx */
    TBBUTTON eb[3];
    memset(eb, 0, sizeof eb);
    for (int i = 0; i < 3; i++) {
        eb[i].iBitmap = i;
        eb[i].idCommand = 2000 + i;
        eb[i].fsState = TBSTATE_ENABLED;
        eb[i].iString = -1;
    }
    HBITMAP bmp3 = solid_strip(3, 16, 16, cols);
    HWND tb2 = CreateToolbarEx(main, WS_CHILD | WS_VISIBLE | CCS_NOPARENTALIGN | CCS_NORESIZE, 101, 3, NULL, (UINT_PTR)bmp3,
                               eb, 3, 0, 0, 16, 16, sizeof(TBBUTTON));
    CHK(tb2 != NULL && GetDlgCtrlID(tb2) == 101, "CreateToolbarEx");
    {
        HWND tbn = CreateToolbarEx(main, WS_CHILD | CCS_NOPARENTALIGN | CCS_NORESIZE, 0xffffd8f0u, 0, NULL, 0, NULL, 0, 0, 0,
                                   16, 16, sizeof(TBBUTTON));
        CHK(GetWindowLongPtrW(tbn, GWLP_ID) == (LONG_PTR)-10000, "CreateToolbarEx sign-extends the id (%llx)",
            (unsigned long long)GetWindowLongPtrW(tbn, GWLP_ID));
        DestroyWindow(tbn);
    }
    CHK(SendMessageW(tb2, TB_BUTTONCOUNT, 0, 0) == 3, "CreateToolbarEx adds the buttons");
    HIMAGELIST il2 = (HIMAGELIST)SendMessageW(tb2, TB_GETIMAGELIST, 0, 0);
    CHK(il2 && ImageList_GetImageCount(il2) == 3, "TB_ADDBITMAP made an image list of three (%d)", il2 ? ImageList_GetImageCount(il2) : -1);
    n_cmd = 0;
    click_index(tb2, 1);
    CHK(n_cmd == 1 && last_cmd == 2001 && last_cmd_from == tb2, "CreateToolbarEx button click");
    TBADDBITMAP ab = {NULL, (UINT_PTR)bmp3};
    LRESULT abr = SendMessageW(tb2, TB_ADDBITMAP, 3, (LPARAM)&ab);
    CHK(abr == 0, "TB_ADDBITMAP of a bitmap added before returns its index (%d)", (int)abr);
    HBITMAP bmp2 = solid_strip(2, 16, 16, cols);
    ab.nID = (UINT_PTR)bmp2;
    abr = SendMessageW(tb2, TB_ADDBITMAP, 2, (LPARAM)&ab);
    CHK(abr == 3 && ImageList_GetImageCount(il2) == 5, "TB_ADDBITMAP returns the first new index (%d)", (int)abr);
    DeleteObject(bmp2);

    DestroyWindow(tb2);
    DestroyWindow(tb);
    ImageList_Destroy(il);
    DeleteObject(strip);
    DeleteObject(bmp3);
    DestroyWindow(main);
    printf("comctl32_toolbar: %d failures\n", fails);
    return fails != 0;
}
