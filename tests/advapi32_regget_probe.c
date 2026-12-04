/* RegGetValueW / RegGetValueA: REG_EXPAND_SZ is expanded and returned as REG_SZ unless
 * RRF_NOEXPAND, RRF_RT_REG_EXPAND_SZ needs RRF_NOEXPAND (outside RRF_RT_ANY), a type outside the mask is
 * ERROR_UNSUPPORTED_TYPE, strings come back NUL-terminated, RRF_ZEROONFAILURE clears the buffer and
 * the usual size rules hold.  Console program; prints "ok ..." / "FAIL ..." per check. */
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

#define KEY L"Software\\anywin_regget"

int main(void)
{
    HKEY k;
    SetEnvironmentVariableW(L"AW_REGGET", L"hello");
    check(RegCreateKeyExW(HKEY_CURRENT_USER, KEY, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &k, NULL) == 0, "RegCreateKeyEx");
    static const WCHAR ex[] = L"%AW_REGGET%\\x";
    RegSetValueExW(k, L"ex", 0, REG_EXPAND_SZ, (const BYTE *)ex, sizeof ex);
    DWORD d = 42;
    RegSetValueExW(k, L"num", 0, REG_DWORD, (const BYTE *)&d, 4);
    RegSetValueExW(k, L"raw", 0, REG_SZ, (const BYTE *)L"abc", 3 * sizeof(WCHAR)); /* no terminator */

    WCHAR w[64];
    DWORD t = 0, cb = sizeof w;
    LONG r = RegGetValueW(HKEY_CURRENT_USER, KEY, L"ex", RRF_RT_REG_SZ, &t, w, &cb);
    check(r == 0 && t == REG_SZ && !wcscmp(w, L"hello\\x") && cb == sizeof L"hello\\x",
          "REG_EXPAND_SZ under RRF_RT_REG_SZ is expanded and reported as REG_SZ");
    cb = 0;
    check(RegGetValueW(k, NULL, L"ex", RRF_RT_REG_SZ, NULL, NULL, &cb) == 0 && cb == sizeof L"hello\\x",
          "size query gives the expanded size");
    cb = 4;
    check(RegGetValueW(k, NULL, L"ex", RRF_RT_REG_SZ, NULL, w, &cb) == ERROR_MORE_DATA && cb == sizeof L"hello\\x",
          "short buffer -> ERROR_MORE_DATA and the needed size");
    cb = sizeof w;
    check(RegGetValueW(k, NULL, L"ex", RRF_RT_REG_EXPAND_SZ, &t, w, &cb) == ERROR_INVALID_PARAMETER,
          "RRF_RT_REG_EXPAND_SZ without RRF_NOEXPAND -> ERROR_INVALID_PARAMETER");
    cb = sizeof w;
    check(RegGetValueW(k, NULL, L"ex", RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND, &t, w, &cb) == 0 && t == REG_EXPAND_SZ &&
              !wcscmp(w, ex),
          "RRF_NOEXPAND returns the raw REG_EXPAND_SZ");
    cb = sizeof w;
    check(RegGetValueW(k, NULL, L"ex", RRF_RT_REG_SZ | RRF_NOEXPAND, &t, w, &cb) == ERROR_UNSUPPORTED_TYPE,
          "unexpanded REG_EXPAND_SZ under RRF_RT_REG_SZ -> ERROR_UNSUPPORTED_TYPE");

    memset(w, 0x55, sizeof w);
    cb = sizeof w;
    check(RegGetValueW(k, NULL, L"num", RRF_RT_REG_SZ | RRF_ZEROONFAILURE, &t, w, &cb) == ERROR_UNSUPPORTED_TYPE &&
              w[0] == 0 && w[31] == 0,
          "REG_DWORD under RRF_RT_REG_SZ -> ERROR_UNSUPPORTED_TYPE, RRF_ZEROONFAILURE clears");
    DWORD got = 0;
    cb = sizeof got;
    check(RegGetValueW(k, NULL, L"num", RRF_RT_REG_DWORD, &t, &got, &cb) == 0 && got == 42 && t == REG_DWORD,
          "REG_DWORD under RRF_RT_REG_DWORD");
    cb = sizeof got;
    check(RegGetValueW(k, NULL, L"num", 0, &t, &got, &cb) == ERROR_UNSUPPORTED_TYPE,
          "no RRF_RT_* type -> ERROR_UNSUPPORTED_TYPE");
    cb = sizeof w;
    check(RegGetValueW(k, NULL, L"ex", RRF_RT_ANY, &t, w, &cb) == 0 && t == REG_SZ && !wcscmp(w, L"hello\\x"),
          "RRF_RT_ANY expands too");
    cb = sizeof w;
    check(RegGetValueW(k, NULL, L"ex", RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, &t, w, &cb) == ERROR_INVALID_PARAMETER,
          "RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ without RRF_NOEXPAND -> ERROR_INVALID_PARAMETER");
    BYTE bin[3] = {1, 2, 3};
    RegSetValueExW(k, L"bin", 0, REG_BINARY, bin, 3);
    cb = sizeof got;
    check(RegGetValueW(k, NULL, L"bin", RRF_RT_DWORD, &t, &got, &cb) == ERROR_DATATYPE_MISMATCH,
          "3-byte REG_BINARY as RRF_RT_DWORD -> ERROR_DATATYPE_MISMATCH");

    memset(w, 0x55, sizeof w);
    cb = sizeof w;
    check(RegGetValueW(k, NULL, L"raw", RRF_RT_REG_SZ, &t, w, &cb) == 0 && !wcscmp(w, L"abc") && cb == 4 * sizeof(WCHAR),
          "a REG_SZ stored without terminator comes back NUL-terminated");

    char a[64];
    cb = sizeof a;
    check(RegGetValueA(HKEY_CURRENT_USER, "Software\\anywin_regget", "ex", RRF_RT_REG_SZ, &t, a, &cb) == 0 &&
              t == REG_SZ && !strcmp(a, "hello\\x") && cb == sizeof "hello\\x",
          "RegGetValueA expands too");
    cb = sizeof a;
    check(RegGetValueA(k, NULL, "missing", RRF_RT_ANY, &t, a, &cb) == ERROR_FILE_NOT_FOUND, "missing value");

    RegCloseKey(k);
    RegDeleteKeyW(HKEY_CURRENT_USER, KEY);
    if (fails)
        return 1;
    printf("advapi32_regget: ok\n");
    return 0;
}
