/* gdi_brush_clip_probe: GetObjectType, CreateBrushIndirect, CreatePatternBrush, SetBrushOrgEx,
 * GetClipRgn, ExtSelectClipRgn (memory DC and child window DC), SetPixelV, ExtFloodFill,
 * RoundRect, GdiGetBatchLimit / GdiSetBatchLimit, GetNearestColor, GetTextExtentExPointW,
 * SaveDC / RestoreDC and 24 bpp DIB sections.
 * Prints "ok NAME" / "FAIL NAME ..." and "done fails=N". */
#include <windows.h>
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c, name)                                                                             \
    do {                                                                                           \
        if (c)                                                                                     \
            printf("ok %s\n", name);                                                               \
        else {                                                                                     \
            fails++;                                                                               \
            printf("FAIL %s (line %d, err %lu)\n", name, __LINE__, GetLastError());                \
        }                                                                                          \
    } while (0)

#define RED RGB(255, 0, 0)
#define GREEN RGB(0, 255, 0)
#define BLUE RGB(0, 0, 255)
#define WHITE RGB(255, 255, 255)
#define BLACK RGB(0, 0, 0)

static HDC screen, mem;

static void clear(HDC dc)
{
    RECT all = {-100, -100, 200, 200};
    FillRect(dc, &all, (HBRUSH)GetStockObject(WHITE_BRUSH));
}

static int px(int x, int y, COLORREF c) { return GetPixel(mem, x, y) == c; }

static int rgn_is(HRGN r, int l, int t, int ri, int b)
{
    RECT box, want = {l, t, ri, b};
    GetRgnBox(r, &box);
    return EqualRect(&box, &want);
}

/* a 4x4 white bitmap with one red pixel at (1, 2) */
static HBITMAP dot_bitmap(void)
{
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP bm = CreateCompatibleBitmap(screen, 4, 4);
    HGDIOBJ old = SelectObject(dc, bm);
    PatBlt(dc, 0, 0, 4, 4, WHITENESS);
    SetPixelV(dc, 1, 2, RED);
    SelectObject(dc, old);
    DeleteDC(dc);
    return bm;
}

static void object_types(void)
{
    LOGPALETTE lp = {0x300, 1, {{1, 2, 3, 0}}};
    HGDIOBJ pen = CreatePen(PS_SOLID, 1, RED), br = CreateSolidBrush(RED), rgn = CreateRectRgn(0, 0, 1, 1);
    HGDIOBJ pal = CreatePalette(&lp), bm = CreateCompatibleBitmap(screen, 1, 1);
    HDC disp = CreateDCW(L"DISPLAY", NULL, NULL, NULL);
    CHECK(GetObjectType(pen) == OBJ_PEN && GetObjectType(br) == OBJ_BRUSH && GetObjectType(rgn) == OBJ_REGION &&
              GetObjectType(pal) == OBJ_PAL && GetObjectType(bm) == OBJ_BITMAP &&
              GetObjectType(GetStockObject(DEFAULT_GUI_FONT)) == OBJ_FONT,
          "object types");
    CHECK(GetObjectType(screen) == OBJ_DC && GetObjectType(mem) == OBJ_MEMDC && GetObjectType(disp) == OBJ_DC,
          "dc types");
    DeleteObject(pen);
    SetLastError(0);
    CHECK(GetObjectType(pen) == 0 && GetLastError() == ERROR_INVALID_HANDLE, "deleted object has no type");
    DeleteObject(br);
    DeleteObject(rgn);
    DeleteObject(pal);
    DeleteObject(bm);
    DeleteDC(disp);
}

