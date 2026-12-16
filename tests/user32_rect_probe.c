#include <windows.h>
#include <stdio.h>

#define CHECK(x) do { if (!(x)) { printf("failed at line %d: %s\n", __LINE__, #x); return 1; } } while (0)

int main(void)
{
    const RECT src = {-5, 2, 10, 12};
    static const struct { RECT cut, expected; } cases[] = {
        {{-6, 1, 1, 12}, {1, 2, 10, 12}},
        {{6, 2, 10, 13}, {-5, 2, 6, 12}},
        {{-5, 2, 11, 5}, {-5, 5, 10, 12}},
        {{-6, 8, 10, 12}, {-5, 2, 10, 8}},
        {{-6, 1, 11, 13}, {0}},
        {{-5, 2, 1, 6}, {-5, 2, 10, 12}},   /* corner */
        {{1, 1, 3, 14}, {-5, 2, 10, 12}},   /* split */
        {{0, 3, 4, 8}, {-5, 2, 10, 12}},    /* hole */
        {{10, 2, 13, 12}, {-5, 2, 10, 12}}, /* touching */
        {{7, 2, 6, 12}, {-5, 2, 10, 12}}
    };
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        RECT a = src, b = cases[i].cut;
        BOOL remains = !IsRectEmpty(&cases[i].expected);
        CHECK(SubtractRect(&a, &a, &b) == remains);
        CHECK(EqualRect(&a, &cases[i].expected));
        CHECK(SubtractRect(&b, &src, &b) == remains);
        CHECK(EqualRect(&b, &cases[i].expected));
    }
    RECT r = src, empty = {0};
    CHECK(!SubtractRect(&r, &r, &r) && EqualRect(&r, &empty));
    r = (RECT){4, 5, 4, 8};
    CHECK(!SubtractRect(&r, &r, &src) && EqualRect(&r, &empty));

    HMONITOR mon = MonitorFromPoint((POINT){0, 0}, MONITOR_DEFAULTTONULL);
    MONITORINFO mi = {.cbSize = sizeof mi};
    CHECK(mon && GetMonitorInfoW(mon, &mi));
    POINT outside = {mi.rcMonitor.right, 0};
    CHECK(!MonitorFromPoint(outside, MONITOR_DEFAULTTONULL));
    CHECK(MonitorFromPoint(outside, MONITOR_DEFAULTTONEAREST) == mon);
    r = (RECT){-10, -10, 0, 5};
    CHECK(!MonitorFromRect(&r, MONITOR_DEFAULTTONULL));
    CHECK(MonitorFromRect(&r, MONITOR_DEFAULTTOPRIMARY) == mon);
    r.right = 1;
    CHECK(MonitorFromRect(&r, MONITOR_DEFAULTTONULL) == mon);
    CHECK(!MonitorFromWindow(NULL, MONITOR_DEFAULTTONULL));
    CHECK(MonitorFromWindow(NULL, MONITOR_DEFAULTTONEAREST) == mon);
    MONITORINFOEXW ex = {.cbSize = sizeof(MONITORINFOEXA)};
    CHECK(!GetMonitorInfoW(mon, (MONITORINFO *)&ex));
    ex.cbSize = sizeof ex;
    CHECK(GetMonitorInfoW(mon, (MONITORINFO *)&ex) && ex.szDevice[0]);
    puts("user32_rect ok");
    return 0;
}
