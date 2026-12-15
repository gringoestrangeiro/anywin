/* anywin runtime - shell32: CommandLineToArgvW, SHGetFolderPathA, SHCreateDirectoryEx and
 * SHGetFileInfo. */
#include "user32_int.h"

#define ERR_INVALID_PARAMETER 87
#define ERR_NOT_ENOUGH_MEMORY 8

HLOCAL WINAPI __aw_kernel32_LocalAlloc(DWORD flags, SIZE_T bytes);
DWORD WINAPI __aw_kernel32_GetModuleFileNameW(HMODULE h, WCHAR *buf, DWORD n);
HRESULT WINAPI __aw_shell32_SHGetFolderPathW(HWND hwnd, int csidl, HANDLE token, DWORD flags, WCHAR *path);

static int is_ws(WCHAR c) { return c == ' ' || c == '\t'; }

/* Windows' argument splitting (the rules of the C runtime since VS 2008, which CommandLineToArgvW
 * follows), except that the first argument is the program name and takes no backslash or "" rules:
 *   - the program name is up to the next quote when it starts with one, else up to the first blank;
 *   - 2n backslashes followed by a quote give n backslashes and the quote toggles quoting; 2n+1 give
 *     n backslashes and a literal quote; backslashes not before a quote are literal;
 *   - inside quotes, "" gives one literal quote and quoting continues;
 *   - blanks outside quotes separate arguments.
 * The result is one LocalAlloc block: the pointer array (NULL terminated) then the strings, to be
 * released with one LocalFree.  An empty command line gives the program's own path as argv[0]. */
