/* comctl32 image lists: ImageList_Create / Destroy / Add / AddMasked / Replace / ReplaceIcon /
 * Remove / GetImageCount / SetImageCount / GetIconSize / SetIconSize / SetBkColor / GetBkColor /
 * Draw / DrawEx / DrawIndirect / GetIcon / GetImageInfo / SetOverlayImage /
 * Duplicate / Copy / Merge / LoadImage (from a .bmp file), and the small icons of a report-view
 * list view. Pixels are read back from a memory DC with a 32 bpp DIB section selected. Built for x86 and x64 (tests/comctl32_imagelist.sh). */
#include <windows.h>
#include <commctrl.h>
#include <stdio.h>
#include <string.h>

static int fails;
#define CHK(c, ...) do { if (c) printf("ok   "); else { printf("FAIL "); fails++; } printf(__VA_ARGS__); printf("\n"); } while (0)

#define RED RGB(255, 0, 0)
#define GREEN RGB(0, 255, 0)
#define BLUE RGB(0, 0, 255)
#define MAGENTA RGB(255, 0, 255)
#define WHITE RGB(255, 255, 255)
#define BLACK RGB(0, 0, 0)

static HDC mem;
static HBITMAP canvas;
static DWORD *canvas_bits;

/* a w x h 32 bpp top-down DIB section; px(x, y) gives each pixel as 0xAARRGGBB */
static HBITMAP make_dib(int w, int h, DWORD (*px)(int x, int y))
{
    BITMAPINFO bi;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void *bits = NULL;
    HBITMAP b = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (b && bits)
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                ((DWORD *)bits)[y * w + x] = px(x, y);
    return b;
}

/* two 16x16 cells: red with a magenta 4x4 corner, then blue */
static DWORD px_two(int x, int y)
{
    if (x < 16)
        return (x < 4 && y < 4) ? 0xFF00FF : 0xFF0000;
    return 0x0000FF;
}
/* one cell: green with a white (to be masked) left half in the mask */
static DWORD px_green(int x, int y) { (void)x; (void)y; return 0x00FF00; }
/* 32 bpp with alpha: left half opaque red, right half red at alpha 128, top row transparent */
static DWORD px_alpha(int x, int y)
{
    if (y == 0)
        return 0;
    return x < 8 ? 0xFFFF0000 : 0x80FF0000;
}
static DWORD px_yellow(int x, int y) { (void)x; (void)y; return 0xFFFF00; }

static void clear(COLORREF c)
{
    RECT r = {0, 0, 64, 64};
    HBRUSH b = CreateSolidBrush(c);
    FillRect(mem, &r, b);
    DeleteObject(b);
}

static COLORREF at(int x, int y) { return GetPixel(mem, x, y) & 0xFFFFFF; }

static void save_bmp(const char *path)
{
    /* 32x16 24 bpp bottom-up: left cell blue, right cell yellow, the top-left pixel magenta */
    int w = 32, h = 16, stride = w * 3;
    BITMAPFILEHEADER fh;
    BITMAPINFOHEADER ih;
    memset(&fh, 0, sizeof fh);
    memset(&ih, 0, sizeof ih);
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof fh + sizeof ih;
    fh.bfSize = fh.bfOffBits + stride * h;
    ih.biSize = sizeof ih;
    ih.biWidth = w;
    ih.biHeight = h;
    ih.biPlanes = 1;
    ih.biBitCount = 24;
    FILE *f = fopen(path, "wb");
    if (!f)
        return;
    fwrite(&fh, sizeof fh, 1, f);
    fwrite(&ih, sizeof ih, 1, f);
    for (int row = h - 1; row >= 0; row--) /* bottom-up: last row first */
        for (int x = 0; x < w; x++) {
            unsigned char p[3];
            int key = (x < 2 && row < 2);
            if (key) { p[0] = 255; p[1] = 0; p[2] = 255; }
            else if (x < 16) { p[0] = 255; p[1] = 0; p[2] = 0; }
            else { p[0] = 0; p[1] = 255; p[2] = 255; }
            fwrite(p, 3, 1, f);
        }
    fclose(f);
}

