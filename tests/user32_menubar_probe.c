/* Window menu bars. Without arguments: the geometry checks (client area, SetMenu, DrawMenuBar,
 * AdjustWindowRectEx, SM_CYMENU, GetMenuBarInfo, GetMenuItemRect, wrapping, class menus), printed as
 * "ok/FAIL <name>" and "done fails=N". With "run": a window with a menu bar that prints the item
 * rectangles, then every menu message and command, for tests/user32_menubar.sh to drive. */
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

static HMENU bar, file_menu, edit_menu, recent_menu, help_menu;
static int logging, sizes, last_cy;

static const char *menu_name(HMENU m)
{
    return m == bar ? "bar" : m == file_menu ? "file" : m == edit_menu ? "edit" : m == recent_menu ? "recent" :
           m == help_menu ? "help" : m ? "other" : "none";
}

static LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_SIZE) {
        sizes++;
        last_cy = HIWORD(lp);
    }
    if (logging) {
        switch (msg) {
        case WM_ENTERMENULOOP: printf("enter %d\n", (int)wp); break;
        case WM_EXITMENULOOP: printf("exit %d\n", (int)wp); break;
        case WM_INITMENU: printf("initmenu %s\n", menu_name((HMENU)wp)); break;
        case WM_INITMENUPOPUP:
            printf("initpopup %s %d\n", menu_name((HMENU)wp), LOWORD(lp));
            if ((HMENU)wp == recent_menu && !GetMenuItemCount(recent_menu))
                AppendMenuA(recent_menu, MF_STRING, 201, "recent one");
            break;
        case WM_UNINITMENUPOPUP: printf("uninit %s\n", menu_name((HMENU)wp)); break;
        case WM_MENUSELECT:
            if (HIWORD(wp) == 0xFFFF && !lp)
                printf("select closed\n");
            else
                printf("select %s %u%s\n", menu_name((HMENU)lp), LOWORD(wp),
                       (HIWORD(wp) & MF_POPUP) ? " popup" : "");
            break;
        case WM_COMMAND: printf("command %u\n", LOWORD(wp)); return 0;
        case WM_CHAR:
            printf("char %c\n", (char)wp);
            if (wp == 'q')
                DestroyWindow(h);
            return 0;
        case WM_LBUTTONDOWN: printf("click %d %d\n", (short)LOWORD(lp), (short)HIWORD(lp)); return 0;
        }
    }
    if (msg == WM_DESTROY)
        PostQuitMessage(0);
    return DefWindowProcA(h, msg, wp, lp);
}

static void make_menus(void)
{
    bar = CreateMenu();
    file_menu = CreatePopupMenu();
    edit_menu = CreatePopupMenu();
    recent_menu = CreatePopupMenu();
    help_menu = CreatePopupMenu();
    AppendMenuA(file_menu, MF_STRING, 101, "&New\tCtrl+N");
    AppendMenuA(file_menu, MF_STRING, 102, "&Open");
    AppendMenuA(file_menu, MF_STRING | MF_GRAYED, 103, "&Save");
    AppendMenuA(file_menu, MF_STRING | MF_CHECKED, 104, "&Wrap");
    AppendMenuA(file_menu, MF_POPUP, (UINT_PTR)recent_menu, "&Recent");
    AppendMenuA(edit_menu, MF_STRING, 301, "&Copy");
    AppendMenuA(edit_menu, MF_STRING, 302, "&Paste");
    AppendMenuA(help_menu, MF_STRING, 501, "&About");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)file_menu, "&File");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)edit_menu, "&Edit");
    AppendMenuA(bar, MF_STRING, 400, "&Run");
    AppendMenuA(bar, MF_STRING | MF_GRAYED, 401, "&Disabled");
    AppendMenuA(bar, MF_POPUP | MF_HELP, (UINT_PTR)help_menu, "&?Help");
}

static void pump(void)
{
    MSG m;
    for (int i = 0; i < 20; i++) {
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
            DispatchMessageA(&m);
        Sleep(5);
    }
}

static HWND make_window(const char *cls, const char *menu_res, HMENU menu)
{
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    wc.lpszClassName = cls;
    wc.lpszMenuName = menu_res;
    RegisterClassA(&wc);
    return CreateWindowExA(0, cls, "menubar", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 50, 50, 400, 300, NULL, menu,
                           wc.hInstance, NULL);
}

