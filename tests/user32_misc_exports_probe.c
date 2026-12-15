/* user32 exports checked on both architectures: GetIconInfo, DrawStateA/W, DrawFrameControl,
 * CharUpper/CharLower, WinHelp, SetMenu, DefFrameProcA/W and ScrollWindow. The window checks need a
 * display. Prints "ok/FAIL <name>" and "done fails=N". */
#include <windows.h>
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(name, cond)                                                                          \
    do {                                                                                           \
        int ok_ = (cond);                                                                          \
        printf("%s %s\n", ok_ ? "ok" : "FAIL", name);                                             \
        fails += !ok_;                                                                             \
    } while (0)

static void lookup_checks(void)
{
    static const char *const want[] = {
        "GetIconInfo", "DrawStateA", "DrawStateW", "SetMenu", "WinHelpA", "WinHelpW", "DrawFrameControl",
        "DefFrameProcA", "DefFrameProcW", "CharUpperA", "CharUpperW", "CharLowerA", "CharLowerW",
        "CharUpperBuffA", "CharUpperBuffW", "CharLowerBuffA", "ScrollWindow",
    };
    HMODULE h = LoadLibraryA("user32.dll");
    for (size_t i = 0; i < sizeof want / sizeof want[0]; i++) {
        char name[64];
        snprintf(name, sizeof name, "GetProcAddress %s", want[i]);
        CHECK(name, h && GetProcAddress(h, want[i]) != NULL);
    }
}

static void char_checks(void)
{
    WCHAR w[] = L"MiXed 1 \x00e9";
    CHECK("CharUpperW string", CharUpperW(w) == w && !wcscmp(w, L"MIXED 1 \x00c9"));
    CHECK("CharLowerW string", CharLowerW(w) == w && !wcscmp(w, L"mixed 1 \x00e9"));
    CHECK("CharUpperW character", (ULONG_PTR)CharUpperW((LPWSTR)(ULONG_PTR)L'q') == L'Q');
    CHECK("CharLowerW character", (ULONG_PTR)CharLowerW((LPWSTR)(ULONG_PTR)0x00c9) == 0x00e9);
    char a[] = "MiXed";
    CHECK("CharUpperA string", CharUpperA(a) == a && !strcmp(a, "MIXED"));
    CHECK("CharLowerA string", CharLowerA(a) == a && !strcmp(a, "mixed"));
    CHECK("CharUpperA character", (ULONG_PTR)CharUpperA((LPSTR)(ULONG_PTR)'z') == 'Z');
    CHECK("CharUpperBuffA length", CharUpperBuffA(a, 2) == 2 && !strcmp(a, "MIxed"));
    CHECK("CharLowerBuffA length", CharLowerBuffA(a, 1) == 1 && !strcmp(a, "mIxed"));
    CHECK("CharUpperBuffW length", CharUpperBuffW(w, 3) == 3 && !wcscmp(w, L"MIXed 1 \x00e9"));
}

static void help_checks(void)
{
    SetLastError(0);
    CHECK("WinHelpW fails", !WinHelpW(NULL, L"none.hlp", HELP_CONTENTS, 0) && GetLastError() != 0);
    CHECK("WinHelpA fails", !WinHelpA(NULL, "none.hlp", HELP_CONTEXT, 1));
    CHECK("WinHelpW HELP_QUIT", WinHelpW(NULL, NULL, HELP_QUIT, 0));
}

/* ---- a 64x32 canvas */
#define CW 64
#define CH 32
static HDC canvas;

static void clear(void)
{
    RECT r = {0, 0, CW, CH};
    FillRect(canvas, &r, GetSysColorBrush(COLOR_BTNFACE));
}

static int count(COLORREF c)
{
    int n = 0;
    for (int y = 0; y < CH; y++)
        for (int x = 0; x < CW; x++)
            n += GetPixel(canvas, x, y) == c;
    return n;
}

static int changed(void) { return CW * CH - count(GetSysColor(COLOR_BTNFACE)); }

static BOOL CALLBACK complex_proc(HDC dc, LPARAM data, WPARAM wd, int cx, int cy)
{
    if (data != 11 || wd != 22 || cx != 8 || cy != 6)
        return FALSE;
    RECT r = {0, 0, cx, cy};
    HBRUSH b = CreateSolidBrush(RGB(0, 0, 0));
    FillRect(dc, &r, b);
    DeleteObject(b);
    return TRUE;
}

