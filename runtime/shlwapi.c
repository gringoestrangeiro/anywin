/* anywin runtime - shlwapi path helpers: PathCanonicalizeW / A (and, below, PathFindFileName,
 * PathRemoveFileSpec, PathFileExists, StrStr, PathIsURL, SHDeleteKey, PathAddBackslash,
 * PathQuoteSpaces and PathCompactPath).
 *
 * Pure string work on Windows-style paths, as on Windows: '/' becomes '\', "." and empty
 * components disappear, ".." removes the component before it (and is dropped at a root, which it
 * cannot leave), a trailing "." or ".." leaves no trailing separator while an explicit trailing
 * '\' is kept after a real component.  The root is kept as it is: "X:\", "X:", "\", "\\server\share"
 * or "\\?\X:\".  A path with nothing left becomes "\", and "X:" alone becomes "X:\".  The result
 * buffer is MAX_PATH characters; a longer path fails with ERROR_INVALID_PARAMETER. */
#include "aw.h"

#define ERR_INVALID_PARAMETER 87

static WCHAR norm(WCHAR c) { return c == '/' ? '\\' : c; }

static int is_alpha(WCHAR c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

/* length of the root prefix of p (already normalised, n chars); *rooted: stops ".." from going up */
static size_t root_len(const WCHAR *p, size_t n)
{
    if (n >= 4 && p[0] == '\\' && p[1] == '\\' && p[2] == '?' && p[3] == '\\') {
        size_t r = 4;
        if (n >= 6 && is_alpha(p[4]) && p[5] == ':') {
            r = 6;
            if (n > 6 && p[6] == '\\')
                r = 7;
        }
        return r;
    }
    if (n >= 2 && p[0] == '\\' && p[1] == '\\') { /* \\server\share */
        size_t i = 2;
        int parts = 0;
        while (i < n && parts < 2) {
            while (i < n && p[i] != '\\')
                i++;
            parts++;
            if (parts < 2 && i < n)
                i++;
        }
        return i;
    }
    if (n >= 2 && is_alpha(p[0]) && p[1] == ':')
        return n > 2 && p[2] == '\\' ? 3 : 2;
    if (n >= 1 && p[0] == '\\')
        return 1;
    return 0;
}

API(shlwapi, BOOL, PathCanonicalizeW, (WCHAR *out, const WCHAR *path))
{
    if (!out || !path) {
        aw_set_last_error(ERR_INVALID_PARAMETER);
        return FALSE;
    }
    size_t n = aw_wcslen(path);
    if (n >= MAX_PATH) {
        out[0] = 0;
        aw_set_last_error(ERR_INVALID_PARAMETER);
        return FALSE;
    }
    WCHAR in[MAX_PATH];
    for (size_t i = 0; i <= n; i++)
        in[i] = norm(path[i]);
    WCHAR res[MAX_PATH + 2];
    size_t rl = root_len(in, n), w = 0;
    for (size_t i = 0; i < rl; i++)
        res[w++] = in[i];
    size_t base = w;                  /* ".." never removes anything before this */
    int drive_rel = rl == 2 && res[1] == ':'; /* "X:" with no separator: "X:name" stays drive relative */
    int trailing = n > rl && in[n - 1] == '\\';
    size_t marks[MAX_PATH];           /* res length before each kept component */
    int depth = 0;
    size_t i = rl;
    while (i < n) {
        while (i < n && in[i] == '\\')
            i++;
        size_t s = i;
        while (i < n && in[i] != '\\')
            i++;
        size_t cl = i - s;
        if (!cl)
            break;
        if (cl == 1 && in[s] == '.')
            continue;
        if (cl == 2 && in[s] == '.' && in[s + 1] == '.') {
            if (depth > 0)
                w = marks[--depth];
            continue;
        }
        marks[depth++] = w;
        if (w > 0 && res[w - 1] != '\\' && !(w == base && drive_rel))
            res[w++] = '\\';
        for (size_t k = 0; k < cl; k++)
            res[w++] = in[s + k];
    }
    if (depth == 0) {
        if (w == 0 || drive_rel) /* nothing left of a relative path, or a bare "X:" */
            res[w++] = '\\';
    } else if (trailing) {
        res[w++] = '\\';
    }
    res[w] = 0;
    memcpy(out, res, (w + 1) * sizeof(WCHAR));
    return TRUE;
}

API(shlwapi, BOOL, PathCanonicalizeA, (char *out, const char *path))
{
    if (!out || !path) {
        aw_set_last_error(ERR_INVALID_PARAMETER);
        return FALSE;
    }
    WCHAR *w = aw_u2w(path, -1);
    if (!w) {
        aw_set_last_error(8);
        return FALSE;
    }
    WCHAR r[MAX_PATH + 2];
    BOOL ok = __aw_shlwapi_PathCanonicalizeW(r, w);
    free(w);
    if (!ok) {
        out[0] = 0;
        return FALSE;
    }
    if (aw_w2u_buf(r, -1, NULL, 0) >= MAX_PATH) { /* the UTF-8 form does not fit in MAX_PATH */
        out[0] = 0;
        aw_set_last_error(122); /* ERROR_INSUFFICIENT_BUFFER */
        return FALSE;
    }
    aw_w2u_term(r, -1, out, MAX_PATH);
    return TRUE;
}

/* ---- SHDeleteKeyW: remove a registry subtree ------------------------------------------- */
#define ERR_SUCCESS 0
#define ERR_ACCESS_DENIED 5
#define ERR_INVALID_PARAMETER 87
#define ERR_BAD_PATHNAME 161
#define ERR_NO_MORE_ITEMS 259

extern LONG WINAPI __aw_advapi32_RegOpenKeyExW(HKEY, const WCHAR *, DWORD, DWORD, HKEY *);
extern LONG WINAPI __aw_advapi32_RegEnumKeyExW(HKEY, DWORD, WCHAR *, DWORD *, DWORD *, WCHAR *, DWORD *,
                                               FILETIME *);
extern LONG WINAPI __aw_advapi32_RegDeleteKeyW(HKEY, const WCHAR *);
extern LONG WINAPI __aw_advapi32_RegCloseKey(HKEY);

/* RegDeleteKey only removes a key with no subkeys, so the tree is removed depth first. */
static LONG delete_tree(HKEY root, const WCHAR *path, int depth)
{
    if (depth > 32)
        return ERR_ACCESS_DENIED;
    HKEY key = NULL;
    LONG rc = __aw_advapi32_RegOpenKeyExW(root, path, 0, 0x2001F /* KEY_READ | KEY_WRITE */, &key);
    if (rc != ERR_SUCCESS)
        return rc;
    for (;;) {
        WCHAR name[256];
        DWORD cch = (DWORD)(sizeof name / sizeof *name);
        rc = __aw_advapi32_RegEnumKeyExW(key, 0, name, &cch, NULL, NULL, NULL, NULL);
        if (rc == ERR_NO_MORE_ITEMS)
            break;
        if (rc != ERR_SUCCESS) {
            __aw_advapi32_RegCloseKey(key);
            return rc;
        }
        size_t pl = aw_wcslen(path), nl = aw_wcslen(name);
        if (pl + 1 + nl + 1 > MAX_PATH) {
            __aw_advapi32_RegCloseKey(key);
            return ERR_BAD_PATHNAME;
        }
        WCHAR joined[MAX_PATH + 2];
        memcpy(joined, path, pl * sizeof(WCHAR));
        if (pl && joined[pl - 1] != '\\')
            joined[pl++] = '\\';
        memcpy(joined + pl, name, (nl + 1) * sizeof(WCHAR));
        rc = delete_tree(root, joined, depth + 1);
        if (rc != ERR_SUCCESS) {
            __aw_advapi32_RegCloseKey(key);
            return rc;
        }
    }
    __aw_advapi32_RegCloseKey(key);
    return __aw_advapi32_RegDeleteKeyW(root, path);
}

API(shlwapi, LONG, SHDeleteKeyW, (HKEY root, const WCHAR *sub))
{
    if (!sub || !*sub) {
        aw_set_last_error(ERR_INVALID_PARAMETER);
        return ERR_INVALID_PARAMETER;
    }
    HKEY key = NULL;
    LONG rc = __aw_advapi32_RegOpenKeyExW(root, sub, 0, 0x2001F, &key);
    if (rc != ERR_SUCCESS)
        return rc;
    __aw_advapi32_RegCloseKey(key);
    rc = delete_tree(root, sub, 0);
    if (rc != ERR_SUCCESS)
        aw_set_last_error(rc);
    return rc;
}

/* ---- StrStr / PathIsURL ------------------------------------------------------------------
 * StrStrW is case-sensitive; StrStrIA folds ASCII letters only (the ANSI layer is UTF-8, so the
 * bytes of a non-ASCII character are compared as they are). A NULL argument gives NULL, and an empty
 * needle gives the start of the string, as strstr does. */

API(shlwapi, WCHAR *, StrStrW, (const WCHAR *first, const WCHAR *srch))
{
    if (!first || !srch)
        return NULL;
    size_t n = 0;
    while (srch[n])
        n++;
    if (!n)
        return (WCHAR *)first;
    for (const WCHAR *p = first; *p; p++) {
        size_t i = 0;
        while (i < n && p[i] && p[i] == srch[i])
            i++;
        if (i == n)
            return (WCHAR *)p;
    }
    return NULL;
}

static unsigned char ascii_lower(unsigned char c) { return c >= 'A' && c <= 'Z' ? (unsigned char)(c + 32) : c; }

API(shlwapi, char *, StrStrIA, (const char *first, const char *srch))
{
    if (!first || !srch)
        return NULL;
    size_t n = strlen(srch);
    if (!n)
        return (char *)first;
    for (const char *p = first; *p; p++) {
        size_t i = 0;
        while (i < n && p[i] && ascii_lower((unsigned char)p[i]) == ascii_lower((unsigned char)srch[i]))
            i++;
        if (i == n)
            return (char *)p;
    }
    return NULL;
}

/* PathIsURLA: "scheme:" where the scheme starts with a letter, has at least two characters of letters,
 * digits, '+', '-' or '.', and is followed by ':'. A drive ("C:\") has one letter and is not a URL. */
API(shlwapi, BOOL, PathIsURLA, (const char *path))
{
    if (!path)
        return FALSE;
    const char *p = path;
    unsigned char c = (unsigned char)*p;
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')))
        return FALSE;
    for (;;) {
        c = (unsigned char)*p;
        int letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        int scheme_char = letter || (c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.';
        if (!scheme_char)
            break;
        p++;
    }
    return p - path >= 2 && *p == ':';
}

/* ---- PathFindFileName / PathRemoveFileSpec / PathFileExists -------------------------------
 * PathFindFileName gives the character after the last '\', '/' or ':' that is followed by a
 * component (a trailing separator does not start one); with none, the whole string. A NULL path
 * gives NULL. PathRemoveFileSpec cuts the last component and the '\' before it, keeping the root
 * ("C:\", "\", "\\" of a UNC path); only '\' separates components there, as on Windows. It
 * returns whether the string changed. The ANSI forms work on bytes: '\', '/' and ':' never occur
 * inside a multi-byte UTF-8 character. */

#define PATH_FIND_FILE_NAME(T, p)                                                                         \
    do {                                                                                              \
        const T *last = (p);                                                                          \
        for (const T *q = (p); q && *q; q++)                                                          \
            if ((*q == '\\' || *q == '/' || *q == ':') && q[1] && q[1] != '\\' && q[1] != '/')        \
                last = q + 1;                                                                         \
        return (T *)last;                                                                             \
    } while (0)

API(shlwapi, WCHAR *, PathFindFileNameW, (const WCHAR *path)) { PATH_FIND_FILE_NAME(WCHAR, path); }
API(shlwapi, char *, PathFindFileNameA, (const char *path)) { PATH_FIND_FILE_NAME(char, path); }

#define PATH_REMOVE_FILE_SPEC(T, path)                                                                    \
    do {                                                                                              \
        if (!(path))                                                                                  \
            return FALSE;                                                                             \
        T *p = (path), *spec = (path);                                                                \
        if (*p == '\\')                                                                               \
            spec = ++p;                                                                               \
        if (*p == '\\')                                                                               \
            spec = ++p;                                                                               \
        while (*p) {                                                                                  \
            if (*p == '\\')                                                                           \
                spec = p;                                                                             \
            else if (*p == ':') {                                                                     \
                spec = ++p;                                                                           \
                if (*p == '\\')                                                                       \
                    spec++;                                                                           \
                if (!*p)                                                                              \
                    break;                                                                            \
            }                                                                                         \
            p++;                                                                                      \
        }                                                                                             \
        if (!*spec)                                                                                   \
            return FALSE;                                                                             \
        *spec = 0;                                                                                    \
        return TRUE;                                                                                  \
    } while (0)

API(shlwapi, BOOL, PathRemoveFileSpecW, (WCHAR *path)) { PATH_REMOVE_FILE_SPEC(WCHAR, path); }
API(shlwapi, BOOL, PathRemoveFileSpecA, (char *path)) { PATH_REMOVE_FILE_SPEC(char, path); }

extern DWORD WINAPI __aw_kernel32_GetFileAttributesW(const WCHAR *name);
extern DWORD WINAPI __aw_kernel32_GetFileAttributesA(const char *name);

API(shlwapi, BOOL, PathFileExistsW, (const WCHAR *path))
{
    return path && __aw_kernel32_GetFileAttributesW(path) != 0xFFFFFFFFu;
}

API(shlwapi, BOOL, PathFileExistsA, (const char *path))
{
    return path && __aw_kernel32_GetFileAttributesA(path) != 0xFFFFFFFFu;
}

/* ---- PathAddBackslash / PathQuoteSpaces ---------------------------------------------------
 * Both work in place on a MAX_PATH buffer and leave the string alone when the result would not fit.
 * PathAddBackslash returns the new terminator (NULL when it does not fit); an empty path stays empty. */
#define PATH_ADD_BACKSLASH(T, path)                                                                       \
    do {                                                                                              \
        if (!(path))                                                                                  \
            return NULL;                                                                              \
        size_t n = 0;                                                                                 \
        while (n < MAX_PATH && (path)[n])                                                             \
            n++;                                                                                      \
        if (n >= MAX_PATH)                                                                            \
            return NULL;                                                                              \
        if (n && (path)[n - 1] != '\\') {                                                             \
            if (n + 2 > MAX_PATH)                                                                     \
                return NULL;                                                                          \
            (path)[n++] = '\\';                                                                       \
            (path)[n] = 0;                                                                            \
        }                                                                                             \
        return (path) + n;                                                                            \
    } while (0)

API(shlwapi, WCHAR *, PathAddBackslashW, (WCHAR *path)) { PATH_ADD_BACKSLASH(WCHAR, path); }
API(shlwapi, char *, PathAddBackslashA, (char *path)) { PATH_ADD_BACKSLASH(char, path); }

#define PATH_QUOTE_SPACES(T, path)                                                                        \
    do {                                                                                              \
        if (!(path))                                                                                  \
            return FALSE;                                                                             \
        size_t n = 0;                                                                                 \
        int space = 0;                                                                                \
        for (; n < MAX_PATH && (path)[n]; n++)                                                        \
            space |= (path)[n] == ' ';                                                                \
        if (!space || n + 3 > MAX_PATH)                                                               \
            return FALSE;                                                                             \
        memmove((path) + 1, (path), n * sizeof(T));                                                   \
        (path)[0] = '"';                                                                              \
        (path)[n + 1] = '"';                                                                          \
        (path)[n + 2] = 0;                                                                            \
        return TRUE;                                                                                  \
    } while (0)

API(shlwapi, BOOL, PathQuoteSpacesW, (WCHAR *path)) { PATH_QUOTE_SPACES(WCHAR, path); }
API(shlwapi, BOOL, PathQuoteSpacesA, (char *path)) { PATH_QUOTE_SPACES(char, path); }

/* ---- PathCompactPath ----------------------------------------------------------------------
 * Shortens a path to dx pixels in the DC's font (the default font for a NULL DC) by replacing the end
 * of the directory part with "...", keeping the last component and the separator before it. When
 * "...\name" is still too wide the name is cut too and the result is FALSE. */
extern HDC WINAPI __aw_gdi32_CreateCompatibleDC(HDC hdc);
extern BOOL WINAPI __aw_gdi32_DeleteDC(HDC hdc);
extern BOOL WINAPI __aw_gdi32_GetTextExtentPoint32W(HDC hdc, LPCWSTR s, int c, SIZE *sz);

static int text_fits(HDC hdc, const WCHAR *s, size_t n, UINT dx)
{
    SIZE sz = {0, 0};
    return __aw_gdi32_GetTextExtentPoint32W(hdc, s, (int)n, &sz) && (UINT)sz.cx <= dx;
}

/* head (cut at a character boundary) + "..." + tail into out; the length, 0 if over MAX_PATH */
static size_t join_dots(WCHAR *out, const WCHAR *head, size_t nh, const WCHAR *tail, size_t nt)
{
    if (nh && head[nh - 1] >= 0xD800 && head[nh - 1] < 0xDC00) /* not half a surrogate pair */
        nh--;
    if (nh + 3 + nt >= MAX_PATH)
        return 0;
    memcpy(out, head, nh * sizeof(WCHAR));
    out[nh] = out[nh + 1] = out[nh + 2] = '.';
    memcpy(out + nh + 3, tail, nt * sizeof(WCHAR));
    out[nh + 3 + nt] = 0;
    return nh + 3 + nt;
}

static BOOL compact_path(HDC hdc, WCHAR *path, UINT dx)
{
    size_t n = aw_wcslen(path);
    if (n >= MAX_PATH)
        return FALSE;
    SIZE sz;
    if (!__aw_gdi32_GetTextExtentPoint32W(hdc, path, (int)n, &sz))
        return FALSE;
    if ((UINT)sz.cx <= dx)
        return TRUE;
    const WCHAR *name = __aw_shlwapi_PathFindFileNameW(path);
    if (name > path && (name[-1] == '\\' || name[-1] == '/'))
        name--;
    size_t dir = (size_t)(name - path), nn = n - dir, len;
    WCHAR out[MAX_PATH];
    for (size_t keep = dir; keep-- > 0;) {
        len = join_dots(out, path, keep, name, nn);
        if (len && text_fits(hdc, out, len, dx)) {
            memcpy(path, out, (len + 1) * sizeof(WCHAR));
            return TRUE;
        }
    }
    /* the last component alone is too wide: "...\na..." (or "na..." without a directory) */
    size_t skip = dir && (*name == '\\' || *name == '/') ? 1 : 0;
    size_t pre = dir ? join_dots(out, path, 0, name, skip) : 0;
    for (size_t keep = nn - skip;; keep--) {
        WCHAR cut[MAX_PATH];
        len = join_dots(cut, name + skip, keep, name, 0);
        if (len && pre + len < MAX_PATH) {
            memcpy(out + pre, cut, (len + 1) * sizeof(WCHAR));
            if (!keep || text_fits(hdc, out, pre + len, dx)) {
                memcpy(path, out, (pre + len + 1) * sizeof(WCHAR));
                return FALSE;
            }
        }
        if (!keep)
            return FALSE;
    }
}

API(shlwapi, BOOL, PathCompactPathW, (HDC hdc, WCHAR *path, UINT dx))
{
    if (!path)
        return FALSE;
    HDC own = hdc ? NULL : __aw_gdi32_CreateCompatibleDC(NULL);
    BOOL ok = compact_path(hdc ? hdc : own, path, dx);
    if (own)
        __aw_gdi32_DeleteDC(own);
    return ok;
}

API(shlwapi, BOOL, PathCompactPathA, (HDC hdc, char *path, UINT dx))
{
    if (!path || strlen(path) >= MAX_PATH)
        return FALSE;
    WCHAR w[MAX_PATH];
    w[aw_u2w_buf(path, -1, w, MAX_PATH - 1)] = 0;
    WCHAR before[MAX_PATH];
    memcpy(before, w, sizeof w);
    BOOL ok = __aw_shlwapi_PathCompactPathW(hdc, w, dx);
    if (memcmp(before, w, (aw_wcslen(w) + 1) * sizeof(WCHAR)) && aw_w2u_buf(w, -1, NULL, 0) < MAX_PATH)
        aw_w2u_term(w, -1, path, MAX_PATH);
    return ok;
}

/* Unlike PathFindFileName, extension scanning resets on a space or a
 * backslash only. Return a pointer into the original buffer, even when
 * there is no extension (in that case it points at the terminator). */
#define FIND_EXTENSION(T)                             \
    if (!path)                                        \
        return NULL;                                  \
    const T *dot = NULL;                              \
    for (; *path; path++) {                           \
        if (*path == '.')                            \
            dot = path;                               \
        else if (*path == '\\' || *path == ' ')       \
            dot = NULL;                               \
    }                                                 \
    return (T *)(dot ? dot : path)

API(shlwapi, char *, PathFindExtensionA, (const char *path)) { FIND_EXTENSION(char); }
API(shlwapi, WCHAR *, PathFindExtensionW, (const WCHAR *path)) { FIND_EXTENSION(WCHAR); }

API(shlwapi, void, PathRemoveExtensionA, (char *path))
{
    char *dot = __aw_shlwapi_PathFindExtensionA(path);
    if (dot && *dot)
        *dot = 0;
}

API(shlwapi, void, PathRemoveExtensionW, (WCHAR *path))
{
    WCHAR *dot = __aw_shlwapi_PathFindExtensionW(path);
    if (dot && *dot)
        *dot = 0;
}

/* The caller supplies the dot. Check length before changing the old
 * extension, and allow ext to refer to part of the same buffer. */
static BOOL set_extension_a(char *path, const char *ext, BOOL replace)
{
    char *dot = __aw_shlwapi_PathFindExtensionA(path);
    if (!dot || !ext || (!replace && *dot))
        return FALSE;
    size_t n = strlen(ext);
    if ((size_t)(dot - path) + n >= MAX_PATH)
        return FALSE;
    memmove(dot, ext, n + 1);
    return TRUE;
}

static BOOL set_extension_w(WCHAR *path, const WCHAR *ext, BOOL replace)
{
    WCHAR *dot = __aw_shlwapi_PathFindExtensionW(path);
    if (!dot || !ext || (!replace && *dot))
        return FALSE;
    size_t n = aw_wcslen(ext);
    if ((size_t)(dot - path) + n >= MAX_PATH)
        return FALSE;
    memmove(dot, ext, (n + 1) * sizeof(WCHAR));
    return TRUE;
}

API(shlwapi, BOOL, PathAddExtensionA, (char *path, const char *ext)) { return set_extension_a(path, ext, FALSE); }
API(shlwapi, BOOL, PathAddExtensionW, (WCHAR *path, const WCHAR *ext)) { return set_extension_w(path, ext, FALSE); }
API(shlwapi, BOOL, PathRenameExtensionA, (char *path, const char *ext)) { return set_extension_a(path, ext, TRUE); }
API(shlwapi, BOOL, PathRenameExtensionW, (WCHAR *path, const WCHAR *ext)) { return set_extension_w(path, ext, TRUE); }

API(shlwapi, void, PathStripPathA, (char *path))
{
    char *name = __aw_shlwapi_PathFindFileNameA(path);
    if (name != path)
        memmove(path, name, strlen(name) + 1);
}

API(shlwapi, void, PathStripPathW, (WCHAR *path))
{
    WCHAR *name = __aw_shlwapi_PathFindFileNameW(path);
    if (name != path)
        memmove(path, name, (aw_wcslen(name) + 1) * sizeof(WCHAR));
}

/* PathIsRelative tests for a colon regardless of the preceding character.
 * PathGetDriveNumber additionally requires a valid drive letter. */
API(shlwapi, BOOL, PathIsRelativeA, (const char *path))
{
    return !path || !*path || (*path != '\\' && path[1] != ':');
}

API(shlwapi, BOOL, PathIsRelativeW, (const WCHAR *path))
{
    return !path || !*path || (*path != '\\' && path[1] != ':');
}

API(shlwapi, int, PathGetDriveNumberA, (const char *path))
{
    return path && is_alpha(*path) && path[1] == ':' ? ascii_lower(*path) - 'a' : -1;
}

API(shlwapi, int, PathGetDriveNumberW, (const WCHAR *path))
{
    return path && is_alpha(*path) && path[1] == ':' ? ascii_lower(*path) - 'a' : -1;
}
