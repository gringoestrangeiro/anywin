#define _WIN32_WINNT 0x0601
/* Win32 gaps closed for Geometry Dash's startup: process tokens (TokenUser, SIDs),
 * RegGetValue, RtlGenRandom, CoCreateGuid, file times/attributes, SHCreateDirectoryEx,
 * time zones, the user profile directory, XInput ordinals and precise file times.
 * Console program; prints "ok ..." / "FAIL ..." per check. */
#include <windows.h>
#include <sddl.h>
#include <shlobj.h>
#include <userenv.h>
#include <xinput.h>
#include <time.h>
#include <stdio.h>
#include <string.h>

BOOLEAN WINAPI SystemFunction036(PVOID buf, ULONG len);

static int fails;
static void check(int ok, const char *what)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        fails++;
}

static void test_token(void)
{
    HANDLE tok = NULL;
    check(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok) && tok, "OpenProcessToken");

    DWORD need = 0;
    SetLastError(0);
    BOOL ok = GetTokenInformation(tok, TokenUser, NULL, 0, &need);
    check(!ok && GetLastError() == ERROR_INSUFFICIENT_BUFFER && need >= 16 + 8, "TokenUser size query -> 122");

    BYTE *buf = (BYTE *)LocalAlloc(LMEM_FIXED | LMEM_ZEROINIT, need);
    check(GetTokenInformation(tok, TokenUser, buf, need, &need), "TokenUser data");
    PSID sid = ((TOKEN_USER *)buf)->User.Sid;
    check(sid != NULL && IsValidSid(sid) && GetSidLengthRequired(((SID *)sid)->SubAuthorityCount) == GetLengthSid(sid),
          "TokenUser SID is valid");
    char *str = NULL;
    check(ConvertSidToStringSidA(sid, &str) && !strncmp(str, "S-1-5-", 6), "ConvertSidToStringSidA");
    WCHAR *wstr = NULL;
    check(ConvertSidToStringSidW(sid, &wstr) && wstr[0] == 'S' && wstr[1] == '-', "ConvertSidToStringSidW");
    LocalFree(str);
    LocalFree(wstr);
    LocalFree(buf);

    DWORD st_size = 0;
    check(!GetTokenInformation(tok, TokenStatistics, NULL, 0, &st_size) && st_size == 56, "TokenStatistics size");
    DWORD elev = 9;
    DWORD elev_size = 0;
    check(GetTokenInformation(tok, TokenElevation, &elev, sizeof elev, &elev_size) && elev <= 1, "TokenElevation");

    HANDLE thread_tok = (HANDLE)1;
    SetLastError(0);
    check(!OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, &thread_tok) && GetLastError() == 1008 &&
              thread_tok == NULL,
          "OpenThreadToken -> ERROR_NO_TOKEN");
    CloseHandle(tok);
}

static void test_regget(void)
{
    HKEY k = NULL;
    RegDeleteKeyA(HKEY_CURRENT_USER, "Software\\anywin_gaps2");
    check(RegCreateKeyA(HKEY_CURRENT_USER, "Software\\anywin_gaps2", &k) == 0 && k, "RegCreateKeyA");
    const char *hello = "hello";
    check(RegSetValueExA(k, "Str", 0, REG_SZ, (const BYTE *)hello, 6) == 0, "RegSetValueExA");
    DWORD dword = 42;
    check(RegSetValueExA(k, "Dword", 0, REG_DWORD, (const BYTE *)&dword, 4) == 0, "RegSetValueExA dword");

    char out[32];
    DWORD cb = sizeof out, type = 0;
    LONG r = RegGetValueA(HKEY_CURRENT_USER, "Software\\anywin_gaps2", "Str", RRF_RT_REG_SZ, &type, out, &cb);
    check(r == 0 && type == REG_SZ && cb == 6 && !strcmp(out, "hello"), "RegGetValueA string");

    cb = sizeof out;
    type = 0;
    r = RegGetValueA(HKEY_CURRENT_USER, "Software\\anywin_gaps2", "Dword", RRF_RT_REG_SZ, &type, out, &cb);
    check(r == ERROR_FILE_NOT_FOUND, "RegGetValueA type filter");

    WCHAR *sub = L"Software\\anywin_gaps2", *val = L"Str";
    WCHAR wout[32];
    cb = sizeof wout;
    type = 0;
    r = RegGetValueW(HKEY_CURRENT_USER, sub, val, RRF_RT_REG_SZ, &type, wout, &cb);
    check(r == 0 && wout[0] == L'h' && wout[4] == L'o', "RegGetValueW string");

    cb = sizeof out;
    r = RegGetValueA(HKEY_CURRENT_USER, "Software\\anywin_gaps2", "Missing", 0, &type, out, &cb);
    check(r == ERROR_FILE_NOT_FOUND, "RegGetValueA missing value");

    RegCloseKey(k);
    RegDeleteKeyA(HKEY_CURRENT_USER, "Software\\anywin_gaps2");
}

static void test_random_guid(void)
{
    BYTE a[32] = {0}, b[32] = {0};
    check(SystemFunction036(a, sizeof a) && memcmp(a, b, sizeof a) != 0, "SystemFunction036 fills the buffer");
    int nonzero = 0;
    for (int i = 0; i < (int)sizeof a; i++)
        nonzero += a[i] != 0;
    check(nonzero > 24, "SystemFunction036 output looks random");

    GUID g1, g2;
    check(CoCreateGuid(&g1) == S_OK && CoCreateGuid(&g2) == S_OK, "CoCreateGuid");
    check(g1.Data3 >> 12 == 4 && (g1.Data4[0] & 0xC0) == 0x80, "CoCreateGuid version and variant"); /* {xxxxxxxx-xxxx-4xxx-[89ab]xxx-...} */
    check(memcmp(&g1, &g2, sizeof g1) != 0, "CoCreateGuid two calls differ");
}

