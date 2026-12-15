/* SetTimer(hwnd, 0, ...) on a window: id 0 is an ordinary timer id there, so each call replaces the timer
 * (Windows returns the id given). Chromium's message pump re-arms its delayed-work timer this way on every
 * schedule; a runtime that gave each call a new id kept every old timer armed, and their WM_TIMER messages
 * (hundreds a second after a while) filled the queue, so the pump never waited and the UI froze.
 * Checks: the return value is 0, one WM_TIMER stream at the 50 ms rate after 200 calls, and KillTimer
 * stops it. Prints "timer0_probe: PASS" when all hold. */
#include <windows.h>
#include <stdio.h>

static int timer0_msgs;

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_TIMER && w == 0)
        timer0_msgs++;
    return DefWindowProcA(h, m, w, l);
}

static void pump_for(DWORD ms)
{
    DWORD t0 = GetTickCount();
    while (GetTickCount() - t0 < ms) {
        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        Sleep(5);
    }
}

int main(void)
{
    WNDCLASSA wc = {0};
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "CoreTimerZeroProbe";
    RegisterClassA(&wc);
    HWND h = CreateWindowExA(0, "CoreTimerZeroProbe", "timer0", WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, NULL, NULL,
                             wc.hInstance, NULL);
    if (!h) {
        printf("timer0_probe: no window\n");
        return 1;
    }
    int bad = 0;
    for (int i = 0; i < 200; i++) {
        UINT_PTR r = SetTimer(h, 0, 50, NULL);
        if (r != 0) {
            printf("FAIL SetTimer(hwnd, 0) returned %#lx on call %d (expected 0)\n", (unsigned long)r, i);
            bad = 1;
            break;
        }
    }
    printf("ok   200 SetTimer(hwnd, 0, 50) calls return 0\n");

    /* one timer at 50 ms for 300 ms: about 6 messages; 200 leaked timers would give about 1200 */
    timer0_msgs = 0;
    pump_for(300);
    printf("     WM_TIMER(0) in 300 ms: %d\n", timer0_msgs);
    if (timer0_msgs > 12) {
        printf("FAIL too many WM_TIMER messages: the timer was replaced, not re-armed\n");
        bad = 1;
    } else if (timer0_msgs < 2) {
        printf("FAIL no WM_TIMER messages\n");
        bad = 1;
    } else {
        printf("ok   the timer runs at its own rate\n");
    }

    if (!KillTimer(h, 0)) {
        printf("FAIL KillTimer(hwnd, 0)\n");
        bad = 1;
    }
    timer0_msgs = 0;
    pump_for(200);
    if (timer0_msgs != 0) {
        printf("FAIL %d WM_TIMER after KillTimer\n", timer0_msgs);
        bad = 1;
    } else {
        printf("ok   KillTimer stops it\n");
    }

    DestroyWindow(h);
    printf("timer0_probe: %s\n", bad ? "FAIL" : "PASS");
    return bad ? 1 : 0;
}