static void brushes(void)
{
    LOGBRUSH lb = {BS_SOLID, BLUE, 0}, got;
    RECT r = {0, 0, 16, 16};
    HBRUSH b = CreateBrushIndirect(&lb);
    clear(mem);
    FillRect(mem, &r, b);
    CHECK(b && px(3, 3, BLUE), "indirect solid");
    DeleteObject(b);
    lb.lbStyle = BS_NULL;
    b = CreateBrushIndirect(&lb);
    clear(mem);
    FillRect(mem, &r, b);
    CHECK(b && px(3, 3, WHITE) && GetObjectA(b, sizeof got, &got) == sizeof got && got.lbStyle == BS_NULL,
          "indirect null");
    DeleteObject(b);
    lb.lbStyle = BS_HATCHED;
    lb.lbHatch = HS_VERTICAL;
    b = CreateBrushIndirect(&lb);
    CHECK(b && GetObjectA(b, sizeof got, &got) == sizeof got && got.lbStyle == BS_HATCHED && got.lbColor == BLUE &&
              got.lbHatch == HS_VERTICAL,
          "indirect hatched");
    DeleteObject(b);
    lb.lbStyle = 77;
    CHECK(!CreateBrushIndirect(&lb), "indirect bad style");

    HBITMAP bm = dot_bitmap();
    b = CreatePatternBrush(bm);
    CHECK(b && GetObjectA(b, sizeof got, &got) == sizeof got && got.lbStyle == BS_PATTERN &&
              got.lbHatch == (ULONG_PTR)bm,
          "pattern brush object");
    DeleteObject(bm); /* the brush has its own copy */
    clear(mem);
    FillRect(mem, &r, b);
    CHECK(px(1, 2, RED) && px(5, 6, RED) && px(13, 14, RED) && px(0, 0, WHITE) && px(2, 2, WHITE), "pattern tiles");
    clear(mem);
    FrameRect(mem, &(RECT){1, 0, 9, 8}, b);
    CHECK(px(1, 2, RED) && px(5, 2, WHITE) && px(5, 6, WHITE) && px(1, 6, RED), "pattern frame");

    POINT old = {-1, -1}, now;
    CHECK(SetBrushOrgEx(mem, 1, 1, &old) && old.x == 0 && old.y == 0 && GetBrushOrgEx(mem, &now) && now.x == 1 &&
              now.y == 1,
          "brush origin state");
    clear(mem);
    HGDIOBJ prev = SelectObject(mem, b);
    PatBlt(mem, 0, 0, 16, 16, PATCOPY);
    CHECK(px(2, 3, RED) && px(6, 7, RED) && px(1, 2, WHITE), "brush origin shifts the pattern");
    SetBrushOrgEx(mem, 0, 0, NULL);
    SelectObject(mem, prev);
    DeleteObject(b);

    static const WORD rows[8] = {0xF0, 0xF0, 0xF0, 0xF0, 0xF0, 0xF0, 0xF0, 0xF0}; /* left half ones */
    HBITMAP mono = CreateBitmap(8, 8, 1, 1, rows);
    b = CreatePatternBrush(mono);
    SetTextColor(mem, GREEN);
    SetBkColor(mem, BLUE);
    FillRect(mem, &r, b);
    CHECK(px(0, 0, BLUE) && px(3, 5, BLUE) && px(4, 0, GREEN) && px(7, 7, GREEN) && px(8, 0, BLUE),
          "monochrome pattern uses the DC colours");
    SetTextColor(mem, BLACK);
    SetBkColor(mem, WHITE);
    DeleteObject(b);
    DeleteObject(mono);

    struct {
        BITMAPINFOHEADER h;
        DWORD bits[4];
    } dib = {{sizeof(BITMAPINFOHEADER), 2, -2, 1, 32, BI_RGB}, {0xFF0000, 0x00FF00, 0x0000FF, 0xFFFFFF}};
    lb.lbStyle = BS_DIBPATTERNPT;
    lb.lbColor = DIB_RGB_COLORS;
    lb.lbHatch = (ULONG_PTR)&dib;
    b = CreateBrushIndirect(&lb);
    FillRect(mem, &r, b);
    CHECK(b && px(0, 0, RED) && px(1, 0, GREEN) && px(0, 1, BLUE) && px(1, 1, WHITE) && px(2, 2, RED),
          "indirect DIB pattern");
    DeleteObject(b);
}