static HBITMAP make_bitmap(int w, int h, COLORREF c)
{
    HDC mem = CreateCompatibleDC(canvas);
    HBITMAP bmp = CreateCompatibleBitmap(canvas, w, h);
    HGDIOBJ old = SelectObject(mem, bmp);
    RECT r = {0, 0, w, h};
    HBRUSH b = CreateSolidBrush(c);
    FillRect(mem, &r, b);
    DeleteObject(b);
    SelectObject(mem, old);
    DeleteDC(mem);
    return bmp;
}

static COLORREF bitmap_pixel(HBITMAP bmp, int x, int y)
{
    HDC mem = CreateCompatibleDC(NULL);
    HGDIOBJ old = SelectObject(mem, bmp);
    COLORREF c = GetPixel(mem, x, y);
    SelectObject(mem, old);
    DeleteDC(mem);
    return c;
}

/* a 16x16 icon: opaque red left half, transparent right half */
static HICON make_icon(BOOL icon, int hx, int hy)
{
    HBITMAP color = make_bitmap(16, 16, RGB(200, 0, 0));
    HBITMAP mask = CreateBitmap(16, 16, 1, 1, NULL);
    HDC mem = CreateCompatibleDC(NULL);
    HGDIOBJ old = SelectObject(mem, mask);
    PatBlt(mem, 0, 0, 8, 16, BLACKNESS);
    PatBlt(mem, 8, 0, 8, 16, WHITENESS);
    SelectObject(mem, old);
    DeleteDC(mem);
    ICONINFO ii = {icon, hx, hy, mask, color};
    HICON h = CreateIconIndirect(&ii);
    DeleteObject(color);
    DeleteObject(mask);
    return h;
}

static void icon_checks(void)
{
    HICON h = make_icon(TRUE, 0, 0);
    ICONINFO ii;
    memset(&ii, 0, sizeof ii);
    BOOL ok = h && GetIconInfo(h, &ii);
    CHECK("GetIconInfo icon", ok && ii.fIcon && ii.xHotspot == 8 && ii.yHotspot == 8);
    BITMAP bc, bm;
    CHECK("GetIconInfo bitmap sizes", ok && GetObjectW(ii.hbmColor, sizeof bc, &bc) &&
          GetObjectW(ii.hbmMask, sizeof bm, &bm) && bc.bmWidth == 16 && bc.bmHeight == 16 &&
          bm.bmWidth == 16 && bm.bmHeight == 16);
    CHECK("GetIconInfo colour", ok && bitmap_pixel(ii.hbmColor, 2, 2) == RGB(200, 0, 0));
    CHECK("GetIconInfo mask", ok && bitmap_pixel(ii.hbmMask, 2, 2) == RGB(0, 0, 0) &&
          bitmap_pixel(ii.hbmMask, 12, 2) == RGB(255, 255, 255));
    HICON again = ok ? CreateIconIndirect(&ii) : NULL;
    clear();
    CHECK("GetIconInfo round trip", again && DrawIconEx(canvas, 0, 0, again, 16, 16, 0, NULL, DI_NORMAL) &&
          GetPixel(canvas, 2, 2) == RGB(200, 0, 0) && GetPixel(canvas, 12, 2) == GetSysColor(COLOR_BTNFACE));
    if (ok) {
        DeleteObject(ii.hbmColor);
        DeleteObject(ii.hbmMask);
    }
    HICON cur = make_icon(FALSE, 3, 5);
    ok = cur && GetIconInfo(cur, &ii);
    CHECK("GetIconInfo cursor hot spot", ok && !ii.fIcon && ii.xHotspot == 3 && ii.yHotspot == 5);
    if (ok) {
        DeleteObject(ii.hbmColor);
        DeleteObject(ii.hbmMask);
    }
    ok = GetIconInfo(LoadCursorW(NULL, (LPCWSTR)IDC_ARROW), &ii);
    CHECK("GetIconInfo system cursor", ok && !ii.fIcon && ii.hbmMask);
    if (ok) {
        DeleteObject(ii.hbmColor);
        DeleteObject(ii.hbmMask);
    }
    CHECK("GetIconInfo NULL", !GetIconInfo(NULL, &ii));
    DestroyIcon(h);
    DestroyIcon(again);
    DestroyIcon(cur);
}