static int client_h(HWND h)
{
    RECT r;
    GetClientRect(h, &r);
    return r.bottom;
}

static int client_y(HWND h)
{
    POINT p = {0, 0};
    ClientToScreen(h, &p);
    return p.y;
}

static void geometry_checks(void)
{
    int cym = GetSystemMetrics(SM_CYMENU);
    HWND h = make_window("menubar_geometry", NULL, bar);
    pump();
    CHECK("SM_CYMENU", cym == 20);
    CHECK("CreateWindowEx menu shrinks the client area", client_h(h) == 300 - cym && client_y(h) == 50 + cym);
    CHECK("WM_SIZE reports the client area", last_cy == 300 - cym);
    RECT a = {0, 0, 200, 100}, b = a;
    AdjustWindowRectEx(&a, WS_OVERLAPPEDWINDOW, TRUE, 0);
    AdjustWindowRectEx(&b, WS_OVERLAPPEDWINDOW, FALSE, 0);
    CHECK("AdjustWindowRectEx menu", (a.bottom - a.top) - (b.bottom - b.top) == cym && a.top == b.top - cym);
    RECT c = {0, 0, 200, 100};
    AdjustWindowRect(&c, WS_OVERLAPPEDWINDOW, TRUE);
    CHECK("AdjustWindowRect menu", EqualRect(&a, &c));

    int before = sizes;
    CHECK("SetMenu(NULL) gives the area back", SetMenu(h, NULL) && client_h(h) == 300 && client_y(h) == 50);
    CHECK("SetMenu sends WM_SIZE", sizes > before && last_cy == 300);
    CHECK("SetMenu takes the area again", SetMenu(h, bar) && client_h(h) == 300 - cym);

    MENUBARINFO mi;
    memset(&mi, 0, sizeof mi);
    mi.cbSize = sizeof mi;
    CHECK("GetMenuBarInfo bar", GetMenuBarInfo(h, OBJID_MENU, 0, &mi) && mi.hMenu == bar && mi.rcBar.left == 50 &&
          mi.rcBar.top == 50 && mi.rcBar.right == 450 && mi.rcBar.bottom == 50 + cym);
    RECT first, second, help;
    CHECK("GetMenuItemRect", GetMenuItemRect(h, bar, 0, &first) && GetMenuItemRect(h, bar, 1, &second) &&
          first.left == 50 && first.top == 50 && first.bottom == 50 + cym && first.right > first.left &&
          second.left == first.right);
    CHECK("right-justified item", GetMenuItemRect(h, bar, 4, &help) && help.right == 450 && help.top == 50);
    memset(&mi, 0, sizeof mi);
    mi.cbSize = sizeof mi;
    CHECK("GetMenuBarInfo item", GetMenuBarInfo(h, OBJID_MENU, 2, &mi) && EqualRect(&mi.rcBar, &second));
    CHECK("GetMenuItemRect bad item", !GetMenuItemRect(h, bar, 99, &first));

    pump();
    HDC dc = GetWindowDC(h);
    int dark = 0;
    for (int y = 2; y < cym - 2; y++)
        for (int x = 0; x < first.right - first.left; x++)
            dark += GetRValue(GetPixel(dc, x, y)) < 128;
    CHECK("the bar is painted", GetPixel(dc, 200, 3) == GetSysColor(COLOR_MENU) && dark > 8);
    ReleaseDC(h, dc);

    SetWindowPos(h, NULL, 0, 0, 90, 300, SWP_NOMOVE | SWP_NOZORDER);
    pump();
    int rows = (300 - client_h(h)) / cym;
    CHECK("a narrow window wraps the bar", rows >= 2 && (300 - client_h(h)) % cym == 0 && last_cy == client_h(h));
    SetWindowPos(h, NULL, 0, 0, 400, 300, SWP_NOMOVE | SWP_NOZORDER);
    CHECK("and unwraps it", client_h(h) == 300 - cym);

    HMENU empty = CreateMenu();
    SetMenu(h, empty);
    CHECK("an empty menu has no bar", client_h(h) == 300);
    AppendMenuA(empty, MF_STRING, 1, "now");
    CHECK("DrawMenuBar shows added items", DrawMenuBar(h) && client_h(h) == 300 - cym);
    CHECK("DestroyMenu detaches", DestroyMenu(empty) && GetMenu(h) == NULL && DrawMenuBar(h) && client_h(h) == 300);
    CHECK("DrawMenuBar bad window", !DrawMenuBar(NULL));
    DestroyWindow(h);

    HWND k = make_window("menubar_class", "CLASSMENU", NULL);
    HMENU cm = GetMenu(k);
    CHECK("class menu", cm && GetMenuItemCount(cm) == 2 && client_h(k) == 300 - cym);
    CHECK("DestroyWindow destroys the menu", DestroyWindow(k) && !IsMenu(cm));
    pump();
}