static void clipping(void)
{
    HRGN got = CreateRectRgn(0, 0, 0, 0), a = CreateRectRgn(2, 2, 10, 10), b = CreateRectRgn(6, 6, 14, 14);
    CHECK(GetClipRgn(mem, got) == 0, "no clip region");
    SetWindowOrgEx(mem, -3, -3, NULL); /* clip regions are device units: unaffected */
    CHECK(SelectClipRgn(mem, a) == SIMPLEREGION && GetClipRgn(mem, got) == 1 && EqualRgn(got, a),
          "GetClipRgn after SelectClipRgn");
    SetWindowOrgEx(mem, 0, 0, NULL);
    CHECK(ExtSelectClipRgn(mem, b, RGN_AND) == SIMPLEREGION && GetClipRgn(mem, got) == 1 && rgn_is(got, 6, 6, 10, 10),
          "RGN_AND");
    SelectClipRgn(mem, a);
    CHECK(ExtSelectClipRgn(mem, b, RGN_OR) == COMPLEXREGION && GetClipRgn(mem, got) == 1 && rgn_is(got, 2, 2, 14, 14) &&
              !PtInRegion(got, 12, 3),
          "RGN_OR");
    SelectClipRgn(mem, a);
    CHECK(ExtSelectClipRgn(mem, b, RGN_DIFF) == COMPLEXREGION && GetClipRgn(mem, got) == 1 && PtInRegion(got, 3, 3) &&
              !PtInRegion(got, 7, 7),
          "RGN_DIFF");
    SelectClipRgn(mem, a);
    ExtSelectClipRgn(mem, b, RGN_XOR);
    GetClipRgn(mem, got);
    CHECK(PtInRegion(got, 3, 3) && PtInRegion(got, 12, 12) && !PtInRegion(got, 7, 7), "RGN_XOR");
    clear(mem); /* only inside the clip */
    SelectClipRgn(mem, a);
    clear(mem);
    HBRUSH red = CreateSolidBrush(RED);
    FillRect(mem, &(RECT){0, 0, 32, 32}, red);
    CHECK(px(2, 2, RED) && px(9, 9, RED), "drawing inside the clip");
    CHECK(ExtSelectClipRgn(mem, NULL, RGN_AND) == ERROR && GetClipRgn(mem, got) == 1, "NULL region needs RGN_COPY");
    CHECK(ExtSelectClipRgn(mem, NULL, RGN_COPY) != ERROR && GetClipRgn(mem, got) == 0, "NULL RGN_COPY removes");
    CHECK(!px(10, 10, RED) && !px(1, 1, RED), "nothing drawn outside the clip");
    ExcludeClipRect(mem, 0, 0, 32, 16);
    CHECK(GetClipRgn(mem, got) == 1 && rgn_is(got, 0, 16, 32, 32), "ExcludeClipRect without a region");
    SelectClipRgn(mem, NULL);
    IntersectClipRect(mem, 1, 2, 5, 6);
    CHECK(GetClipRgn(mem, got) == 1 && rgn_is(got, 1, 2, 5, 6), "IntersectClipRect is a clip region");
    SelectClipRgn(mem, NULL);
    CHECK(GetClipRgn(mem, (HRGN)GetStockObject(WHITE_BRUSH)) == -1, "GetClipRgn bad region");
    DeleteObject(red);
    DeleteObject(got);
    DeleteObject(a);
    DeleteObject(b);
}

static void child_window(void)
{
    WNDCLASSA wc = {0};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "probe";
    RegisterClassA(&wc);
    HWND top = CreateWindowExA(0, "probe", "t", WS_POPUP | WS_VISIBLE, 0, 0, 100, 100, NULL, NULL, wc.hInstance, NULL);
    HWND child = CreateWindowExA(0, "probe", "c", WS_CHILD | WS_VISIBLE, 21, 13, 40, 40, top, NULL, wc.hInstance, NULL);
    HDC dc = GetDC(child);
    HRGN got = CreateRectRgn(0, 0, 0, 0), a = CreateRectRgn(0, 0, 8, 8);
    HBRUSH red = CreateSolidBrush(RED);
    HBITMAP bm = dot_bitmap();
    HBRUSH pat = CreatePatternBrush(bm);
    RECT all = {0, 0, 40, 40};
    clear(dc);
    SelectClipRgn(dc, a);
    FillRect(dc, &all, red);
    SelectClipRgn(dc, NULL);
    CHECK(GetPixel(dc, 0, 0) == RED && GetPixel(dc, 7, 7) == RED && GetPixel(dc, 8, 8) == WHITE,
          "child clip region is relative to the child");
    IntersectClipRect(dc, 1, 1, 4, 4);
    CHECK(GetClipRgn(dc, got) == 1 && rgn_is(got, 1, 1, 4, 4), "child GetClipRgn is relative to the child");
    SelectClipRgn(dc, NULL);
    FillRect(dc, &all, pat);
    CHECK(GetPixel(dc, 1, 2) == RED && GetPixel(dc, 5, 6) == RED && GetPixel(dc, 0, 0) == WHITE,
          "child pattern starts at the child origin");
    BeginPath(dc);
    Rectangle(dc, 2, 3, 12, 13);
    EndPath(dc);
    HRGN path = PathToRegion(dc);
    RECT box;
    GetRgnBox(path, &box);
    CHECK(path && box.left == 2 && box.top == 3, "child PathToRegion is relative to the child");
    ReleaseDC(child, dc);
    DeleteObject(path);
    DeleteObject(got);
    DeleteObject(a);
    DeleteObject(red);
    DeleteObject(pat);
    DeleteObject(bm);
    DestroyWindow(top);
}

