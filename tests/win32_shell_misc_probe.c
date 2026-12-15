/* See tests/win32_shell_misc.sh. Prints "ok <name>" / "FAIL <name>" and "done fails=N". */
#define COBJMACROS
#include <windows.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <shlobj.h>
#include <ole2.h>
#include <oleauto.h>
#include <commdlg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

/* the flat GDI+ entry points (its headers are C++) */
typedef struct {
    UINT32 version;
    void *callback;
    BOOL no_thread, no_codecs;
} startup_input;
int WINAPI GdiplusStartup(ULONG_PTR *, const startup_input *, void *);
void WINAPI GdiplusShutdown(ULONG_PTR);
int WINAPI GdipDeleteFont(void *);
int WINAPI GdipDeletePath(void *);
int WINAPI GdipDeleteMatrix(void *);
int WINAPI GdipDeletePen(void *);
int WINAPI GdipDeleteStringFormat(void *);

static int fails;
static void check(int cond, const char *name)
{
    printf("%s %s\n", cond ? "ok" : "FAIL", name);
    if (!cond)
        fails++;
}

static void test_paths(void)
{
    WCHAR w[MAX_PATH];
    wcscpy(w, L"C:\\dir");
    WCHAR *end = PathAddBackslashW(w);
    check(!wcscmp(w, L"C:\\dir\\") && end == w + 7, "add backslash");
    end = PathAddBackslashW(w);
    check(!wcscmp(w, L"C:\\dir\\") && end == w + 7, "add backslash twice");
    w[0] = 0;
    check(PathAddBackslashW(w) == w && !w[0], "add backslash empty");
    for (int i = 0; i < MAX_PATH - 1; i++)
        w[i] = 'a';
    w[MAX_PATH - 1] = 0;
    check(!PathAddBackslashW(w) && wcslen(w) == MAX_PATH - 1, "add backslash full buffer");
    char a[MAX_PATH] = "x";
    check(PathAddBackslashA(a) == a + 2 && !strcmp(a, "x\\"), "add backslash A");

    wcscpy(w, L"C:\\Program Files\\a.exe");
    PathQuoteSpacesW(w);
    check(!wcscmp(w, L"\"C:\\Program Files\\a.exe\""), "quote spaces");
    wcscpy(w, L"C:\\a.exe");
    PathQuoteSpacesW(w);
    check(!wcscmp(w, L"C:\\a.exe"), "quote without spaces");
    strcpy(a, "a b");
    PathQuoteSpacesA(a);
    check(!strcmp(a, "\"a b\""), "quote spaces A");

    HDC dc = CreateCompatibleDC(NULL);
    const WCHAR *full = L"C:\\first directory\\second directory\\third directory\\file.txt";
    SIZE whole, sz, name;
    GetTextExtentPoint32W(dc, full, (int)wcslen(full), &whole);
    GetTextExtentPoint32W(dc, L"...\\file.txt", 12, &name);
    wcscpy(w, full);
    check(PathCompactPathW(dc, w, whole.cx) && !wcscmp(w, full), "compact: fits unchanged");
    wcscpy(w, full);
    BOOL ok = PathCompactPathW(dc, w, whole.cx * 2 / 3);
    GetTextExtentPoint32W(dc, w, (int)wcslen(w), &sz);
    check(ok && sz.cx <= whole.cx * 2 / 3 && wcsstr(w, L"...\\file.txt") && !wcsncmp(w, L"C:\\", 3),
          "compact: middle replaced");
    wcscpy(w, full);
    check(PathCompactPathW(dc, w, name.cx) && !wcscmp(w, L"...\\file.txt"), "compact: name only");
    wcscpy(w, full);
    ok = PathCompactPathW(dc, w, name.cx * 2 / 3);
    GetTextExtentPoint32W(dc, w, (int)wcslen(w), &sz);
    check(!ok && sz.cx <= name.cx * 2 / 3 && !wcsncmp(w, L"...\\", 4) && !wcscmp(w + wcslen(w) - 3, L"..."),
          "compact: name cut");
    wcscpy(w, full);
    check(!PathCompactPathW(NULL, w, 1) && wcslen(w) < wcslen(full), "compact: NULL DC, no room");
    strcpy(a, "C:\\first directory\\second directory\\file.txt");
    check(PathCompactPathA(dc, a, name.cx) && !strcmp(a, "...\\file.txt"), "compact A");
    DeleteDC(dc);
}

