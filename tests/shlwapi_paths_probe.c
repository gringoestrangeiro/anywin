#include <windows.h>
#include <shlwapi.h>
#include <stdio.h>

static int fails;
#define CHECK(expr) do { if (expr) printf("ok %s\n", #expr); \
    else { printf("FAIL line %d: %s\n", __LINE__, #expr); fails++; } } while (0)

int main(void)
{
    char a[MAX_PATH] = "C:\\parent.dir\\file.tar.gz";
    WCHAR w[MAX_PATH] = L"D:\\parent.dir\\\u03bb.tar.gz";
    CHECK(PathFindExtensionA(a) == a + strlen(a) - 3);
    CHECK(PathFindExtensionW(w) == w + lstrlenW(w) - 3);
    CHECK(!PathAddExtensionA(a, ".zip") && !strcmp(a, "C:\\parent.dir\\file.tar.gz"));
    CHECK(!PathAddExtensionW(w, L".zip") && !lstrcmpW(w, L"D:\\parent.dir\\\u03bb.tar.gz"));
    PathStripPathA(a);
    PathStripPathW(w);
    CHECK(!strcmp(a, "file.tar.gz"));
    CHECK(!lstrcmpW(w, L"\u03bb.tar.gz"));
    PathRemoveExtensionA(a);
    PathRemoveExtensionW(w);
    CHECK(!strcmp(a, "file.tar"));
    CHECK(!lstrcmpW(w, L"\u03bb.tar"));
    CHECK(PathRenameExtensionA(a, ".zip") && !strcmp(a, "file.zip"));
    CHECK(PathRenameExtensionW(w, L".zip") && !lstrcmpW(w, L"\u03bb.zip"));
    strcpy(a, "dir.ext\\file");
    lstrcpyW(w, L"file.ext copy");
    CHECK(PathFindExtensionA(a) == a + strlen(a));
    CHECK(PathFindExtensionW(w) == w + lstrlenW(w));
    CHECK(PathAddExtensionA(a, ".c") && !strcmp(a, "dir.ext\\file.c"));
    CHECK(PathAddExtensionW(w, L"txt") && !lstrcmpW(w, L"file.ext copytxt"));
    strcpy(a, ".hidden");
    lstrcpyW(w, L"x.");
    CHECK(PathFindExtensionA(a) == a);
    CHECK(PathFindExtensionW(w) == w + 1);
    for (int i = 0; i < MAX_PATH - 3; i++)
        a[i] = w[i] = 'a';
    a[MAX_PATH - 3] = w[MAX_PATH - 3] = 0;
    CHECK(PathAddExtensionA(a, ".x") && strlen(a) == MAX_PATH - 1);
    CHECK(PathAddExtensionW(w, L".x") && lstrlenW(w) == MAX_PATH - 1);
    CHECK(!PathRenameExtensionA(a, ".long") && !strcmp(a + MAX_PATH - 3, ".x"));
    CHECK(!PathRenameExtensionW(w, L".long") && !lstrcmpW(w + MAX_PATH - 3, L".x"));
    CHECK(PathIsRelativeA("file") && !PathIsRelativeA("C:file"));
    CHECK(PathIsRelativeW(L"") && !PathIsRelativeW(L"\\file"));
    CHECK(PathGetDriveNumberA("a:file") == 0 && PathGetDriveNumberA("1:") == -1);
    CHECK(PathGetDriveNumberW(L"Z:\\") == 25 && PathGetDriveNumberW(L"\\\\server") == -1);
    printf("done fails=%d\n", fails);
    return fails != 0;
}