static void pixels_and_flood(void)
{
    clear(mem);
    CHECK(SetPixelV(mem, 3, 4, BLUE) && px(3, 4, BLUE), "SetPixelV");
    CHECK(!SetPixelV(mem, 100, 4, BLUE), "SetPixelV outside");

    clear(mem);
    HGDIOBJ ob = SelectObject(mem, GetStockObject(NULL_BRUSH));
    Rectangle(mem, 4, 4, 20, 20);
    HBRUSH red = CreateSolidBrush(RED), blue = CreateSolidBrush(BLUE);
    SelectObject(mem, red);
    CHECK(ExtFloodFill(mem, 10, 10, BLACK, FLOODFILLBORDER), "flood to border");
    CHECK(px(5, 5, RED) && px(18, 18, RED) && px(4, 4, BLACK) && px(19, 10, BLACK) && px(3, 3, WHITE) &&
              px(25, 10, WHITE),
          "flood stays inside the border");
    SelectObject(mem, blue);
    CHECK(ExtFloodFill(mem, 0, 0, WHITE, FLOODFILLSURFACE) && px(0, 0, BLUE) && px(31, 31, BLUE) && px(25, 10, BLUE) &&
              px(10, 10, RED) && px(4, 10, BLACK),
          "flood a surface colour");
    CHECK(!ExtFloodFill(mem, 4, 4, BLACK, FLOODFILLBORDER), "flood starting on the border");
    CHECK(!ExtFloodFill(mem, 10, 10, WHITE, FLOODFILLSURFACE), "flood starting on another colour");
    clear(mem);
    IntersectClipRect(mem, 0, 0, 8, 8);
    CHECK(ExtFloodFill(mem, 2, 2, WHITE, FLOODFILLSURFACE) && !ExtFloodFill(mem, 10, 10, WHITE, FLOODFILLSURFACE),
          "flood and the clip");
    SelectClipRgn(mem, NULL);
    CHECK(px(7, 7, BLUE) && px(8, 8, WHITE), "flood clipped");
    SelectObject(mem, ob);
    DeleteObject(red);
    DeleteObject(blue);
}

static void round_rect(void)
{
    HBRUSH red = CreateSolidBrush(RED);
    HGDIOBJ ob = SelectObject(mem, red), op = SelectObject(mem, GetStockObject(BLACK_PEN));
    clear(mem);
    CHECK(RoundRect(mem, 2, 2, 26, 22, 8, 8), "RoundRect");
    CHECK(px(2, 2, WHITE) && px(25, 2, WHITE) && px(2, 21, WHITE) && px(25, 21, WHITE), "rounded corners");
    CHECK(px(13, 2, BLACK) && px(2, 12, BLACK) && px(25, 12, BLACK) && px(13, 21, BLACK), "outline");
    CHECK(px(13, 12, RED) && px(3, 12, RED) && px(24, 12, RED) && px(13, 3, RED) && px(13, 20, RED), "interior");
    CHECK(px(26, 12, WHITE) && px(13, 22, WHITE), "right and bottom are exclusive");
    clear(mem);
    RoundRect(mem, 2, 2, 26, 22, 0, 0);
    CHECK(px(2, 2, BLACK) && px(25, 21, BLACK) && px(3, 3, RED), "no ellipse: a rectangle");
    clear(mem);
    SelectObject(mem, GetStockObject(NULL_PEN));
    RoundRect(mem, 2, 2, 26, 22, 8, 8);
    CHECK(px(24, 12, RED) && px(25, 12, WHITE) && px(13, 20, RED) && px(13, 21, WHITE), "null pen");
    clear(mem);
    SelectObject(mem, GetStockObject(BLACK_PEN));
    BeginPath(mem);
    RoundRect(mem, 2, 2, 26, 22, 12, 12);
    EndPath(mem);
    CHECK(px(13, 12, WHITE), "RoundRect records into a path");
    FillPath(mem);
    CHECK(px(13, 12, RED) && px(3, 12, RED) && px(2, 2, WHITE), "filled round path");
    SelectObject(mem, ob);
    SelectObject(mem, op);
    DeleteObject(red);
}

