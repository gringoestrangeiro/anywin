/* MultiByteToWideChar / WideCharToMultiByte with single-byte code pages: 1252 (what GetACP reports),
 * 437 (GetOEMCP), 1251, 850, 28591 and 20127; undefined bytes, MB_ERR_INVALID_CHARS, the default
 * character and the size rules.  Console program; prints "ok ..." / "FAIL ..." per check. */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

static int fails;
static void check(int ok, const char *what)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        fails++;
}

int main(void)
{
    WCHAR w[32];
    char a[32];
    BOOL used;
    /* 1252: "caf\xe9 \x80" = "café €" */
    int n = MultiByteToWideChar(GetACP(), 0, "caf\xe9 \x80", -1, w, 32);
    check(GetACP() == 1252, "GetACP() == 1252");
    check(n == 7 && !wcscmp(w, L"caf\x00e9 \x20ac"), "MultiByteToWideChar(GetACP()) decodes 1252");
    check(MultiByteToWideChar(1252, 0, "abc\x99", 4, NULL, 0) == 4, "size query counts one unit per byte");
    check(MultiByteToWideChar(1252, 0, "abc\x99", 4, w, 2) == 0 && GetLastError() == ERROR_INSUFFICIENT_BUFFER,
          "short buffer -> ERROR_INSUFFICIENT_BUFFER");
    check(MultiByteToWideChar(1252, 0, "\x81", 1, w, 32) == 1 && w[0] == 0x81, "undefined 1252 byte maps to itself");
    check(MultiByteToWideChar(1252, MB_ERR_INVALID_CHARS, "\x81", 1, w, 32) == 0 &&
              GetLastError() == ERROR_NO_UNICODE_TRANSLATION,
          "MB_ERR_INVALID_CHARS rejects it");
    used = FALSE;
    n = WideCharToMultiByte(1252, 0, L"caf\x00e9 \x20ac \x4e2d", -1, a, 32, NULL, &used);
    check(n == 9 && !strcmp(a, "caf\xe9 \x80 ?") && used, "WideCharToMultiByte(1252) with the default character");
    used = TRUE;
    check(WideCharToMultiByte(1252, 0, L"plain", -1, a, 32, NULL, &used) == 6 && !used, "nothing unmapped -> used FALSE");
    check(WideCharToMultiByte(1252, 0, L"x\x4e2d", 2, a, 32, "#", NULL) == 2 && a[1] == '#', "lpDefaultChar");
    check(WideCharToMultiByte(1252, 0, L"abcd", 4, NULL, 0, NULL, NULL) == 4, "size query");
    check(WideCharToMultiByte(1252, 0, L"abcd", 4, a, 2, NULL, NULL) == 0 && GetLastError() == ERROR_INSUFFICIENT_BUFFER,
          "short buffer");

    /* 437 (GetOEMCP): box drawing */
    check(GetOEMCP() == 437, "GetOEMCP() == 437");
    check(MultiByteToWideChar(GetOEMCP(), 0, "\xc9\xcd\xbb", 3, w, 32) == 3 && w[0] == 0x2554 && w[1] == 0x2550 &&
              w[2] == 0x2557,
          "437 box drawing");
    check(WideCharToMultiByte(437, 0, L"\x2554\x00e9", 2, a, 32, NULL, NULL) == 2 && (unsigned char)a[0] == 0xc9 &&
              (unsigned char)a[1] == 0x82,
          "437 back to bytes");
    /* 1251: Cyrillic */
    check(MultiByteToWideChar(1251, 0, "\xcf\xf0\xe8", 3, w, 32) == 3 && w[0] == 0x041f && w[1] == 0x0440 &&
              w[2] == 0x0438,
          "1251 Cyrillic");
    check(WideCharToMultiByte(1251, 0, L"\x041f", 1, a, 32, NULL, NULL) == 1 && (unsigned char)a[0] == 0xcf,
          "1251 back to bytes");
    check(MultiByteToWideChar(850, 0, "\x9b", 1, w, 32) == 1 && w[0] == 0x00f8, "850");
    check(MultiByteToWideChar(28591, 0, "\xff\xa0", 2, w, 32) == 2 && w[0] == 0xff && w[1] == 0xa0, "28591 Latin-1");
    used = FALSE;
    check(WideCharToMultiByte(28591, 0, L"\x00ff\x0100", 2, a, 32, NULL, &used) == 2 && (unsigned char)a[0] == 0xff &&
              a[1] == '?' && used,
          "28591 back to bytes");
    check(MultiByteToWideChar(20127, MB_ERR_INVALID_CHARS, "a\xe9", 2, w, 32) == 0, "20127 rejects bytes above 0x7F");
    check(WideCharToMultiByte(20127, 0, L"a\x00e9", 2, a, 32, NULL, NULL) == 2 && a[1] == '?', "20127 default character");

    /* UTF-8 names keep working, and an unknown code page is still refused */
    check(MultiByteToWideChar(CP_UTF8, 0, "\xc3\xa9", -1, w, 32) == 2 && w[0] == 0xe9, "CP_UTF8 unchanged");
    check(MultiByteToWideChar(CP_ACP, 0, "\xc3\xa9", -1, w, 32) == 2 && w[0] == 0xe9, "CP_ACP stays UTF-8");
    check(MultiByteToWideChar(12345, 0, "a", 1, w, 32) == 0 && GetLastError() == ERROR_INVALID_PARAMETER,
          "unknown code page -> ERROR_INVALID_PARAMETER");

    if (fails)
        return 1;
    printf("k32_codepage: ok\n");
    return 0;
}