int main(void)
{
    InitCommonControls();
    mem = CreateCompatibleDC(NULL);
    {
        BITMAPINFO bi;
        memset(&bi, 0, sizeof bi);
        bi.bmiHeader.biSize = sizeof bi.bmiHeader;
        bi.bmiHeader.biWidth = 64;
        bi.bmiHeader.biHeight = -64;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        canvas = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, (void **)&canvas_bits, NULL, 0);
        SelectObject(mem, canvas);
    }

    CHK(ImageList_Create(-1, 16, ILC_COLOR32, 1, 1) == NULL, "negative width refused");
    HIMAGELIST il = ImageList_Create(16, 16, ILC_COLOR32 | ILC_MASK, 4, 4);
    CHK(il != NULL, "ImageList_Create");
    int cx = 0, cy = 0;
    CHK(ImageList_GetIconSize(il, &cx, &cy) && cx == 16 && cy == 16, "GetIconSize %dx%d", cx, cy);
    CHK(ImageList_GetImageCount(il) == 0, "empty list");
    CHK(ImageList_GetBkColor(il) == CLR_NONE, "default background CLR_NONE");

    /* AddMasked: two cells, the colour key masked out */
    HBITMAP two = make_dib(32, 16, px_two);
    int idx = ImageList_AddMasked(il, two, MAGENTA);
    CHK(idx == 0 && ImageList_GetImageCount(il) == 2, "AddMasked adds both cells (%d, count %d)", idx, ImageList_GetImageCount(il));
    {
        HDC src = CreateCompatibleDC(NULL);
        HGDIOBJ o = SelectObject(src, two);
        CHK((GetPixel(src, 1, 1) & 0xFFFFFF) == BLACK, "AddMasked blackens the key colour in the bitmap (%06lx)", GetPixel(src, 1, 1) & 0xFFFFFF);
        SelectObject(src, o);
        DeleteDC(src);
    }
    clear(GREEN);
    CHK(ImageList_Draw(il, 0, mem, 10, 10, ILD_TRANSPARENT), "Draw ILD_TRANSPARENT");
    CHK(at(11, 11) == GREEN, "keyed pixel transparent (%06lx)", at(11, 11));
    CHK(at(20, 20) == RED, "image pixel drawn (%06lx)", at(20, 20));
    CHK(at(9, 9) == GREEN && at(26, 26) == GREEN, "nothing outside the cell");
    clear(GREEN);
    ImageList_Draw(il, 1, mem, 0, 0, ILD_NORMAL);
    CHK(at(1, 1) == BLUE, "second cell (%06lx)", at(1, 1));

    /* background colour: ILD_NORMAL fills the masked pixels */
    CHK(ImageList_SetBkColor(il, WHITE) == CLR_NONE, "SetBkColor returns the previous");
    CHK(ImageList_GetBkColor(il) == WHITE, "GetBkColor");
    clear(GREEN);
    ImageList_Draw(il, 0, mem, 0, 0, ILD_NORMAL);
    CHK(at(1, 1) == WHITE, "ILD_NORMAL with a background colour (%06lx)", at(1, 1));
    clear(GREEN);
    ImageList_Draw(il, 0, mem, 0, 0, ILD_TRANSPARENT);
    CHK(at(1, 1) == GREEN, "ILD_TRANSPARENT ignores it");
    ImageList_SetBkColor(il, CLR_NONE);

    /* ILD_MASK */
    clear(GREEN);
    ImageList_Draw(il, 0, mem, 0, 0, ILD_MASK);
    CHK(at(1, 1) == GREEN && at(8, 8) == BLACK, "ILD_MASK: opaque pixels black, the rest untouched (%06lx %06lx)", at(1, 1), at(8, 8));

    /* DrawEx: only dx x dy pixels */
    clear(GREEN);
    CHK(ImageList_DrawEx(il, 0, mem, 0, 0, 8, 8, CLR_NONE, CLR_NONE, ILD_TRANSPARENT), "DrawEx");
    CHK(at(6, 6) == RED && at(10, 10) == GREEN, "DrawEx clips to 8x8 (%06lx %06lx)", at(6, 6), at(10, 10));

    /* DrawIndirect with an offset into the image */
    IMAGELISTDRAWPARAMS dp;
    memset(&dp, 0, sizeof dp);
    dp.cbSize = sizeof dp;
    dp.himl = il;
    dp.i = 0;
    dp.hdcDst = mem;
    dp.x = 30;
    dp.y = 30;
    dp.cx = 4;
    dp.cy = 4;
    dp.rgbBk = CLR_NONE;
    dp.rgbFg = CLR_NONE;
    dp.fStyle = ILD_TRANSPARENT;
    clear(GREEN);
    CHK(ImageList_DrawIndirect(&dp), "DrawIndirect");
    CHK(at(31, 31) == GREEN, "DrawIndirect keyed corner (%06lx)", at(31, 31));
    dp.xBitmap = 8;
    dp.yBitmap = 8;
    clear(GREEN);
    ImageList_DrawIndirect(&dp);
    CHK(at(31, 31) == RED && at(35, 35) == GREEN, "DrawIndirect xBitmap/yBitmap (%06lx %06lx)", at(31, 31), at(35, 35));

    /* blending with the foreground colour */
    clear(GREEN);
    ImageList_DrawEx(il, 1, mem, 0, 0, 0, 0, CLR_NONE, RED, ILD_TRANSPARENT | ILD_BLEND50);
    {
        /* comctl32 blends with a 50% dither, the runtime by mixing: two neighbours hold both colours */
        COLORREF a = at(5, 5), b = at(6, 5);
        CHK(GetRValue(a) + GetRValue(b) >= 200 && GetBValue(a) + GetBValue(b) >= 200, "ILD_BLEND50 mixes in the foreground (%06lx %06lx)", a, b);
    }

    /* Add with a monochrome mask: white = transparent */
    {
        HBITMAP g = make_dib(16, 16, px_green);
        BYTE mbits[16 * 2];
        for (int y = 0; y < 16; y++) {
            mbits[y * 2] = 0xFF; /* left 8 pixels masked */
            mbits[y * 2 + 1] = 0x00;
        }
        HBITMAP m = CreateBitmap(16, 16, 1, 1, mbits);
        idx = ImageList_Add(il, g, m);
        CHK(idx == 2, "Add with a mask returns the new index (%d)", idx);
        clear(BLUE);
        ImageList_Draw(il, 2, mem, 0, 0, ILD_TRANSPARENT);
        CHK(at(2, 2) == BLUE && at(12, 2) == GREEN, "mask bitmap honoured (%06lx %06lx)", at(2, 2), at(12, 2));
        /* Replace image 1 with it */
        CHK(ImageList_Replace(il, 1, g, NULL), "Replace");
        clear(BLUE);
        ImageList_Draw(il, 1, mem, 0, 0, ILD_TRANSPARENT);
        CHK(at(2, 2) == GREEN, "Replace without a mask is opaque (%06lx)", at(2, 2));
        CHK(!ImageList_Replace(il, 9, g, NULL), "Replace out of range fails");
        DeleteObject(g);
        DeleteObject(m);
    }

    /* 32 bpp alpha */
    {
        HBITMAP a = make_dib(16, 16, px_alpha);
        idx = ImageList_Add(il, a, NULL);
        CHK(idx == 3, "Add 32 bpp (%d)", idx);
        clear(GREEN);
        ImageList_Draw(il, 3, mem, 0, 0, ILD_TRANSPARENT);
        COLORREF half = at(12, 5);
        CHK(at(2, 5) == RED, "alpha 255 opaque (%06lx)", at(2, 5));
        CHK(at(2, 0) == GREEN, "alpha 0 transparent (%06lx)", at(2, 0));
        CHK(GetRValue(half) > 64 && GetGValue(half) > 64, "alpha 128 blends (%06lx)", half);
        DeleteObject(a);
    }

    /* ReplaceIcon / GetIcon: a 32x32 icon scaled to the list's 16x16 */
    {
        BYTE andm[32 * 4], xorm[32 * 4];
        memset(andm, 0, sizeof andm);
        memset(xorm, 0, sizeof xorm);
        HBITMAP col = make_dib(32, 32, px_yellow);
        HBITMAP msk = CreateBitmap(32, 32, 1, 1, andm);
        ICONINFO ii;
        memset(&ii, 0, sizeof ii);
        ii.fIcon = TRUE;
        ii.hbmColor = col;
        ii.hbmMask = msk;
        HICON ic = CreateIconIndirect(&ii);
        CHK(ic != NULL, "CreateIconIndirect");
        idx = ImageList_ReplaceIcon(il, -1, ic);
        CHK(idx == 4 && ImageList_GetImageCount(il) == 5, "ReplaceIcon -1 appends (%d)", idx);
        CHK(ImageList_AddIcon(il, ic) == 5, "ImageList_AddIcon appends");
        CHK(ImageList_ReplaceIcon(il, 0, ic) == 0, "ReplaceIcon in place returns the index");
        clear(BLUE);
        ImageList_Draw(il, 0, mem, 0, 0, ILD_TRANSPARENT);
        CHK(at(8, 8) == RGB(255, 255, 0) && at(17, 8) == BLUE, "icon scaled into the cell (%06lx %06lx)", at(8, 8), at(17, 8));
        HICON got = ImageList_GetIcon(il, 4, ILD_NORMAL);
        CHK(got != NULL, "GetIcon");
        ICONINFO gi;
        memset(&gi, 0, sizeof gi);
        if (got && GetIconInfo(got, &gi)) {
            BITMAP bm;
            GetObject(gi.hbmColor ? gi.hbmColor : gi.hbmMask, sizeof bm, &bm);
            CHK(bm.bmWidth == 16, "GetIcon is 16 wide (%ld)", (long)bm.bmWidth);
            if (gi.hbmColor) DeleteObject(gi.hbmColor);
            if (gi.hbmMask) DeleteObject(gi.hbmMask);
        } else {
            CHK(0, "GetIconInfo on the image list icon");
        }
        clear(BLUE);
        DrawIconEx(mem, 0, 0, got, 16, 16, 0, NULL, DI_NORMAL);
        CHK(at(8, 8) == RGB(255, 255, 0), "GetIcon draws the image (%06lx)", at(8, 8));
        DestroyIcon(got);
        CHK(ImageList_GetIcon(il, 77, 0) == NULL, "GetIcon out of range");
        DestroyIcon(ic);
        DeleteObject(col);
        DeleteObject(msk);
    }

    /* overlay */
    CHK(ImageList_SetOverlayImage(il, 2, 1), "SetOverlayImage");
    clear(BLUE);
    ImageList_Draw(il, 0, mem, 0, 0, ILD_TRANSPARENT | INDEXTOOVERLAYMASK(1));
    CHK(at(12, 5) == GREEN && at(2, 5) == RGB(255, 255, 0), "overlay drawn over the image (%06lx %06lx)", at(12, 5), at(2, 5));

    /* GetImageInfo / GetImageRect */
    {
        IMAGEINFO inf;
        memset(&inf, 0, sizeof inf);
        CHK(ImageList_GetImageInfo(il, 1, &inf) && inf.hbmImage && inf.hbmMask, "GetImageInfo bitmaps");
        CHK(inf.rcImage.right - inf.rcImage.left == 16 && inf.rcImage.bottom - inf.rcImage.top == 16, "rcImage is 16x16");
        CHK(!ImageList_GetImageInfo(il, 99, &inf), "GetImageInfo out of range");
    }

    /* Duplicate / Copy / Merge */
    {
        HIMAGELIST d = ImageList_Duplicate(il);
        CHK(d && ImageList_GetImageCount(d) == ImageList_GetImageCount(il), "Duplicate");
        CHK(ImageList_Copy(d, 0, d, 1, ILCF_MOVE), "Copy");
        clear(BLUE);
        ImageList_Draw(d, 0, mem, 0, 0, ILD_TRANSPARENT);
        CHK(at(2, 2) == GREEN, "Copy moved image 1 over 0 (%06lx)", at(2, 2));
        HIMAGELIST m = ImageList_Merge(il, 1, il, 3, 4, 4);
        cx = cy = 0;
        CHK(m && ImageList_GetImageCount(m) == 1 && ImageList_GetIconSize(m, &cx, &cy) && cx == 20 && cy == 20,
            "Merge makes one 20x20 image (%dx%d)", cx, cy);
        if (m) {
            clear(BLUE);
            ImageList_Draw(m, 0, mem, 0, 0, ILD_TRANSPARENT);
            CHK(at(1, 1) == GREEN && at(8, 8) == RED, "Merge composes both (%06lx %06lx)", at(1, 1), at(8, 8));
            ImageList_Destroy(m);
        }
        ImageList_Destroy(d);
    }

    /* SetImageCount / Remove */
    CHK(ImageList_SetImageCount(il, 8) && ImageList_GetImageCount(il) == 8, "SetImageCount grows");
    CHK(ImageList_SetImageCount(il, 6) && ImageList_GetImageCount(il) == 6, "SetImageCount shrinks");
    CHK(ImageList_Remove(il, 0) && ImageList_GetImageCount(il) == 5, "Remove one");
    clear(BLUE);
    ImageList_Draw(il, 0, mem, 0, 0, ILD_TRANSPARENT);
    CHK(at(2, 2) == GREEN, "the next image moved down (%06lx)", at(2, 2));
    CHK(!ImageList_Remove(il, 40), "Remove out of range fails");
    CHK(ImageList_Remove(il, -1) && ImageList_GetImageCount(il) == 0, "Remove -1 removes all");
    CHK(!ImageList_Draw(il, 0, mem, 0, 0, 0), "Draw on an empty list fails");

    /* SetIconSize empties the list */
    ImageList_AddMasked(il, two, MAGENTA);
    CHK(ImageList_SetIconSize(il, 24, 24), "SetIconSize");
    CHK(ImageList_GetImageCount(il) == 0, "SetIconSize removes the images");
    cx = cy = 0;
    ImageList_GetIconSize(il, &cx, &cy);
    CHK(cx == 24 && cy == 24, "new size %dx%d", cx, cy);
    CHK(ImageList_AddMasked(il, two, MAGENTA) == 0 && ImageList_GetImageCount(il) == 1, "a 32-wide bitmap is one 24-wide cell");

    /* CLR_DEFAULT colour key = the top-left pixel; a list without ILC_MASK stays opaque */
    {
        HIMAGELIST k = ImageList_Create(16, 16, ILC_COLOR24 | ILC_MASK, 1, 1);
        ImageList_AddMasked(k, two, CLR_DEFAULT);
        clear(GREEN);
        ImageList_Draw(k, 0, mem, 0, 0, ILD_TRANSPARENT);
        CHK(at(1, 1) == GREEN && at(8, 8) == RED, "CLR_DEFAULT key (%06lx %06lx)", at(1, 1), at(8, 8));
        ImageList_Destroy(k);
        HIMAGELIST o = ImageList_Create(16, 16, ILC_COLOR24, 1, 1);
        ImageList_AddMasked(o, two, MAGENTA);
        clear(GREEN);
        ImageList_Draw(o, 0, mem, 0, 0, ILD_TRANSPARENT);
        CHK(at(1, 1) == BLACK && at(8, 8) == RED, "no ILC_MASK: the keyed pixels are black (%06lx %06lx)", at(1, 1), at(8, 8));
        ImageList_Destroy(o);
    }

    /* ImageList_LoadImage from a .bmp file, with a colour key */
    {
        char path[MAX_PATH];
        GetTempPathA(MAX_PATH, path);
        strcat(path, "il_probe.bmp");
        save_bmp(path);
        HIMAGELIST f = ImageList_LoadImageA(NULL, path, 16, 1, MAGENTA, IMAGE_BITMAP, LR_LOADFROMFILE | LR_CREATEDIBSECTION);
        CHK(f != NULL && ImageList_GetImageCount(f) == 2, "LoadImage from a file: two images (%d)", f ? ImageList_GetImageCount(f) : -1);
        if (f) {
            clear(GREEN);
            ImageList_Draw(f, 0, mem, 0, 0, ILD_TRANSPARENT);
            ImageList_Draw(f, 1, mem, 20, 0, ILD_TRANSPARENT);
            CHK(at(0, 0) == GREEN && at(8, 8) == BLUE && at(28, 8) == RGB(255, 255, 0),
                "file images and key (%06lx %06lx %06lx)", at(0, 0), at(8, 8), at(28, 8));
            ImageList_Destroy(f);
        }
        DeleteFileA(path);
    }

    /* a report-view list view draws the item's image from its small image list */
    {
        HWND lv = CreateWindowExW(0, WC_LISTVIEWW, L"", WS_POPUP | WS_VISIBLE | LVS_REPORT, 50, 50, 200, 120, NULL, NULL,
                                  GetModuleHandleW(NULL), NULL);
        HIMAGELIST sm = ImageList_Create(16, 16, ILC_COLOR32 | ILC_MASK, 1, 1);
        HBITMAP g = make_dib(16, 16, px_green);
        ImageList_Add(sm, g, NULL);
        SendMessageW(lv, LVM_SETIMAGELIST, LVSIL_SMALL, (LPARAM)sm);
        LVCOLUMNW c;
        memset(&c, 0, sizeof c);
        c.mask = LVCF_WIDTH | LVCF_TEXT;
        c.cx = 150;
        c.pszText = (LPWSTR)L"Name";
        SendMessageW(lv, LVM_INSERTCOLUMNW, 0, (LPARAM)&c);
        LVITEMW it;
        memset(&it, 0, sizeof it);
        it.mask = LVIF_TEXT | LVIF_IMAGE;
        it.pszText = (LPWSTR)L"item";
        it.iImage = 0;
        SendMessageW(lv, LVM_INSERTITEMW, 0, (LPARAM)&it);
        UpdateWindow(lv);
        RECT ir;
        ir.left = LVIR_BOUNDS;
        SendMessageW(lv, LVM_GETITEMRECT, 0, (LPARAM)&ir);
        CHK(ir.bottom - ir.top >= 16, "row is as high as the small icons (%ld)", ir.bottom - ir.top);
        HDC dc = GetDC(lv);
        int found = 0;
        for (int x = ir.left; x < ir.left + 24 && !found; x++)
            found = (GetPixel(dc, x, (ir.top + ir.bottom) / 2) & 0xFFFFFF) == GREEN;
        CHK(found, "the item's small icon is drawn");
        ReleaseDC(lv, dc);
        DestroyWindow(lv);
        ImageList_Destroy(sm);
        DeleteObject(g);
    }

    CHK(ImageList_Destroy(il), "Destroy");
    CHK(!ImageList_Destroy(NULL), "Destroy(NULL) fails");
    DeleteObject(two);
    DeleteDC(mem);
    DeleteObject(canvas);
    printf("comctl32_imagelist: %d failures\n", fails);
    return fails != 0;
}