static void misc(void)
{
    CHECK(GdiGetBatchLimit() == 20, "default batch limit");
    CHECK(GdiSetBatchLimit(1) == 20 && GdiGetBatchLimit() == 1, "set batch limit");
    CHECK(GdiSetBatchLimit(0) == 1 && GdiGetBatchLimit() == 20, "restore batch limit");

    CHECK(GetNearestColor(screen, RGB(1, 2, 3)) == RGB(1, 2, 3), "nearest colour");
    CHECK(GetNearestColor(screen, PALETTERGB(1, 2, 3)) == RGB(1, 2, 3), "nearest palette RGB");
    CHECK(GetNearestColor(NULL, RED) == CLR_INVALID, "nearest colour without a DC");
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP mono = CreateBitmap(1, 1, 1, 1, NULL);
    HGDIOBJ old = SelectObject(dc, mono);
    CHECK(GetNearestColor(dc, RGB(200, 200, 200)) == WHITE && GetNearestColor(dc, RGB(60, 60, 60)) == BLACK,
          "nearest colour on a monochrome bitmap");
    SelectObject(dc, old);
    DeleteDC(dc);
    DeleteObject(mono);

    const WCHAR *s = L"abcdef";
    SIZE sz, all;
    INT dx[8], fit = -1;
    GetTextExtentPoint32W(mem, s, 6, &all);
    memset(dx, 0x7F, sizeof dx);
    CHECK(GetTextExtentExPointW(mem, s, 6, 100000, &fit, dx, &sz) && fit == 6 && sz.cx == all.cx && sz.cy == all.cy &&
              dx[5] == all.cx && dx[0] > 0 && dx[1] > dx[0],
          "extent of everything");
    INT third = dx[2];
    memset(dx, 0x7F, sizeof dx);
    CHECK(GetTextExtentExPointW(mem, s, 6, third, &fit, dx, &sz) && fit == 3 && dx[2] == third &&
              dx[3] == 0x7F7F7F7F && sz.cx == all.cx,
          "extent limited");
    CHECK(GetTextExtentExPointW(mem, s, 6, 0, &fit, NULL, &sz) && fit == 0, "nothing fits");
    CHECK(GetTextExtentExPointW(mem, s, 6, 0, NULL, dx, &sz) && dx[5] == all.cx, "no fit pointer: every width");
}

static void save_restore(void)
{
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP bm = CreateCompatibleBitmap(screen, 32, 32);
    SelectObject(dc, bm);
    HBRUSH first = CreateSolidBrush(RED), second = CreateSolidBrush(BLUE);
    SelectObject(dc, first);
    SetTextColor(dc, GREEN);
    SetViewportOrgEx(dc, 2, 3, NULL);
    IntersectClipRect(dc, 0, 0, 10, 10);
    int level = SaveDC(dc);
    CHECK(level == 1, "SaveDC returns the level");
    SelectObject(dc, second);
    DeleteObject(first); /* still referenced by the saved state */
    SetTextColor(dc, BLUE);
    SetViewportOrgEx(dc, 0, 0, NULL);
    SelectClipRgn(dc, NULL);
    CHECK(SaveDC(dc) == 2, "SaveDC nests");
    CHECK(RestoreDC(dc, level), "RestoreDC by level");
    POINT org;
    RECT clip;
    GetViewportOrgEx(dc, &org);
    GetClipBox(dc, &clip);
    CHECK(GetCurrentObject(dc, OBJ_BRUSH) == (HGDIOBJ)first && GetTextColor(dc) == GREEN && org.x == 2 && org.y == 3,
          "RestoreDC puts objects and attributes back");
    CHECK(clip.right == 10 && clip.bottom == 10, "RestoreDC puts the clip region back");
    PatBlt(dc, 0, 0, 4, 4, PATCOPY);
    CHECK(GetPixel(dc, 1, 1) == RED, "the restored brush still paints");
    CHECK(!RestoreDC(dc, -1), "nothing left to restore");
    SaveDC(dc);
    SetTextColor(dc, WHITE);
    CHECK(RestoreDC(dc, -1) && GetTextColor(dc) == GREEN, "RestoreDC counting back");
    DeleteDC(dc);
    DeleteObject(bm);
    DeleteObject(second);
}