static void state_checks(void)
{
    COLORREF shadow = GetSysColor(COLOR_BTNSHADOW), light = GetSysColor(COLOR_BTNHIGHLIGHT);
    SetTextColor(canvas, RGB(0, 0, 255));
    SetBkMode(canvas, TRANSPARENT);

    clear();
    CHECK("DrawStateW text", DrawStateW(canvas, NULL, NULL, (LPARAM)L"Wide", 0, 2, 2, 0, 0, DST_TEXT) &&
          changed() > 10);
    clear();
    CHECK("DrawStateW disabled text is embossed",
          DrawStateW(canvas, NULL, NULL, (LPARAM)L"Wide", 4, 2, 2, 0, 0, DST_TEXT | DSS_DISABLED) &&
          count(shadow) > 10 && count(light) > 5 && changed() == count(shadow) + count(light));
    HBRUSH red = CreateSolidBrush(RGB(255, 0, 0));
    clear();
    CHECK("DrawStateW mono uses the brush",
          DrawStateW(canvas, red, NULL, (LPARAM)L"Wide", 0, 2, 2, 0, 0, DST_TEXT | DSS_MONO) &&
          count(RGB(255, 0, 0)) > 10 && changed() == count(RGB(255, 0, 0)));
    clear();
    CHECK("DrawStateA text", DrawStateA(canvas, NULL, NULL, (LPARAM) "Ansi", 0, 2, 2, 0, 0, DST_TEXT) &&
          changed() > 10);

    clear();
    DrawStateW(canvas, NULL, NULL, (LPARAM)L"&Wide", 0, 2, 2, 0, 0, DST_PREFIXTEXT);
    int with = changed();
    clear();
    DrawStateW(canvas, NULL, NULL, (LPARAM)L"&Wide", 0, 2, 2, 0, 0, DST_PREFIXTEXT | DSS_HIDEPREFIX);
    int without = changed();
    clear();
    DrawStateW(canvas, NULL, NULL, (LPARAM)L"&Wide", 0, 2, 2, 0, 0, DST_PREFIXTEXT | DSS_PREFIXONLY);
    int only = changed();
    CHECK("DrawStateW prefix flags", with > without && without > 10 && only > 0 && only < without);

    clear();
    CHECK("DrawStateW complex",
          DrawStateW(canvas, NULL, complex_proc, 11, 22, 10, 12, 8, 6, DST_COMPLEX) && changed() == 48 &&
          GetPixel(canvas, 10, 12) == 0 && GetPixel(canvas, 17, 17) == 0);
    clear();
    CHECK("DrawStateW complex disabled",
          DrawStateW(canvas, NULL, complex_proc, 11, 22, 10, 12, 8, 6, DST_COMPLEX | DSS_DISABLED) &&
          GetPixel(canvas, 10, 12) == shadow && GetPixel(canvas, 18, 18) == light);

    HBITMAP bmp = make_bitmap(5, 4, RGB(0, 128, 0));
    clear();
    CHECK("DrawStateW bitmap", DrawStateW(canvas, NULL, NULL, (LPARAM)bmp, 0, 3, 3, 0, 0, DST_BITMAP) &&
          count(RGB(0, 128, 0)) == 20);
    DeleteObject(bmp);
    HICON icon = make_icon(TRUE, 0, 0);
    clear();
    CHECK("DrawStateW disabled icon",
          DrawStateW(canvas, NULL, NULL, (LPARAM)icon, 0, 0, 0, 0, 0, DST_ICON | DSS_DISABLED) &&
          GetPixel(canvas, 2, 2) == shadow && GetPixel(canvas, 12, 2) == GetSysColor(COLOR_BTNFACE));
    clear();
    CHECK("DrawStateW union dithers",
          DrawStateW(canvas, NULL, NULL, (LPARAM)icon, 0, 0, 0, 0, 0, DST_ICON | DSS_UNION) && changed() == 64);
    DestroyIcon(icon);
    DeleteObject(red);
}