static void test_file_info(void)
{
    SHFILEINFOW fi;
    CreateDirectoryW(L"info dir", NULL);
    HANDLE h = CreateFileW(L"info dir\\notes.txt", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    CloseHandle(h);
    DWORD_PTR r = SHGetFileInfoW(L"info dir\\notes.txt", 0, &fi, sizeof fi,
                                 SHGFI_DISPLAYNAME | SHGFI_TYPENAME | SHGFI_ATTRIBUTES);
    check(r && !wcscmp(fi.szDisplayName, L"notes.txt"), "file display name");
    check(!wcscmp(fi.szTypeName, L"Text Document"), "file type name");
    check((fi.dwAttributes & SFGAO_FILESYSTEM) && !(fi.dwAttributes & SFGAO_FOLDER), "file attributes");
    r = SHGetFileInfoW(L"info dir\\", 0, &fi, sizeof fi, SHGFI_DISPLAYNAME | SHGFI_TYPENAME | SHGFI_ATTRIBUTES);
    check(r && !wcscmp(fi.szDisplayName, L"info dir") && !wcscmp(fi.szTypeName, L"File folder") &&
              (fi.dwAttributes & SFGAO_FOLDER),
          "folder info");
    fi.dwAttributes = SFGAO_FOLDER;
    r = SHGetFileInfoW(L"info dir", 0, &fi, sizeof fi, SHGFI_ATTRIBUTES | SHGFI_ATTR_SPECIFIED);
    check(r && fi.dwAttributes == SFGAO_FOLDER, "specified attributes");
    check(!SHGetFileInfoW(L"no such file", 0, &fi, sizeof fi, SHGFI_DISPLAYNAME), "missing file");
    r = SHGetFileInfoW(L"ghost.xyz", FILE_ATTRIBUTE_NORMAL, &fi, sizeof fi,
                       SHGFI_USEFILEATTRIBUTES | SHGFI_TYPENAME | SHGFI_ICON | SHGFI_SMALLICON);
    check(r && !wcscmp(fi.szTypeName, L"XYZ File") && fi.hIcon, "by attributes with icon");
    ICONINFO ii;
    check(fi.hIcon && GetIconInfo(fi.hIcon, &ii) && DestroyIcon(fi.hIcon), "icon usable");
    HKEY k;
    check(!RegCreateKeyExW(HKEY_CLASSES_ROOT, L".awq", 0, NULL, 0, KEY_ALL_ACCESS, NULL, &k, NULL), "register .awq");
    RegSetValueExW(k, NULL, 0, REG_SZ, (const BYTE *)L"awqfile", 16);
    RegCloseKey(k);
    check(!RegCreateKeyExW(HKEY_CLASSES_ROOT, L"awqfile", 0, NULL, 0, KEY_ALL_ACCESS, NULL, &k, NULL),
          "register class");
    RegSetValueExW(k, NULL, 0, REG_SZ, (const BYTE *)L"Probe Data", 22);
    RegCloseKey(k);
    r = SHGetFileInfoW(L"a.awq", 0, &fi, sizeof fi, SHGFI_USEFILEATTRIBUTES | SHGFI_TYPENAME);
    check(r && !wcscmp(fi.szTypeName, L"Probe Data"), "registered type name");
    SHFILEINFOA fa;
    r = SHGetFileInfoA("info dir\\notes.txt", 0, &fa, sizeof fa, SHGFI_DISPLAYNAME | SHGFI_TYPENAME);
    check(r && !strcmp(fa.szDisplayName, "notes.txt") && !strcmp(fa.szTypeName, "Text Document"), "info A");
    check(LOWORD(SHGetFileInfoW(L"probe.exe", 0, NULL, 0, SHGFI_EXETYPE)) == 0x4550, "exe type");
    check(!SHGetFileInfoW(L"info dir\\notes.txt", 0, NULL, 0, SHGFI_EXETYPE), "exe type of a text file");
}

static HRESULT WINAPI qi_none(IUnknown *u, REFIID iid, void **out)
{
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI ref_one(IUnknown *u) { return 1; }
static IUnknownVtbl plain_vtbl = {qi_none, ref_one, ref_one};
static IUnknown plain = {&plain_vtbl};

static BOOL contained_value;
static HRESULT WINAPI run_set_contained(void *self, BOOL c)
{
    contained_value = c;
    return S_FALSE;
}
static void *run_vtbl[8];
static void *run_object = run_vtbl;
static HRESULT WINAPI qi_run(IUnknown *u, REFIID iid, void **out)
{
    *out = &run_object;
    return S_OK;
}
static IUnknownVtbl runnable_vtbl = {qi_run, ref_one, ref_one};
static IUnknown runnable = {&runnable_vtbl};

static void test_ole(void)
{
    static const CLSID none = {0x5e1f0c11, 0x1234, 0x4321, {1, 2, 3, 4, 5, 6, 7, 8}};
    OleInitialize(NULL);
    void *obj = &obj;
    HRESULT hr = OleCreate(&none, &IID_IUnknown, OLERENDER_NONE, NULL, NULL, NULL, &obj);
    check(hr == REGDB_E_CLASSNOTREG && !obj, "OleCreate unregistered class");
    check(OleSetContainedObject(&plain, TRUE) == S_OK, "contained: plain object");
    run_vtbl[0] = (void *)qi_none;
    run_vtbl[1] = run_vtbl[2] = (void *)ref_one;
    run_vtbl[7] = (void *)run_set_contained;
    check(OleSetContainedObject(&runnable, TRUE) == S_FALSE && contained_value == TRUE, "contained: runnable");
    DWORD effect = 99;
    hr = DoDragDrop((IDataObject *)&plain, (IDropSource *)&plain, DROPEFFECT_COPY, &effect);
    check(hr == DRAGDROP_S_CANCEL && effect == DROPEFFECT_NONE, "DoDragDrop cancelled");
    OleUninitialize();
}

static void test_dispatch(void)
{
    VARIANT args[2], out;
    DISPID named = 7;
    VariantInit(&args[0]);
    VariantInit(&args[1]);
    args[0].vt = VT_BSTR; /* the second argument: arguments are stored last first */
    args[0].bstrVal = SysAllocString(L"text");
    args[1].vt = VT_I2;
    args[1].iVal = 42;
    DISPPARAMS p = {args, &named, 2, 1};
    UINT err = 99;
    VariantInit(&out);
    check(DispGetParam(&p, 0, VT_I4, &out, &err) == S_OK && out.vt == VT_I4 && out.lVal == 42, "DispGetParam");
    VariantClear(&out);
    check(DispGetParam(&p, 7, VT_BSTR, &out, &err) == S_OK && !wcscmp(out.bstrVal, L"text"), "named parameter");
    VariantClear(&out);
    check(DispGetParam(&p, 1, VT_I4, &out, &err) == DISP_E_TYPEMISMATCH && err == 0, "type mismatch index");
    check(DispGetParam(&p, 5, VT_I4, &out, &err) == DISP_E_PARAMNOTFOUND, "parameter not found");
    VariantClear(&args[0]);
}

static void test_gdiplus(void)
{
    ULONG_PTR token = 0;
    startup_input in = {1, NULL, FALSE, FALSE};
    int obj = 0;
    GdiplusStartup(&token, &in, NULL);
    check(GdipDeleteFont(NULL) == 2 && GdipDeletePath(NULL) == 2 && GdipDeleteMatrix(NULL) == 2 &&
              GdipDeletePen(NULL) == 2 && GdipDeleteStringFormat(NULL) == 2,
          "gdiplus delete NULL");
    check(GdipDeleteFont(&obj) == 2 && GdipDeletePen(&obj) == 2, "gdiplus delete foreign pointer");
    GdiplusShutdown(token);
}

static void test_choose_font(void)
{
    LOGFONTW lf;
    CHOOSEFONTW cf;
    memset(&lf, 0, sizeof lf);
    memset(&cf, 0, sizeof cf);
    cf.lStructSize = sizeof cf;
    cf.lpLogFont = &lf;
    cf.Flags = CF_SCREENFONTS | CF_INITTOLOGFONTSTRUCT;
    wcscpy(lf.lfFaceName, L"CancelMe");
    check(!ChooseFontW(&cf) && CommDlgExtendedError() == 0 && !wcscmp(lf.lfFaceName, L"CancelMe"),
          "ChooseFontW cancelled");
    wcscpy(lf.lfFaceName, L"Sans");
    check(ChooseFontW(&cf) && !wcscmp(lf.lfFaceName, L"DejaVu Serif") && lf.lfWeight == FW_BOLD &&
              lf.lfItalic && lf.lfHeight == -24 && cf.iPointSize == 180,
          "ChooseFontW choice");
}

static void test_open_file_filter(void)
{
    wchar_t file[MAX_PATH] = L"";
    OPENFILENAMEW ofn;
    memset(&ofn, 0, sizeof ofn);
    ofn.lStructSize = sizeof ofn;
    ofn.lpstrFilter = L"Scripts\0*.bat;*.cmd\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    check(GetOpenFileNameW(&ofn) && wcsstr(file, L"picked.cmd"), "GetOpenFileNameW passes each filter pattern");
}

static void test_crt(void)
{
    int (*volatile pabs)(int) = abs;
    check(pabs(-5) == 5 && pabs(7) == 7 && pabs(0) == 0, "abs");
    wchar_t w[40];
    check(_itow(-123, w, 10) == w && !wcscmp(w, L"-123"), "_itow decimal");
    check(!wcscmp(_itow(-1, w, 16), L"ffffffff"), "_itow hex");
    check(!wcscmp(_itow(5, w, 2), L"101"), "_itow binary");
}

static void test_console(void)
{
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    const char *msg = "console-a ok\n";
    DWORD n = 0;
    fflush(stdout);
    BOOL ok = WriteConsoleA(out, msg, (DWORD)strlen(msg), &n, NULL);
    check(ok && n == strlen(msg), "WriteConsoleA");
    n = 99;
    check(!WriteConsoleA((HANDLE)(ULONG_PTR)0x7770, "x", 1, &n, NULL) && GetLastError() == ERROR_INVALID_HANDLE &&
              n == 0,
          "WriteConsoleA bad handle");
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    test_paths();
    test_file_info();
    test_ole();
    test_dispatch();
    test_gdiplus();
    test_choose_font();
    test_open_file_filter();
    test_crt();
    test_console();
    printf("done fails=%d\n", fails);
    return fails != 0;
}