static void test_files_time(void)
{
    DeleteFileA("gaps2_file.txt");
    HANDLE f = CreateFileA("gaps2_file.txt", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        DWORD w;
        WriteFile(f, "x", 1, &w, NULL);
        CloseHandle(f);
    }
    check(SetFileAttributesA("gaps2_file.txt", FILE_ATTRIBUTE_READONLY), "SetFileAttributesA readonly");
    DWORD at = GetFileAttributesA("gaps2_file.txt");
    check(at != INVALID_FILE_ATTRIBUTES && (at & FILE_ATTRIBUTE_READONLY), "read-only visible again");
    check(SetFileAttributesA("gaps2_file.txt", FILE_ATTRIBUTE_NORMAL), "SetFileAttributesA normal");
    DeleteFileA("gaps2_file.txt");

    FILETIME now1, now2, now3;
    GetSystemTimeAsFileTime(&now1);
    GetSystemTimePreciseAsFileTime(&now2);
    GetSystemTimeAsFileTime(&now3);
    ULONGLONG v1 = ((ULONGLONG)now1.dwHighDateTime << 32) | now1.dwLowDateTime;
    ULONGLONG v2 = ((ULONGLONG)now2.dwHighDateTime << 32) | now2.dwLowDateTime;
    ULONGLONG v3 = ((ULONGLONG)now3.dwHighDateTime << 32) | now3.dwLowDateTime;
    check(v1 > 0 && v1 <= v2 && v2 <= v3, "precise file time between two wall clock reads");
    check(CompareFileTime(&now1, &now3) <= 0 && CompareFileTime(&now3, &now1) >= 0, "CompareFileTime");
}

static void test_dirs(void)
{
    SHCreateDirectoryExA(NULL, "gaps2_a", NULL);
    RemoveDirectoryA("gaps2_a");
    int r = SHCreateDirectoryExA(NULL, "gaps2_a\\b\\c", NULL);
    check(r == 0 && GetFileAttributesA("gaps2_a\\b\\c") != INVALID_FILE_ATTRIBUTES, "SHCreateDirectoryExA nested");
    check(SHCreateDirectoryExA(NULL, "gaps2_a\\b\\c", NULL) == 0, "SHCreateDirectoryExA existing is success");
    RemoveDirectoryA("gaps2_a\\b\\c");
    RemoveDirectoryA("gaps2_a\\b");
    RemoveDirectoryA("gaps2_a");
}

static void test_timezone(void)
{
    DYNAMIC_TIME_ZONE_INFORMATION dtzi;
    DWORD r = GetDynamicTimeZoneInformation(&dtzi);
    check(r != TIME_ZONE_ID_INVALID, "GetDynamicTimeZoneInformation returns");
    check(dtzi.Bias > -24 * 60 && dtzi.Bias < 24 * 60, "time zone bias is sane");

    SYSTEMTIME utc = {2024, 1, 0, 2, 3, 4, 5, 0}, local;
    memset(&local, 0, sizeof local);
    check(SystemTimeToTzSpecificLocalTime(NULL, &utc, &local) && local.wYear == 2024 && local.wMonth == 1 &&
              local.wDay == 2 && local.wHour <= 23,
          "SystemTimeToTzSpecificLocalTime");
}

static void test_profile(void)
{
    WCHAR buf[512];
    DWORD n = 0;
    SetLastError(0);
    check(!GetUserProfileDirectoryW(NULL, NULL, &n) && GetLastError() == ERROR_INSUFFICIENT_BUFFER && n > 1,
          "GetUserProfileDirectoryW size query");
    n = 512;
    check(GetUserProfileDirectoryW(NULL, buf, &n) && n > 1 && buf[0] && buf[n - 1] == 0,
          "GetUserProfileDirectoryW path");
}

static void test_xinput(void)
{
    HMODULE h = LoadLibraryA("xinput1_4.dll");
    check(h != NULL, "LoadLibrary xinput1_4");
    if (!h)
        return;
    XINPUT_STATE st;
    memset(&st, 0, sizeof st);
    DWORD status = XInputGetState(0, &st);
    check(status == ERROR_SUCCESS || status == ERROR_DEVICE_NOT_CONNECTED, "XInputGetState by name");
    typedef DWORD(WINAPI * getstate_t)(DWORD, XINPUT_STATE *);
    typedef DWORD(WINAPI * setstate_t)(DWORD, XINPUT_VIBRATION *);
    getstate_t f2 = (getstate_t)GetProcAddress(h, (LPCSTR)2);
    setstate_t f3 = (setstate_t)GetProcAddress(h, (LPCSTR)3);
    XINPUT_VIBRATION vib;
    memset(&vib, 0, sizeof vib);
    check(f2 && f2(0, &st) == status, "XInputGetState by ordinal 2");
    check(f3 && f3(0, &vib) == status, "XInputSetState by ordinal 3");
    FreeLibrary(h);
}

int main(void)
{
    test_token();
    test_regget();
    test_random_guid();
    test_files_time();
    test_dirs();
    test_timezone();
    test_profile();
    test_xinput();
    printf("win32_gaps2: %s\n", fails ? "FAILED" : "ok");
    return fails ? 1 : 0;
}