static void frame_checks(void)
{
    COLORREF light = GetSysColor(COLOR_BTNHIGHLIGHT), dark = GetSysColor(COLOR_3DDKSHADOW);
    RECT r = {0, 0, 16, 16};
    clear();
    CHECK("DrawFrameControl push button", DrawFrameControl(canvas, &r, DFC_BUTTON, DFCS_BUTTONPUSH) &&
          GetPixel(canvas, 0, 0) == light && GetPixel(canvas, 15, 15) == dark && r.right == 16);
    clear();
    CHECK("DrawFrameControl pushed and adjusted",
          DrawFrameControl(canvas, &r, DFC_BUTTON, DFCS_BUTTONPUSH | DFCS_PUSHED | DFCS_ADJUSTRECT) &&
          GetPixel(canvas, 0, 0) == dark && r.left == 2 && r.top == 2 && r.right == 14 && r.bottom == 14);

    RECT q = {0, 0, 13, 13};
    clear();
    DrawFrameControl(canvas, &q, DFC_BUTTON, DFCS_BUTTONCHECK);
    int unchecked = count(RGB(0, 0, 0));
    clear();
    CHECK("DrawFrameControl check box", DrawFrameControl(canvas, &q, DFC_BUTTON, DFCS_BUTTONCHECK | DFCS_CHECKED) &&
          count(RGB(0, 0, 0)) > unchecked + 8);
    clear();
    DrawFrameControl(canvas, &q, DFC_BUTTON, DFCS_BUTTONRADIO);
    COLORREF empty = GetPixel(canvas, 6, 6);
    DrawFrameControl(canvas, &q, DFC_BUTTON, DFCS_BUTTONRADIO | DFCS_CHECKED);
    CHECK("DrawFrameControl radio button", empty == GetSysColor(COLOR_WINDOW) &&
          GetPixel(canvas, 6, 6) == GetSysColor(COLOR_WINDOWTEXT) &&
          GetPixel(canvas, 0, 0) == GetSysColor(COLOR_BTNFACE));

    r = (RECT){0, 0, 16, 16};
    clear();
    CHECK("DrawFrameControl scroll arrow", DrawFrameControl(canvas, &r, DFC_SCROLL, DFCS_SCROLLDOWN) &&
          GetPixel(canvas, 7, 7) == GetSysColor(COLOR_BTNTEXT) && GetPixel(canvas, 7, 3) != GetPixel(canvas, 7, 7));
    clear();
    CHECK("DrawFrameControl caption button", DrawFrameControl(canvas, &r, DFC_CAPTION, DFCS_CAPTIONCLOSE) &&
          count(GetSysColor(COLOR_BTNTEXT)) > 8);
    clear();
    CHECK("DrawFrameControl size grip", DrawFrameControl(canvas, &r, DFC_SCROLL, DFCS_SCROLLSIZEGRIP) &&
          count(GetSysColor(COLOR_BTNSHADOW)) > 10);
    clear();
    CHECK("DrawFrameControl menu check", DrawFrameControl(canvas, &q, DFC_MENU, DFCS_MENUCHECK) &&
          GetPixel(canvas, 0, 0) == RGB(255, 255, 255) && count(RGB(0, 0, 0)) > 8);
    CHECK("DrawFrameControl bad type", !DrawFrameControl(canvas, &q, 99, 0));
}

/* ---- windows */
static HWND frame, client;

static LRESULT CALLBACK frame_proc(HWND h, UINT m, WPARAM w, LPARAM l) { return DefFrameProcW(h, client, m, w, l); }

static void pump(void)
{
    MSG m;
    for (int i = 0; i < 20; i++) {
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE))
            DispatchMessageW(&m);
        Sleep(5);
    }
}

static HWND make_window(const WCHAR *cls, WNDPROC proc, DWORD style, HWND parent, int x, int y, int w, int h)
{
    WNDCLASSW wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = cls;
    RegisterClassW(&wc);
    return CreateWindowExW(0, cls, L"", style, x, y, w, h, parent, NULL, wc.hInstance, NULL);
}