API(shell32, WCHAR **, CommandLineToArgvW, (const WCHAR *cmd, int *pargc))
{
    if (!cmd) {
        aw_set_last_error(ERR_INVALID_PARAMETER);
        return NULL;
    }
    size_t len = aw_wcslen(cmd);
    WCHAR exe[MAX_PATH + 1];
    if (!*cmd) {
        DWORD n = __aw_kernel32_GetModuleFileNameW(NULL, exe, MAX_PATH);
        exe[n < MAX_PATH ? n : MAX_PATH] = 0;
        cmd = exe;
        len = aw_wcslen(exe);
        /* the path is a single argument: quote it so that blanks in it do not split it */
        WCHAR *q = malloc((len + 3) * sizeof(WCHAR));
        if (!q) {
            aw_set_last_error(ERR_NOT_ENOUGH_MEMORY);
            return NULL;
        }
        q[0] = '"';
        memcpy(q + 1, exe, len * sizeof(WCHAR));
        q[len + 1] = '"';
        q[len + 2] = 0;
        WCHAR **r = __aw_shell32_CommandLineToArgvW(q, pargc);
        free(q);
        return r;
    }
    /* worst case: every character is an argument of its own */
    size_t maxargs = len / 2 + 2;
    WCHAR *pool = malloc((len + maxargs + 2) * sizeof(WCHAR));
    size_t *off = malloc((maxargs + 1) * sizeof(size_t));
    if (!pool || !off) {
        free(pool);
        free(off);
        aw_set_last_error(ERR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    size_t np = 0;
    int argc = 0;
    const WCHAR *s = cmd;
    /* argument 0 */
    off[argc++] = np;
    if (*s == '"') {
        s++;
        while (*s && *s != '"')
            pool[np++] = *s++;
        if (*s == '"')
            s++;
    } else {
        while (*s && !is_ws(*s))
            pool[np++] = *s++;
    }
    pool[np++] = 0;
    while (is_ws(*s))
        s++;
    /* the others */
    while (*s) {
        off[argc++] = np;
        int inq = 0;
        while (*s && (inq || !is_ws(*s))) {
            if (*s == '\\') {
                size_t n = 0;
                while (s[n] == '\\')
                    n++;
                if (s[n] == '"') {
                    for (size_t i = 0; i < n / 2; i++)
                        pool[np++] = '\\';
                    if (n & 1) {
                        pool[np++] = '"';
                        s += n + 1;
                    } else {
                        s += n; /* the quote is handled next */
                    }
                } else {
                    for (size_t i = 0; i < n; i++)
                        pool[np++] = '\\';
                    s += n;
                }
            } else if (*s == '"') {
                if (inq && s[1] == '"') {
                    pool[np++] = '"';
                    s += 2;
                } else {
                    inq = !inq;
                    s++;
                }
            } else {
                pool[np++] = *s++;
            }
        }
        pool[np++] = 0;
        while (is_ws(*s))
            s++;
    }
    WCHAR **argv = __aw_kernel32_LocalAlloc(0, (size_t)(argc + 1) * sizeof(WCHAR *) + np * sizeof(WCHAR));
    if (!argv) {
        free(pool);
        free(off);
        aw_set_last_error(ERR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    WCHAR *strs = (WCHAR *)(argv + argc + 1);
    memcpy(strs, pool, np * sizeof(WCHAR));
    for (int i = 0; i < argc; i++)
        argv[i] = strs + off[i];
    argv[argc] = NULL;
    free(pool);
    free(off);
    if (pargc)
        *pargc = argc;
    return argv;
}

/* the same folders as SHGetFolderPathW (stk_kernel.c), converted to the ANSI (UTF-8) charset */
API(shell32, HRESULT, SHGetFolderPathA, (HWND hwnd, int csidl, HANDLE token, DWORD flags, char *path))
{
    WCHAR w[MAX_PATH];
    if (!path)
        return (HRESULT)0x80070057; /* E_INVALIDARG */
    HRESULT hr = __aw_shell32_SHGetFolderPathW(hwnd, csidl, token, flags, w);
    if (hr < 0)
        return hr;
    int n = aw_w2u_buf(w, -1, NULL, 0) < MAX_PATH ? aw_w2u_term(w, -1, path, MAX_PATH) : 0;
    if (n <= 0) {
        path[0] = 0;
        return (HRESULT)0x8007007A; /* HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER) */
    }
    return 0;
}

/* ---- SHCreateDirectoryEx: recursive mkdir, Windows error codes ---- */
#include <errno.h>
#include <sys/stat.h>

static int make_path(const char *unixpath)
{
    char buf[4096];
    size_t n = strlen(unixpath);
    if (n >= sizeof buf)
        return 0xCE; /* ERROR_FILENAME_EXCED_RANGE */
    memcpy(buf, unixpath, n + 1);
    for (char *p = buf + 1; *p; p++) {
        if (*p != '/')
            continue;
        *p = 0;
        if (mkdir(buf, 0777) != 0 && errno != EEXIST)
            return 0x1000 | errno;
        *p = '/';
    }
    if (mkdir(buf, 0777) == 0)
        return 0;
    if (errno == EEXIST) {
        struct stat st;
        return stat(buf, &st) == 0 && S_ISDIR(st.st_mode) ? 0 : 0xB7; /* already a directory: success */
    }
    return 0x1000 | errno;
}

API(shell32, int, SHCreateDirectoryExA, (HWND hwnd, const char *path, const void *sa))
{
    (void)hwnd;
    (void)sa;
    if (!path || !*path)
        return 0xA1; /* ERROR_BAD_PATHNAME */
    char *u = aw_unix_path(path);
    if (!u)
        return 0xA1;
    int r = make_path(u);
    free(u);
    return r;
}

API(shell32, int, SHCreateDirectoryExW, (HWND hwnd, const WCHAR *path, const void *sa))
{
    if (!path || !*path)
        return 0xA1;
    char *u = aw_unix_pathW(path);
    if (!u)
        return 0xA1;
    int r = make_path(u);
    free(u);
    return r;
}

/* No drag-and-drop is ever delivered (WM_DROPFILES is never posted), so there is no drop point:
 * report the origin and FALSE, as Windows does for a drop outside the client area. */
API(shell32, BOOL, DragQueryPoint, (HANDLE hdrop, POINT *pt))
{
    (void)hdrop;
    if (pt)
        pt->x = pt->y = 0;
    return FALSE;
}

/* ---- SHGetFileInfo ---------------------------------------------------------------------------
 * Names, type names and attributes come from the file system and HKEY_CLASSES_ROOT. Icons are generic
 * ones (folder, program, document; a .ico file gives its own picture). There is no system image list:
 * SHGFI_SYSICONINDEX fills the other members, leaves iIcon 0 and returns 0. PIDLs are not supported. */
#define SHGFI_SMALLICON 0x1u
#define SHGFI_PIDL 0x8u
#define SHGFI_USEFILEATTRIBUTES 0x10u
#define SHGFI_ICON 0x100u
#define SHGFI_DISPLAYNAME 0x200u
#define SHGFI_TYPENAME 0x400u
#define SHGFI_ATTRIBUTES 0x800u
#define SHGFI_ICONLOCATION 0x1000u
#define SHGFI_EXETYPE 0x2000u
#define SHGFI_SYSICONINDEX 0x4000u
#define SHGFI_ATTR_SPECIFIED 0x20000u

#define FA_READONLY 0x1u
#define FA_HIDDEN 0x2u
#define FA_DIRECTORY 0x10u
#define FA_NORMAL 0x80u

typedef struct {
    HICON hIcon;
    int iIcon;
    DWORD dwAttributes;
    WCHAR szDisplayName[MAX_PATH];
    WCHAR szTypeName[80];
} SHFILEINFOW_L;

typedef struct {
    HICON hIcon;
    int iIcon;
    DWORD dwAttributes;
    char szDisplayName[MAX_PATH];
    char szTypeName[80];
} SHFILEINFOA_L;

extern DWORD WINAPI __aw_kernel32_GetFileAttributesW(const WCHAR *name);
extern LONG WINAPI __aw_advapi32_RegOpenKeyExW(HKEY, const WCHAR *, DWORD, DWORD, HKEY *);
extern LONG WINAPI __aw_advapi32_RegQueryValueExW(HKEY, const WCHAR *, DWORD *, DWORD *, BYTE *, DWORD *);
extern LONG WINAPI __aw_advapi32_RegCloseKey(HKEY);

static void put_wide(WCHAR *out, size_t cap, const WCHAR *s, size_t n)
{
    if (n >= cap)
        n = cap - 1;
    memcpy(out, s, n * sizeof(WCHAR));
    out[n] = 0;
}

static void put_ascii(WCHAR *out, size_t cap, const char *s)
{
    size_t n = 0;
    for (; s[n] && n + 1 < cap; n++)
        out[n] = (unsigned char)s[n];
    out[n] = 0;
}

static int is_sep(WCHAR c) { return c == '\\' || c == '/'; }

static int is_drive_root(const WCHAR *p)
{
    return p[0] && p[1] == ':' && (!p[2] || (is_sep(p[2]) && !p[3]));
}

/* the last component, without trailing separators; *len its length */
static const WCHAR *last_component(const WCHAR *p, size_t *len)
{
    size_t end = aw_wcslen(p);
    while (end > 1 && is_sep(p[end - 1]))
        end--;
    size_t s = end;
    while (s && !is_sep(p[s - 1]) && p[s - 1] != ':')
        s--;
    *len = end - s;
    return p + s;
}

/* the extension of the last component in lower case, without the dot; "" if none or not short ASCII */
static void extension_of(const WCHAR *path, char ext[16])
{
    size_t len, dot;
    const WCHAR *name = last_component(path, &len);
    ext[0] = 0;
    for (dot = len; dot && name[dot - 1] != '.'; dot--)
        ;
    if (!dot || len - dot >= 16)
        return;
    for (size_t i = 0; i < len - dot; i++) {
        if (name[dot + i] > 127 || name[dot + i] == ' ') {
            ext[0] = 0;
            return;
        }
        ext[i] = (char)tolower(name[dot + i]);
        ext[i + 1] = 0;
    }
}

/* the default value of HKEY_CLASSES_ROOT\key, a string */
static int class_default(const WCHAR *key, WCHAR *out, DWORD cch)
{
    HKEY h = NULL;
    if (__aw_advapi32_RegOpenKeyExW((HKEY)(LONG_PTR)(LONG)0x80000000u, key, 0, 0x20019 /* KEY_READ */, &h))
        return 0;
    DWORD type = 0, size = (cch - 1) * sizeof(WCHAR);
    LONG rc = __aw_advapi32_RegQueryValueExW(h, NULL, NULL, &type, (BYTE *)out, &size);
    __aw_advapi32_RegCloseKey(h);
    if (rc || (type != 1 /* REG_SZ */ && type != 2 /* REG_EXPAND_SZ */))
        return 0;
    out[size / sizeof(WCHAR)] = 0;
    return out[0] != 0;
}

static void type_name(const WCHAR *path, DWORD attrs, WCHAR out[80])
{
    if (is_drive_root(path)) {
        put_ascii(out, 80, "Local Disk");
        return;
    }
    if (attrs & FA_DIRECTORY) {
        put_ascii(out, 80, "File folder");
        return;
    }
    char ext[16];
    extension_of(path, ext);
    if (!ext[0]) {
        put_ascii(out, 80, "File");
        return;
    }
    /* a registered file type: .ext names a class whose default value describes it */
    WCHAR key[20], progid[128], desc[80];
    key[0] = '.';
    put_ascii(key + 1, 19, ext);
    if (class_default(key, progid, 128) && class_default(progid, desc, 80)) {
        put_wide(out, 80, desc, aw_wcslen(desc));
        return;
    }
    static const char *const known[][2] = {
        {"exe", "Application"},          {"dll", "Application extension"}, {"txt", "Text Document"},
        {"log", "Text Document"},        {"bat", "Windows Batch File"},    {"cmd", "Windows Command Script"},
        {"lnk", "Shortcut"},             {"ini", "Configuration settings"}};
    for (size_t i = 0; i < sizeof known / sizeof *known; i++)
        if (!strcmp(ext, known[i][0])) {
            put_ascii(out, 80, known[i][1]);
            return;
        }
    char text[24];
    size_t n = 0;
    for (; ext[n]; n++)
        text[n] = (char)toupper((unsigned char)ext[n]);
    strcpy(text + n, " File");
    put_ascii(out, 80, text);
}

static void display_name(const WCHAR *path, WCHAR out[MAX_PATH])
{
    if (is_drive_root(path)) {
        char text[] = "Local Disk (?:)";
        text[12] = (char)toupper(path[0] & 0x7f);
        put_ascii(out, MAX_PATH, text);
        return;
    }
    size_t len;
    const WCHAR *name = last_component(path, &len);
    char ext[16];
    extension_of(path, ext);
    if (!strcmp(ext, "lnk") && len > 4) /* a shortcut's extension is never shown */
        len -= 4;
    put_wide(out, MAX_PATH, name, len);
}

/* SFGAO_* of a file system item */
static DWORD shell_attributes(const WCHAR *path, DWORD fa)
{
    DWORD a = 0x40000000u /* FILESYSTEM */ | 0x77u /* CANCOPY | CANMOVE | CANLINK | CANRENAME | CANDELETE |
                                                      HASPROPSHEET */;
    char ext[16];
    extension_of(path, ext);
    if (fa & FA_DIRECTORY)
        a |= 0x20000000u /* FOLDER */ | 0x10000000u /* FILESYSANCESTOR */ | 0x100u /* DROPTARGET */ |
             0x8u /* STORAGE */;
    else
        a |= 0x00400000u; /* STREAM */
    if (fa & FA_READONLY)
        a |= 0x00040000u;
    if (fa & FA_HIDDEN)
        a |= 0x00080000u;
    if (!strcmp(ext, "lnk"))
        a |= 0x00010000u; /* LINK */
    return a;
}

/* a generic icon the caller owns (DestroyIcon) */
static HICON file_icon(const WCHAR *path, DWORD fa, UINT flags)
{
    int size = (flags & SHGFI_SMALLICON) ? 16 : 32;
    char ext[16];
    extension_of(path, ext);
    if (!(fa & FA_DIRECTORY) && !strcmp(ext, "ico") && !(flags & SHGFI_USEFILEATTRIBUTES)) {
        char *u = aw_unix_pathW(path);
        aw_icon *ic = u ? aw_icon_from_file(u, 0, size, size) : NULL;
        free(u);
        if (ic)
            return (HICON)ic;
    }
    aw_icon *ic = aw_icon_alloc(size, size, 0);
    if (!ic)
        return NULL;
    int program = !strcmp(ext, "exe") || !strcmp(ext, "com") || !strcmp(ext, "bat");
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++) {
            int u = x * 16 / size, v = y * 16 / size; /* drawn on a 16 x 16 grid */
            uint32_t c = 0;
            if (fa & FA_DIRECTORY) {
                if (u >= 1 && u <= 14 && v >= 4 && v <= 13)
                    c = v == 4 || v == 13 || u == 1 || u == 14 ? 0xFF8A6D1Du : 0xFFF5CD58u;
                else if (u >= 1 && u <= 6 && v >= 2 && v < 4)
                    c = 0xFF8A6D1Du;
            } else if (program) {
                if (u >= 1 && u <= 14 && v >= 2 && v <= 13)
                    c = u == 1 || u == 14 || v == 13 ? 0xFF404040u : v < 5 ? 0xFF1976D2u : 0xFFFFFFFFu;
            } else if (u >= 3 && u <= 12 && v >= 1 && v <= 14) {
                c = u == 3 || u == 12 || v == 1 || v == 14 ? 0xFF606060u : 0xFFFFFFFFu;
            }
            ic->argb[y * size + x] = c;
        }
    return (HICON)ic;
}

/* LOWORD "PE"/"MZ", HIWORD the subsystem version of a windowed program; 0 for a non-executable */
static DWORD_PTR exe_type(const WCHAR *path)
{
    char *u = aw_unix_pathW(path);
    FILE *f = u ? fopen(u, "rb") : NULL;
    free(u);
    if (!f)
        return 0;
    char ext[16];
    extension_of(path, ext);
    unsigned char dos[64], nt[96];
    size_t nd = fread(dos, 1, sizeof dos, f);
    DWORD_PTR r = 0;
    if (nd >= 2 && dos[0] == 'M' && dos[1] == 'Z') {
        r = 0x5A4D;
        uint32_t off = 0;
        if (nd == sizeof dos)
            memcpy(&off, dos + 60, 4);
        if (off && off < 0x7fffffffu && !fseek(f, (long)off, SEEK_SET) && fread(nt, 1, sizeof nt, f) == sizeof nt &&
            !memcmp(nt, "PE\0\0", 4)) {
            /* signature 4 + file header 20; Major/MinorSubsystemVersion at 48/50, Subsystem at 68 */
            uint16_t major, minor, subsystem;
            memcpy(&major, nt + 24 + 48, 2);
            memcpy(&minor, nt + 24 + 50, 2);
            memcpy(&subsystem, nt + 24 + 68, 2);
            r = 0x4550;
            if (subsystem == 2 /* GUI */)
                r |= (DWORD_PTR)(((major & 0xff) << 8 | (minor & 0xff))) << 16;
        }
    } else if (!strcmp(ext, "bat") || !strcmp(ext, "cmd")) {
        r = 0x4550;
    }
    fclose(f);
    return r;
}

API(shell32, DWORD_PTR, SHGetFileInfoW, (const WCHAR *path, DWORD fileattr, SHFILEINFOW_L *info, UINT cb,
                                         UINT flags))
{
    if (!path || (flags & SHGFI_PIDL))
        return 0;
    if (flags & SHGFI_EXETYPE) /* valid only on its own */
        return flags == SHGFI_EXETYPE ? exe_type(path) : 0;
    if (!info || cb < sizeof *info)
        return 0;
    info->hIcon = NULL;
    info->iIcon = 0;
    info->szDisplayName[0] = 0;
    info->szTypeName[0] = 0;
    DWORD wanted = info->dwAttributes;
    info->dwAttributes = 0;
    DWORD fa = (flags & SHGFI_USEFILEATTRIBUTES) ? (fileattr ? fileattr : FA_NORMAL)
                                                 : __aw_kernel32_GetFileAttributesW(path);
    if (fa == 0xFFFFFFFFu || !*path)
        return 0;
    if (flags & SHGFI_DISPLAYNAME)
        display_name(path, info->szDisplayName);
    if (flags & SHGFI_TYPENAME)
        type_name(path, fa, info->szTypeName);
    if (flags & SHGFI_ATTRIBUTES) {
        info->dwAttributes = shell_attributes(path, fa);
        if (flags & SHGFI_ATTR_SPECIFIED)
            info->dwAttributes &= wanted;
    }
    if (flags & SHGFI_ICONLOCATION) { /* only an icon file says where its picture is */
        char ext[16];
        extension_of(path, ext);
        if (strcmp(ext, "ico") || (fa & FA_DIRECTORY))
            return 0;
        put_wide(info->szDisplayName, MAX_PATH, path, aw_wcslen(path));
    }
    if (flags & SHGFI_ICON) {
        info->hIcon = file_icon(path, fa, flags);
        if (!info->hIcon)
            return 0;
    }
    return (flags & SHGFI_SYSICONINDEX) ? 0 : 1;
}

API(shell32, DWORD_PTR, SHGetFileInfoA, (const char *path, DWORD fileattr, SHFILEINFOA_L *info, UINT cb,
                                         UINT flags))
{
    if (!path || (flags & SHGFI_PIDL))
        return 0;
    WCHAR *wpath = aw_u2w(path, -1);
    if (!wpath)
        return 0;
    DWORD_PTR r = 0;
    if (flags & SHGFI_EXETYPE) {
        r = __aw_shell32_SHGetFileInfoW(wpath, fileattr, NULL, 0, flags);
    } else if (info && cb >= sizeof *info) {
        SHFILEINFOW_L w;
        w.dwAttributes = info->dwAttributes;
        r = __aw_shell32_SHGetFileInfoW(wpath, fileattr, &w, sizeof w, flags);
        info->hIcon = w.hIcon;
        info->iIcon = w.iIcon;
        info->dwAttributes = w.dwAttributes;
        aw_w2u_term(w.szDisplayName, -1, info->szDisplayName, sizeof info->szDisplayName);
        aw_w2u_term(w.szTypeName, -1, info->szTypeName, sizeof info->szTypeName);
    }
    free(wpath);
    return r;
}