/* the viewport origin of a child window's DC is relative to that window */
static void child_viewport(void)
{
    HWND top = CreateWindowExA(0, "STATIC", "v", WS_POPUP | WS_VISIBLE, 0, 0, 100, 100, NULL, NULL, NULL, NULL);
    HWND child = CreateWindowExA(0, "STATIC", "", WS_CHILD | WS_VISIBLE, 30, 40, 50, 50, top, NULL, NULL, NULL);
    HDC dc = GetDC(child);
    POINT org = {-1, -1};
    CHECK(GetViewportOrgEx(dc, &org) && org.x == 0 && org.y == 0, "window DC viewport origin starts at zero");
    SetViewportOrgEx(dc, 5, 6, &org);
    CHECK(org.x == 0 && org.y == 0, "previous viewport origin");
    SetPixelV(dc, 0, 0, RED);
    SetViewportOrgEx(dc, 0, 0, NULL);
    CHECK(GetPixel(dc, 5, 6) == RED, "viewport origin moves drawing inside the window");
    ReleaseDC(child, dc);
    DestroyWindow(top);
}

static void dib24(void)
{
    BITMAPINFO bi;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = 5;
    bi.bmiHeader.biHeight = 4; /* bottom-up */
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 24;
    unsigned char *bits = NULL;
    HBITMAP bm = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
    CHECK(bm && bits, "24 bpp DIB section");
    if (!bm)
        return;
    DIBSECTION ds;
    CHECK(GetObjectW(bm, sizeof ds, &ds) == sizeof ds && ds.dsBm.bmBitsPixel == 24 && ds.dsBm.bmWidthBytes == 16 &&
              ds.dsBm.bmBits == bits && ds.dsBmih.biSizeImage == 64,
          "24 bpp DIB section description");
    HDC dc = CreateCompatibleDC(screen);
    SelectObject(dc, bm);
    bits[0] = 0, bits[1] = 0, bits[2] = 255; /* bottom left: red */
    CHECK(GetPixel(dc, 0, 3) == RED, "GDI reads what the program wrote");
    SetPixelV(dc, 1, 0, BLUE); /* top row, second pixel */
    unsigned char *p = bits + 3 * 16 + 3;
    CHECK(p[0] == 255 && p[1] == 0 && p[2] == 0, "the program reads what GDI drew");
    bits[16 + 6] = 7, bits[16 + 7] = 8, bits[16 + 8] = 9;
    HDC to = CreateCompatibleDC(screen);
    HBITMAP copy = CreateCompatibleBitmap(screen, 5, 4);
    SelectObject(to, copy);
    BitBlt(to, 0, 0, 5, 4, dc, 0, 0, SRCCOPY);
    CHECK(GetPixel(to, 2, 2) == RGB(9, 8, 7) && GetPixel(to, 0, 3) == RED && GetPixel(to, 1, 0) == BLUE,
          "BitBlt from a 24 bpp section");
    DeleteDC(to);
    DeleteDC(dc);
    DeleteObject(copy);
    DeleteObject(bm);
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    screen = GetDC(NULL);
    mem = CreateCompatibleDC(screen);
    HBITMAP bm = CreateCompatibleBitmap(screen, 32, 32);
    SelectObject(mem, bm);
    object_types();
    brushes();
    clipping();
    child_window();
    pixels_and_flood();
    round_rect();
    misc();
    save_restore();
    child_viewport();
    dib24();
    printf("done fails=%d\n", fails);
    return fails != 0;
}
