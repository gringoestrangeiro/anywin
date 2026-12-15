/* A configure from outside (the window manager / xdotool) is delivered through the message
 * queue with DispatchMessage, not by calling the window procedure synchronously while the program
 * is inside PeekMessage. The queued WM_WINDOWPOSCHANGED keeps a valid WINDOWPOS payload.
 * Built and run by tests/user32_configure.sh; prints "user32_configure: N failures". */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

static int fails;
#define CHK(c, ...) do { if (c) printf("ok   "); else { printf("FAIL "); fails++; } printf(__VA_ARGS__); printf("\n"); } while (0)

static volatile int in_peek;
static int sync_calls, poschanged, pospayload_ok, moved, sized;

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (in_peek && (m == WM_WINDOWPOSCHANGED || m == WM_MOVE || m == WM_SIZE || m == WM_NCCALCSIZE || m == 0x46))
        sync_calls++;
    switch (m) {
    case WM_WINDOWPOSCHANGED: {
        WINDOWPOS *wp = (WINDOWPOS *)l;
        if (wp && wp->hwnd == h && wp->cx == 420 && wp->cy == 280)
            pospayload_ok++;
        poschanged++;
        break;
    }
    case WM_MOVE:
        moved++;
        break;
    case WM_SIZE:
        sized++;
        break;
    }
    return DefWindowProcW(h, m, w, l);
}

static int pump(DWORD ms, int until_poschanged)
{
    DWORD end = GetTickCount() + ms;
    do {
        MSG m;
        in_peek = 1;
        BOOL r = PeekMessageW(&m, NULL, 0, 0, PM_REMOVE);
        in_peek = 0;
        if (r) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
            if (until_poschanged && poschanged)
                return 1;
        } else {
            Sleep(5);
        }
    } while ((LONG)(end - GetTickCount()) > 0);
    return poschanged != 0;
}

int main(void)
{
    HINSTANCE hi = GetModuleHandleA(NULL);
    WNDCLASSW wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = proc;
    wc.hInstance = hi;
    wc.lpszClassName = L"ConfigureProbe";
    RegisterClassW(&wc);
    HWND h = CreateWindowW(L"ConfigureProbe", L"configure-probe-window", WS_POPUP, 20, 20, 320, 240, NULL, NULL,
                           hi, NULL);
    CHK(h != NULL, "CreateWindow");
    ShowWindow(h, SW_SHOW);
    pump(200, 0);
    sync_calls = poschanged = pospayload_ok = moved = sized = 0;

    DWORD start = GetTickCount();
    if (system("xdotool search --name configure-probe-window windowsize 420 280 >/dev/null 2>&1") == 0) {
        RECT r = {0};
        int got = pump(3000, 1);
        (void)start;
        CHK(got, "external configure delivered a WM_WINDOWPOSCHANGED");
        GetWindowRect(h, &r);
        CHK(r.right - r.left == 420 && r.bottom - r.top == 280, "new window size applied: %ldx%ld",
            (long)(r.right - r.left), (long)(r.bottom - r.top));
        CHK(sync_calls == 0, "no configure message called the window procedure inside PeekMessage");
        CHK(pospayload_ok >= 1, "queued WM_WINDOWPOSCHANGED carries a valid WINDOWPOS (%d)", pospayload_ok);
        CHK(moved + sized >= 1, "DefWindowProc delivered WM_MOVE/WM_SIZE after dispatch (%d/%d)", moved, sized);
    } else {
        printf("skip external configure (no xdotool)\n");
    }
    DestroyWindow(h);
    printf("user32_configure: %d failures\n", fails);
    return fails != 0;
}