/* MF_OWNERDRAW popup items: the owner is asked for their size and draws them */
static int od_measured, od_drawn, od_height;
static HMENU od_menu;

static LRESULT CALLBACK od_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_MEASUREITEM) {
        MEASUREITEMSTRUCT *m = (MEASUREITEMSTRUCT *)lp;
        if (m->CtlType == ODT_MENU && m->itemID == 301 && m->itemData == 0x1234) {
            od_measured++;
            m->itemWidth = 200;
            m->itemHeight = 41;
        }
        return TRUE;
    }
    if (msg == WM_DRAWITEM) {
        DRAWITEMSTRUCT *d = (DRAWITEMSTRUCT *)lp;
        if (d->CtlType == ODT_MENU && d->itemID == 301 && d->itemData == 0x1234 && d->hwndItem == (HWND)od_menu &&
            d->rcItem.bottom - d->rcItem.top == 41 && d->rcItem.right - d->rcItem.left >= 200 && d->hDC)
            od_drawn++;
        return TRUE;
    }
    if (msg == WM_TIMER) {
        RECT r;
        if (GetMenuItemRect(NULL, od_menu, 0, &r))
            od_height = r.bottom - r.top;
        KillTimer(h, 1);
        EndMenu();
        return 0;
    }
    return DefWindowProcA(h, msg, wp, lp);
}

static void owner_draw_checks(void)
{
    WNDCLASSA wc = {0};
    wc.lpfnWndProc = od_proc;
    wc.lpszClassName = "menubar_od";
    RegisterClassA(&wc);
    HWND h = CreateWindowA("menubar_od", "od", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 300, 200, NULL, NULL, NULL, NULL);
    pump();
    od_menu = CreatePopupMenu();
    AppendMenuA(od_menu, MF_OWNERDRAW, 301, (const char *)0x1234);
    SetTimer(h, 1, 300, NULL);
    TrackPopupMenu(od_menu, TPM_RETURNCMD, 20, 20, 0, h, NULL);
    CHECK("owner-draw item measured by the owner", od_measured > 0 && od_height == 41);
    CHECK("owner-draw item drawn by the owner", od_drawn > 0);
    /* an owner-draw popup item: lpNewItem is its data, as for a command item */
    HMENU sub = CreatePopupMenu(), parent = CreatePopupMenu();
    AppendMenuA(parent, MF_POPUP | MF_OWNERDRAW, (UINT_PTR)sub, (const char *)0x1234);
    MENUITEMINFOA mi;
    memset(&mi, 0, sizeof mi);
    mi.cbSize = sizeof mi;
    mi.fMask = MIIM_FTYPE | MIIM_DATA | MIIM_SUBMENU;
    CHECK("owner-draw popup keeps its type, data and submenu",
          GetMenuItemInfoA(parent, 0, TRUE, &mi) && (mi.fType & MFT_OWNERDRAW) && mi.dwItemData == 0x1234 &&
              mi.hSubMenu == sub);
    DestroyMenu(parent);
    DestroyMenu(od_menu);
    DestroyWindow(h);
    pump();
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    make_menus();
    if (argc < 2) {
        geometry_checks();
        owner_draw_checks();
        printf("done fails=%d\n", fails);
        return fails != 0;
    }
    HWND h = make_window("menubar_run", NULL, bar);
    SetForegroundWindow(h);
    pump();
    for (int i = 0; i < GetMenuItemCount(bar); i++) {
        RECT r;
        GetMenuItemRect(h, bar, i, &r);
        printf("item %d %ld %ld %ld %ld\n", i, r.left, r.top, r.right, r.bottom);
    }
    logging = 1;
    printf("ready\n");
    MSG m;
    while (GetMessageA(&m, NULL, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    printf("bye\n");
    return 0;
}
