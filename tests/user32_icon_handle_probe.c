/* Icon handles that are not live icon objects: a program can pass any value as an HICON (DrawState with DST_ICON
 * takes one in lParam). The runtime must refuse such a value with FALSE and never read it: before, an unmapped
 * value crashed the process inside DrawState. The live icon must still work, and an icon after DestroyIcon is refused.
 * Prints "user32_icon_handle: PASS" when all checks hold. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

static int fails;

static void check(const char *what, int cond)
{
    printf("%s %s\n", cond ? "ok  " : "FAIL", what);
    if (!cond)
        fails++;
}

int main(void)
{
    HDC dc = CreateCompatibleDC(NULL);
    HICON live = LoadIconA(NULL, IDI_APPLICATION);
    check("LoadIcon(IDI_APPLICATION) returns an icon", live != NULL);

    check("DrawIconEx of a live icon succeeds",
          DrawIconEx(dc, 0, 0, live, 32, 32, 0, NULL, DI_NORMAL) != FALSE);
    check("DrawState(DST_ICON) of a live icon succeeds",
          DrawStateW(dc, NULL, NULL, (LPARAM)live, 0, 0, 0, 32, 32, DST_ICON) != FALSE);

    ICONINFO ii;
    BOOL got = GetIconInfo(live, &ii);
    check("GetIconInfo of a live icon succeeds", got != FALSE);
    if (got) {
        if (ii.hbmMask)
            DeleteObject(ii.hbmMask);
        if (ii.hbmColor)
            DeleteObject(ii.hbmColor);
    }

    /* an address that is not mapped, and one that is mapped but is not an icon */
    HICON unmapped = (HICON)(uintptr_t)0x69b71af0u;
    void *mem = malloc(256);
    HICON foreign = (HICON)mem;
    HICON bad[2] = {unmapped, foreign};
    for (int i = 0; i < 2; i++) {
        const char *w = i ? "a block of memory" : "an unmapped address";
        char what[160];
        snprintf(what, sizeof what, "DrawState(DST_ICON) of %s is refused", w);
        check(what, DrawStateW(dc, NULL, NULL, (LPARAM)bad[i], 0, 0, 0, 32, 32, DST_ICON) == FALSE);
        snprintf(what, sizeof what, "DrawIconEx of %s is refused", w);
        check(what, DrawIconEx(dc, 0, 0, bad[i], 32, 32, 0, NULL, DI_NORMAL) == FALSE);
        snprintf(what, sizeof what, "DestroyIcon of %s is refused", w);
        check(what, DestroyIcon(bad[i]) == FALSE);
        ICONINFO bi;
        snprintf(what, sizeof what, "GetIconInfo of %s is refused", w);
        check(what, GetIconInfo(bad[i], &bi) == FALSE);
    }
    free(mem);

    HICON copy = CopyIcon(live);
    check("CopyIcon of a live icon", copy != NULL);
    if (copy) {
        check("DestroyIcon of the copy succeeds", DestroyIcon(copy) != FALSE);
        check("the destroyed copy is refused by DrawIconEx",
              DrawIconEx(dc, 0, 0, copy, 32, 32, 0, NULL, DI_NORMAL) == FALSE);
    }
    check("the original icon still draws after the copy was destroyed",
          DrawIconEx(dc, 0, 0, live, 32, 32, 0, NULL, DI_NORMAL) != FALSE);

    DeleteDC(dc);
    printf("user32_icon_handle: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
