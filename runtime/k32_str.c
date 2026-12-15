/* kernel32: lstrlen, lstrcpy, lstrcat and lstrcmp families. Like the Windows versions they accept NULL
 * where the C library would fault: lstrlen of NULL is 0, copy and concatenation with a NULL operand
 * return NULL, and comparison orders NULL before every string. Comparison goes through CompareString
 * (k32_locale.c, stk_kernel.c): lstrcmp is CompareString(...) - 2, lstrcmpi adds NORM_IGNORECASE.
 * lstrcpyA and lstrcpynA live in k32_sysinfo.c. */
#include "aw.h"
#include "k32.h"

#define LOCALE_USER_DEFAULT 0x0400
#define NORM_IGNORECASE 0x00000001u

int WINAPI __aw_kernel32_CompareStringW(DWORD lcid, DWORD flags, const WCHAR *s1, int n1, const WCHAR *s2, int n2);
int WINAPI __aw_kernel32_CompareStringA(DWORD lcid, DWORD flags, const char *s1, int n1, const char *s2, int n2);

API(kernel32, int, lstrlenA, (const char *s))
{
    return s ? (int)strlen(s) : 0;
}

API(kernel32, int, lstrlen, (const char *s)) /* kernel32 also exports the unsuffixed name */
{
    return s ? (int)strlen(s) : 0;
}

API(kernel32, int, lstrlenW, (const WCHAR *s))
{
    return s ? (int)aw_wcslen(s) : 0;
}

API(kernel32, WCHAR *, lstrcpyW, (WCHAR *dst, const WCHAR *src))
{
    if (!dst || !src)
        return NULL;
    WCHAR *d = dst;
    while ((*d++ = *src++))
        ;
    return dst;
}

API(kernel32, char *, lstrcatA, (char *dst, const char *src))
{
    if (!dst || !src)
        return NULL;
    strcpy(dst + strlen(dst), src);
    return dst;
}

API(kernel32, WCHAR *, lstrcatW, (WCHAR *dst, const WCHAR *src))
{
    if (!dst || !src)
        return NULL;
    WCHAR *d = dst + aw_wcslen(dst);
    while ((*d++ = *src++))
        ;
    return dst;
}

static int cmp_a(const char *a, const char *b, DWORD flags)
{
    if (!a || !b)
        return a == b ? 0 : !a ? -1 : 1;
    int r = __aw_kernel32_CompareStringA(LOCALE_USER_DEFAULT, flags, a, -1, b, -1);
    return r ? r - 2 : 0;
}

static int cmp_w(const WCHAR *a, const WCHAR *b, DWORD flags)
{
    if (!a || !b)
        return a == b ? 0 : !a ? -1 : 1;
    int r = __aw_kernel32_CompareStringW(LOCALE_USER_DEFAULT, flags, a, -1, b, -1);
    return r ? r - 2 : 0;
}

API(kernel32, int, lstrcmpA, (const char *a, const char *b)) { return cmp_a(a, b, 0); }
API(kernel32, int, lstrcmpW, (const WCHAR *a, const WCHAR *b)) { return cmp_w(a, b, 0); }
API(kernel32, int, lstrcmpiA, (const char *a, const char *b)) { return cmp_a(a, b, NORM_IGNORECASE); }
API(kernel32, int, lstrcmpiW, (const WCHAR *a, const WCHAR *b)) { return cmp_w(a, b, NORM_IGNORECASE); }