static void menu_and_frame_checks(void)
{
    frame = make_window(L"probe_frame", frame_proc, WS_OVERLAPPEDWINDOW | WS_VISIBLE, NULL, 20, 20, 300, 220);
    CHECK("frame window", frame != NULL);
    client = make_window(L"probe_client", DefWindowProcW, WS_CHILD | WS_VISIBLE, frame, 5, 5, 20, 20);
    pump();

    HMENU menu = CreateMenu();
    AppendMenuW(menu, MF_STRING, 1, L"File");
    CHECK("SetMenu", SetMenu(frame, menu) && GetMenu(frame) == menu);
    CHECK("SetMenu NULL", SetMenu(frame, NULL) && GetMenu(frame) == NULL && IsMenu(menu));
    CHECK("SetMenu child window", !SetMenu(client, menu));
    CHECK("SetMenu bad menu", !SetMenu(frame, (HMENU)(ULONG_PTR)0x7777));
    CHECK("SetMenu bad window", !SetMenu(NULL, menu));
    DestroyMenu(menu);

    SetWindowPos(frame, NULL, 0, 0, 320, 240, SWP_NOMOVE | SWP_NOZORDER);
    pump();
    RECT fr, cr;
    GetClientRect(frame, &fr);
    GetClientRect(client, &cr);
    CHECK("DefFrameProcW sizes the client window", cr.right == fr.right && cr.bottom == fr.bottom);
    SetForegroundWindow(frame); /* only an active window takes the focus */
    pump();
    SetFocus(NULL); /* WM_SETFOCUS comes only when the focus changes */
    SetFocus(frame);
    CHECK("DefFrameProcW passes the focus on", GetFocus() == client);
    WCHAR text[16] = L"";
    DefFrameProcW(frame, NULL, WM_SETTEXT, 0, (LPARAM)L"title");
    GetWindowTextW(frame, text, 16);
    CHECK("DefFrameProcW without a client", !wcscmp(text, L"title"));
    DefFrameProcA(frame, NULL, WM_SETTEXT, 0, (LPARAM) "other");
    GetWindowTextW(frame, text, 16);
    CHECK("DefFrameProcA", !wcscmp(text, L"other"));
    DestroyWindow(frame);
    pump();
}

static void mark(HDC dc, int l, int t, COLORREF c)
{
    RECT r = {l, t, l + 10, t + 10};
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, &r, b);
    DeleteObject(b);
}

static void scroll_checks(void)
{
    HWND h = make_window(L"probe_scroll", DefWindowProcW, WS_POPUP | WS_VISIBLE, NULL, 10, 10, 200, 150);
    HWND kid = make_window(L"probe_kid", DefWindowProcW, WS_CHILD | WS_VISIBLE, h, 150, 40, 20, 20);
    pump();
    HDC dc = GetDC(h);
    RECT all = {0, 0, 200, 150}, u, kr;
    COLORREF white = GetSysColor(COLOR_WINDOW), red = RGB(255, 0, 0);

    mark(dc, 20, 20, red);
    ValidateRect(h, NULL);
    CHECK("ScrollWindow", ScrollWindow(h, 0, 30, NULL, NULL));
    CHECK("ScrollWindow moves the pixels", GetPixel(dc, 25, 55) == red);
    CHECK("ScrollWindow invalidates the uncovered strip",
          GetUpdateRect(h, &u, FALSE) && u.left == 0 && u.top == 0 && u.right == 200 && u.bottom >= 30);
    GetWindowRect(kid, &kr);
    MapWindowPoints(NULL, h, (POINT *)&kr, 2);
    CHECK("ScrollWindow moves the children", kr.left == 150 && kr.top == 70);

    pump();
    FillRect(dc, &all, (HBRUSH)(COLOR_WINDOW + 1));
    mark(dc, 20, 20, red);
    mark(dc, 100, 20, red);
    ValidateRect(h, NULL);
    RECT part = {0, 0, 60, 60};
    ScrollWindow(h, 15, 0, &part, NULL);
    CHECK("ScrollWindow of a rectangle", GetPixel(dc, 40, 25) == red && GetPixel(dc, 105, 25) == red &&
          GetPixel(dc, 115, 25) == white);
    CHECK("ScrollWindow update area of a rectangle",
          GetUpdateRect(h, &u, FALSE) && u.left == 0 && u.right == 15 && u.top == 0 && u.bottom == 60);
    GetWindowRect(kid, &kr);
    MapWindowPoints(NULL, h, (POINT *)&kr, 2);
    CHECK("ScrollWindow of a rectangle keeps the children", kr.top == 70);

    pump();
    FillRect(dc, &all, (HBRUSH)(COLOR_WINDOW + 1));
    mark(dc, 20, 20, red);
    ValidateRect(h, NULL);
    RECT clip = {0, 0, 200, 40};
    ScrollWindow(h, 0, 15, NULL, &clip);
    CHECK("ScrollWindow clip rectangle", GetPixel(dc, 25, 37) == red && GetPixel(dc, 25, 42) == white);
    CHECK("ScrollWindow bad window", !ScrollWindow((HWND)(ULONG_PTR)0x1234, 1, 1, NULL, NULL));
    ReleaseDC(h, dc);
    DestroyWindow(h);
    pump();
}

/* a window stays a window while it is being destroyed: its handlers use its id, properties and parent */
static int seen_destroy, seen_ncdestroy;
static LRESULT CALLBACK dying_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_DESTROY || m == WM_NCDESTROY) {
        int ok = IsWindow(h) && GetWindowLongPtrW(h, GWLP_ID) == 42 && GetPropW(h, L"tag") == (HANDLE)7 &&
                 GetParent(h) != NULL;
        if (m == WM_DESTROY) {
            seen_destroy = ok;
            DestroyWindow(h); /* again, from inside: must neither recurse nor hang */
        } else {
            seen_ncdestroy = ok;
            RemovePropW(h, L"tag");
        }
    }
    return DefWindowProcW(h, m, wp, lp);
}

static void parent_checks(void)
{
    HWND top = CreateWindowExW(0, L"STATIC", L"t", WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, NULL, NULL, NULL, NULL);
    HWND over = CreateWindowExW(0, L"STATIC", L"o", WS_CAPTION | WS_SYSMENU, 0, 0, 80, 60, top, NULL, NULL, NULL);
    HWND pop = CreateWindowExW(0, L"STATIC", L"p", WS_POPUP, 0, 0, 80, 60, top, NULL, NULL, NULL);
    HWND child = CreateWindowExW(0, L"STATIC", L"c", WS_CHILD, 0, 0, 10, 10, over, NULL, NULL, NULL);
    CHECK("GetParent of a child", GetParent(child) == over);
    CHECK("GetParent of an owned popup is the owner", GetParent(pop) == top);
    CHECK("GetParent of an owned overlapped window is NULL",
          !GetParent(over) && GetWindow(over, GW_OWNER) == top && (HWND)GetWindowLongPtrW(over, GWLP_HWNDPARENT) == top);
    DestroyWindow(top);
}

static void static_hit_checks(void)
{
    HWND top = CreateWindowExW(0, L"STATIC", L"t", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 200, 200, NULL, NULL, NULL,
                               NULL);
    HWND plain = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE, 0, 0, 100, 100, top, NULL, NULL, NULL);
    HWND notify = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_NOTIFY, 0, 100, 100, 50, top, NULL,
                                  NULL, NULL);
    CHECK("a static is transparent to the mouse", SendMessageW(plain, WM_NCHITTEST, 0, 0) == HTTRANSPARENT);
    CHECK("an SS_NOTIFY static takes the mouse", SendMessageW(notify, WM_NCHITTEST, 0, 0) != HTTRANSPARENT);
    DestroyWindow(top);
}

static void destroy_checks(void)
{
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = dying_proc;
    wc.lpszClassName = L"Dying";
    RegisterClassW(&wc);
    HWND top = CreateWindowExW(0, L"STATIC", L"t", WS_POPUP, 0, 0, 100, 100, NULL, NULL, NULL, NULL);
    HWND child = CreateWindowExW(0, L"Dying", L"c", WS_CHILD, 0, 0, 10, 10, top, (HMENU)(INT_PTR)42, NULL, NULL);
    SetPropW(child, L"tag", (HANDLE)7);
    DestroyWindow(top);
    CHECK("window usable in WM_DESTROY", seen_destroy);
    CHECK("window usable in WM_NCDESTROY", seen_ncdestroy);
    CHECK("gone after destruction", !IsWindow(child) && !IsWindow(top) && !GetWindowLongPtrW(child, GWLP_ID));
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    lookup_checks();
    char_checks();
    help_checks();
    destroy_checks();
    parent_checks();
    static_hit_checks();

    HDC screen = GetDC(NULL);
    canvas = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, CW, CH);
    SelectObject(canvas, bmp);
    ReleaseDC(NULL, screen);
    icon_checks();
    state_checks();
    frame_checks();
    menu_and_frame_checks();
    scroll_checks();
    printf("done fails=%d\n", fails);
    return fails != 0;
}
