/* advapi32: token privileges, user name, SDDL strings, extra registry entry points, event log.
 * Privileges and security descriptors are not enforced on Linux: tokens answer from the effective
 * uid (see services.c), and the event log writes to syslog. */
#include "aw.h"
#include "k32.h"
#include <errno.h>
#include <pwd.h>
#include <strings.h>
#include <sys/random.h>
#include <syslog.h>
#include <unistd.h>

#define ERR_INVALID_HANDLE 6
#define ERR_INVALID_PARAMETER 87
#define ERR_BAD_NETPATH 53
#define ERR_NOT_ALL_ASSIGNED 1300
#define ERR_NO_SUCH_PRIVILEGE 1313
#define ERR_PRIVILEGE_NOT_HELD 1314
#define ERR_UNKNOWN_REVISION 1305
#define ERR_INVALID_ACL 1336
#define ERR_INSUFFICIENT_BUFFER 122
#define SE_PRIVILEGE_ENABLED 2u

BOOL WINAPI __aw_advapi32_GetUserNameA(char *buf, DWORD *size);
LONG WINAPI __aw_advapi32_RegCreateKeyExW(HKEY hkey, LPCWSTR sub, DWORD reserved, WCHAR *cls, DWORD opts, DWORD sam,
                                          void *secattr, HKEY *out, DWORD *disp);
LONG WINAPI __aw_advapi32_RegCreateKeyExA(HKEY hkey, LPCSTR sub, DWORD reserved, LPSTR cls, DWORD opts, DWORD sam,
                                          void *secattr, HKEY *out, DWORD *disp);
LONG WINAPI __aw_advapi32_RegDeleteKeyW(HKEY hkey, LPCWSTR sub);
LONG WINAPI __aw_advapi32_RegOpenKeyExW(HKEY hkey, LPCWSTR sub, DWORD opts, DWORD sam, HKEY *out);
LONG WINAPI __aw_advapi32_RegQueryValueExW(HKEY hkey, LPCWSTR name, DWORD *reserved, DWORD *type, BYTE *data,
                                           DWORD *cb);
HLOCAL WINAPI __aw_kernel32_LocalAlloc(DWORD flags, SIZE_T bytes);

/* ---- privileges ---- */
static const char *const privilege_names[] = {
    "SeCreateTokenPrivilege", "SeAssignPrimaryTokenPrivilege", "SeLockMemoryPrivilege", "SeIncreaseQuotaPrivilege",
    "SeMachineAccountPrivilege", "SeTcbPrivilege", "SeSecurityPrivilege", "SeTakeOwnershipPrivilege",
    "SeLoadDriverPrivilege", "SeSystemProfilePrivilege", "SeSystemtimePrivilege", "SeProfileSingleProcessPrivilege",
    "SeIncreaseBasePriorityPrivilege", "SeCreatePagefilePrivilege", "SeCreatePermanentPrivilege", "SeBackupPrivilege",
    "SeRestorePrivilege", "SeShutdownPrivilege", "SeDebugPrivilege", "SeAuditPrivilege", "SeSystemEnvironmentPrivilege",
    "SeChangeNotifyPrivilege", "SeRemoteShutdownPrivilege", "SeUndockPrivilege", "SeSyncAgentPrivilege",
    "SeEnableDelegationPrivilege", "SeManageVolumePrivilege", "SeImpersonatePrivilege", "SeCreateGlobalPrivilege",
    "SeTrustedCredManAccessPrivilege", "SeRelabelPrivilege", "SeIncreaseWorkingSetPrivilege", "SeTimeZonePrivilege",
    "SeCreateSymbolicLinkPrivilege"}; /* LUIDs start at 2 */

static BOOL lookup_privilege(const char *name, uint64_t *luid)
{
    for (size_t i = 0; name && i < sizeof privilege_names / sizeof *privilege_names; i++)
        if (!strcasecmp(name, privilege_names[i])) {
            *luid = i + 2;
            return TRUE;
        }
    aw_set_last_error(ERR_NO_SUCH_PRIVILEGE);
    return FALSE;
}

API(advapi32, BOOL, LookupPrivilegeValueA, (const char *system, const char *name, uint64_t *luid))
{
    (void)system;
    if (!luid) {
        aw_set_last_error(ERR_INVALID_PARAMETER);
        return FALSE;
    }
    return lookup_privilege(name, luid);
}

API(advapi32, BOOL, LookupPrivilegeValueW, (const WCHAR *system, const WCHAR *name, uint64_t *luid))
{
    (void)system;
    if (!luid) {
        aw_set_last_error(ERR_INVALID_PARAMETER);
        return FALSE;
    }
    char *n = name ? aw_w2u(name, -1) : NULL;
    BOOL r = lookup_privilege(n, luid);
    free(n);
    return r;
}

/* TOKEN_PRIVILEGES: DWORD count, then {LUID (8), DWORD attributes} entries. Only root can
 * hold an enabled privilege here, so for anyone else enabling one is "not all assigned". */
API(advapi32, BOOL, AdjustTokenPrivileges,
    (HANDLE token, BOOL disable_all, const void *state, DWORD buflen, void *prev, DWORD *retlen))
{
    if (!aw_handle_object(token)) {
        aw_set_last_error(ERR_INVALID_HANDLE);
        return FALSE;
    }
    DWORD err = 0;
    if (!disable_all && state) {
        const uint8_t *p = state;
        DWORD n = *(const DWORD *)p;
        for (DWORD i = 0; i < n; i++) {
            DWORD attrs = *(const DWORD *)(p + 4 + i * 12 + 8);
            if ((attrs & SE_PRIVILEGE_ENABLED) && geteuid() != 0)
                err = ERR_NOT_ALL_ASSIGNED;
        }
    }
    if (prev && buflen >= 4)
        *(DWORD *)prev = 0; /* nothing changed: no previous state to report */
    if (retlen)
        *retlen = 4;
    aw_set_last_error(err);
    return TRUE;
}

API(advapi32, BOOL, GetUserNameW, (WCHAR *buf, DWORD *size))
{
    if (!buf || !size) {
        aw_set_last_error(ERR_INVALID_PARAMETER);
        return FALSE;
    }
    char name[256];
    DWORD n = sizeof name;
    if (!__aw_advapi32_GetUserNameA(name, &n))
        return FALSE;
    WCHAR *w = aw_u2w(name, -1);
    DWORD need = (DWORD)aw_wcslen(w) + 1;
    BOOL ok = TRUE;
    if (*size < need) {
        aw_set_last_error(ERR_INSUFFICIENT_BUFFER);
        ok = FALSE;
    } else {
        memcpy(buf, w, need * sizeof(WCHAR));
    }
    *size = need;
    free(w);
    return ok;
}

/* The SDDL text is checked only for its revision; the descriptor returned is self-relative with
 * a present, empty (NULL) DACL, which grants access to everyone: nothing enforces it on Linux. */
API(advapi32, BOOL, ConvertStringSecurityDescriptorToSecurityDescriptorW,
    (const WCHAR *sddl, DWORD revision, void **sd, DWORD *size))
{
    if (!sddl || !sd) {
        aw_set_last_error(ERR_INVALID_PARAMETER);
        return FALSE;
    }
    if (revision != 1) {
        aw_set_last_error(ERR_UNKNOWN_REVISION);
        return FALSE;
    }
    /* a recognizable SDDL string: components O: G: D: S: */
    int ok = 0;
    for (const WCHAR *p = sddl; *p; p++)
        if (p[1] == ':' && (*p == 'O' || *p == 'G' || *p == 'D' || *p == 'S'))
            ok = 1;
    if (!ok && *sddl) {
        aw_set_last_error(1337); /* ERROR_INVALID_SID */
        return FALSE;
    }
    uint8_t *d = __aw_kernel32_LocalAlloc(0x40 /* LPTR */, 20);
    if (!d) {
        aw_set_last_error(8);
        return FALSE;
    }
    d[0] = 1;                       /* Revision */
    *(WORD *)(d + 2) = 0x8000 | 0x4; /* SE_SELF_RELATIVE | SE_DACL_PRESENT */
    *sd = d;
    if (size)
        *size = 20;
    return TRUE;
}

/* ---- registry extras ---- */
API(advapi32, LONG, RegCreateKeyW, (HKEY hkey, LPCWSTR sub, HKEY *out))
{
    return __aw_advapi32_RegCreateKeyExW(hkey, sub, 0, NULL, 0, 0xF003F, NULL, out, NULL);
}

API(advapi32, LONG, RegCreateKeyA, (HKEY hkey, LPCSTR sub, HKEY *out))
{
    return __aw_advapi32_RegCreateKeyExA(hkey, sub, 0, NULL, 0, 0xF003F, NULL, out, NULL);
}

API(advapi32, LONG, RegDeleteKeyExW, (HKEY hkey, LPCWSTR sub, DWORD sam, DWORD reserved))
{
    (void)sam; /* the 32/64-bit registry views are the same here */
    (void)reserved;
    return __aw_advapi32_RegDeleteKeyW(hkey, sub);
}

/* every change is written to the hive file before the call that made it returns */
API(advapi32, LONG, RegFlushKey, (HKEY hkey))
{
    (void)hkey;
    return 0;
}

/* RegGetValue: open the subkey (if any) and read the whole value, then apply what RegGetValue adds
 * to RegQueryValueEx:
 *  - REG_EXPAND_SZ is expanded and reported as REG_SZ unless RRF_NOEXPAND is given (asking for
 *    RRF_RT_REG_EXPAND_SZ without RRF_NOEXPAND is ERROR_INVALID_PARAMETER, except within RRF_RT_ANY);
 *  - the (expanded) type must be one of the RRF_RT_* types asked for, else ERROR_UNSUPPORTED_TYPE
 *    (no type at all asked for: every existing value is unsupported); REG_BINARY read through
 *    RRF_RT_DWORD or RRF_RT_QWORD must be 4 or 8 bytes long, else ERROR_DATATYPE_MISMATCH;
 *  - strings always come back NUL-terminated;
 *  - RRF_ZEROONFAILURE clears the caller's buffer when the call fails.
 * The result is then copied with the usual size rules (ERROR_MORE_DATA and the needed size). */
#define RRF_RT_REG_MASK 0x0000FFFFu
#define RRF_RT_REG_EXPAND_SZ 0x00000004u
#define RRF_SUBKEY_WOW6464KEY 0x00010000u
#define RRF_SUBKEY_WOW6432KEY 0x00020000u
#define RRF_NOEXPAND 0x10000000u
#define RRF_ZEROONFAILURE 0x20000000u
#define ERR_MORE_DATA_L 234
#define ERR_DATATYPE_MISMATCH 1629
#define ERR_UNSUPPORTED_TYPE 1630

BOOL WINAPI __aw_kernel32_CloseHandle(HANDLE h);
LONG WINAPI __aw_advapi32_RegOpenKeyExA(HKEY hkey, LPCSTR sub, DWORD opts, DWORD sam, HKEY *out);
LONG WINAPI __aw_advapi32_RegQueryValueExA(HKEY hkey, LPCSTR name, DWORD *reserved, DWORD *type, BYTE *data,
                                           DWORD *cb);
DWORD WINAPI __aw_kernel32_ExpandEnvironmentStringsW(const WCHAR *src, WCHAR *dst, DWORD n);
DWORD WINAPI __aw_kernel32_ExpandEnvironmentStringsA(const char *src, char *dst, DWORD n);

/* Reads the whole value into a malloc'd buffer with room for a terminator (wide: 2 bytes). */
static LONG reg_read_whole(HKEY key, const void *value, int wide, DWORD *type, uint8_t **out, DWORD *size)
{
    DWORD t = 0, cb = 0;
    LONG r;
    for (int tries = 0; tries < 4; tries++) {
        r = wide ? __aw_advapi32_RegQueryValueExW(key, value, NULL, &t, NULL, &cb)
                 : __aw_advapi32_RegQueryValueExA(key, value, NULL, &t, NULL, &cb);
        if (r)
            return r;
        uint8_t *buf = malloc((size_t)cb + 4);
        if (!buf)
            return 8; /* ERROR_NOT_ENOUGH_MEMORY */
        DWORD got = cb;
        r = wide ? __aw_advapi32_RegQueryValueExW(key, value, NULL, &t, buf, &got)
                 : __aw_advapi32_RegQueryValueExA(key, value, NULL, &t, buf, &got);
        if (r == ERR_MORE_DATA_L) { /* changed in between: read the new size */
            free(buf);
            continue;
        }
        if (r) {
            free(buf);
            return r;
        }
        memset(buf + got, 0, 4);
        *type = t;
        *out = buf;
        *size = got;
        return 0;
    }
    return r;
}

static int is_str_type(DWORD t) { return t == 1 || t == 2 || t == 7; } /* REG_SZ, REG_EXPAND_SZ, REG_MULTI_SZ */

static LONG reg_get_value(HKEY hkey, const void *subkey, const void *value, int wide, DWORD flags, DWORD *type,
                          void *data, DWORD *cb)
{
    if ((data && !cb) ||
        ((flags & RRF_RT_REG_EXPAND_SZ) && !(flags & RRF_NOEXPAND) &&
         (flags & RRF_RT_REG_MASK) != RRF_RT_REG_MASK) ||
        (flags & (RRF_SUBKEY_WOW6464KEY | RRF_SUBKEY_WOW6432KEY)) ==
            (RRF_SUBKEY_WOW6464KEY | RRF_SUBKEY_WOW6432KEY))
        return ERR_INVALID_PARAMETER;
    DWORD cap = data && cb ? *cb : 0;
    HKEY key = hkey;
    LONG r = 0;
    int has_sub = subkey && (wide ? *(const WCHAR *)subkey != 0 : *(const char *)subkey != 0);
    if (has_sub) {
        r = wide ? __aw_advapi32_RegOpenKeyExW(hkey, subkey, 0, 0x20019 /* KEY_READ */, &key)
                 : __aw_advapi32_RegOpenKeyExA(hkey, subkey, 0, 0x20019, &key);
        if (r)
            goto out;
    }
    DWORD t = 0, size = 0;
    uint8_t *val = NULL;
    r = reg_read_whole(key, value, wide, &t, &val, &size);
    if (key != hkey)
        __aw_kernel32_CloseHandle(key);
    if (r)
        goto out;
    DWORD unit = wide ? 2 : 1;
    if (t == 2 && !(flags & RRF_NOEXPAND)) { /* REG_EXPAND_SZ -> REG_SZ */
        DWORD n = wide ? __aw_kernel32_ExpandEnvironmentStringsW((const WCHAR *)val, NULL, 0)
                       : __aw_kernel32_ExpandEnvironmentStringsA((const char *)val, NULL, 0);
        uint8_t *x = malloc((size_t)n * unit + 4);
        if (!x) {
            free(val);
            r = 8;
            goto out;
        }
        n = wide ? __aw_kernel32_ExpandEnvironmentStringsW((const WCHAR *)val, (WCHAR *)x, n)
                 : __aw_kernel32_ExpandEnvironmentStringsA((const char *)val, (char *)x, n);
        free(val);
        val = x;
        size = n * unit; /* n counts the terminator */
        t = 1;
    }
    if (is_str_type(t)) { /* NUL-terminate (REG_MULTI_SZ: end with the empty string) */
        int need_units = t == 7 ? 2 : 1;
        size -= size % unit; /* an odd byte count in a wide string: drop the half character */
        DWORD units = size / unit;
        int have = 0;
        while (have < need_units && units > (DWORD)have &&
               (wide ? ((WCHAR *)val)[units - 1 - have] == 0 : val[units - 1 - have] == 0))
            have++;
        size += (DWORD)(need_units - have) * unit; /* reg_read_whole left zeroed room */
    }
    if (type)
        *type = t;
    int wanted = t < 16 ? ((1u << t) & flags) != 0 : (flags & RRF_RT_REG_MASK) == RRF_RT_REG_MASK;
    if (!wanted) {
        r = ERR_UNSUPPORTED_TYPE;
    } else if (t == 3 && (((flags & RRF_RT_REG_MASK) == 0x18 && size != 4) ||
                          ((flags & RRF_RT_REG_MASK) == 0x48 && size != 8))) {
        r = ERR_DATATYPE_MISMATCH; /* REG_BINARY read as RRF_RT_DWORD / RRF_RT_QWORD must have that size */
    } else if (!data) {
        if (cb)
            *cb = size;
    } else if (cap < size) {
        *cb = size;
        r = ERR_MORE_DATA_L;
    } else {
        memcpy(data, val, size);
        *cb = size;
    }
    free(val);
out:
    if (r && (flags & RRF_ZEROONFAILURE) && data && cap)
        memset(data, 0, cap);
    return r;
}

API(advapi32, LONG, RegGetValueW, (HKEY hkey, LPCWSTR subkey, LPCWSTR value, DWORD flags, DWORD *type, void *data,
                                   DWORD *cb))
{
    return reg_get_value(hkey, subkey, value, 1, flags, type, data, cb);
}

API(advapi32, LONG, RegGetValueA, (HKEY hkey, LPCSTR subkey, LPCSTR value, DWORD flags, DWORD *type, void *data,
                                   DWORD *cb))
{
    return reg_get_value(hkey, subkey, value, 0, flags, type, data, cb);
}

/* SystemFunction036 (RtlGenRandom): fill the buffer from the kernel's random source. */
API(advapi32, BOOL, SystemFunction036, (void *buf, ULONG len))
{
    if (!buf && len)
        return FALSE;
    uint8_t *p = buf;
    ULONG left = len;
    while (left) {
        ssize_t n = getrandom(p, left, 0);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        p += n;
        left -= (ULONG)n;
    }
    return left == 0;
}

/* Saving and loading hive files needs SeBackupPrivilege / SeRestorePrivilege, which a Linux
 * process never holds: the calls fail as they do for an unprivileged Windows process. */
API(advapi32, LONG, RegSaveKeyW, (HKEY hkey, LPCWSTR file, void *sa))
{
    (void)hkey;
    (void)file;
    (void)sa;
    return ERR_PRIVILEGE_NOT_HELD;
}

API(advapi32, LONG, RegLoadKeyW, (HKEY hkey, LPCWSTR sub, LPCWSTR file))
{
    (void)hkey;
    (void)sub;
    (void)file;
    return ERR_PRIVILEGE_NOT_HELD;
}

/* a connection to the local registry is the predefined key itself; there are no remote ones */
API(advapi32, LONG, RegConnectRegistryW, (LPCWSTR machine, HKEY hkey, HKEY *out))
{
    if (!out)
        return ERR_INVALID_PARAMETER;
    if (machine && machine[0]) {
        char host[256] = {0};
        gethostname(host, sizeof host - 1);
        char *m = aw_w2u(machine, -1);
        const char *name = m ? m : "";
        while (*name == '\\')
            name++;
        int local = !strcasecmp(name, host) || !strcasecmp(name, "localhost");
        free(m);
        if (!local)
            return ERR_BAD_NETPATH;
    }
    uint64_t v = (uint64_t)(uintptr_t)hkey;
    uint32_t lo = (uint32_t)v;
    if (((v >> 32) != 0 && (v >> 32) != 0xffffffffu) || lo < 0x80000000u || lo > 0x80000005u)
        return ERR_INVALID_HANDLE;
    *out = hkey;
    return 0;
}

/* ---- event log: records go to syslog ---- */
#define EVENT_SOURCE_MAGIC 0x45564c53u
struct event_source {
    DWORD magic;
    char *name;
};

API(advapi32, HANDLE, RegisterEventSourceW, (const WCHAR *server, const WCHAR *source))
{
    (void)server;
    if (!source) {
        aw_set_last_error(ERR_INVALID_PARAMETER);
        return NULL;
    }
    struct event_source *s = calloc(1, sizeof *s);
    if (!s) {
        aw_set_last_error(8);
        return NULL;
    }
    s->magic = EVENT_SOURCE_MAGIC;
    s->name = aw_w2u(source, -1);
    return s;
}

API(advapi32, BOOL, DeregisterEventSource, (HANDLE h))
{
    struct event_source *s = h;
    if (!s || s->magic != EVENT_SOURCE_MAGIC) {
        aw_set_last_error(ERR_INVALID_HANDLE);
        return FALSE;
    }
    s->magic = 0;
    free(s->name);
    free(s);
    return TRUE;
}

API(advapi32, BOOL, ReportEventW, (HANDLE h, WORD type, WORD category, DWORD id, void *sid, WORD nstrings,
                                  DWORD datasize, const WCHAR **strings, void *data))
{
    (void)category;
    (void)sid;
    (void)datasize;
    (void)data;
    struct event_source *s = h;
    if (!s || s->magic != EVENT_SOURCE_MAGIC) {
        aw_set_last_error(ERR_INVALID_HANDLE);
        return FALSE;
    }
    int prio = type == 1 ? LOG_ERR : type == 2 ? LOG_WARNING : LOG_INFO; /* error, warning, information */
    char msg[1024];
    size_t n = (size_t)snprintf(msg, sizeof msg, "event %u:", id);
    for (WORD i = 0; strings && i < nstrings && n + 2 < sizeof msg; i++) {
        char *u = strings[i] ? aw_w2u(strings[i], -1) : NULL;
        n += (size_t)snprintf(msg + n, sizeof msg - n, " %s", u ? u : "");
        free(u);
    }
    openlog(s->name ? s->name : "anywin", LOG_PID, LOG_USER);
    syslog(prio, "%s", msg);
    return TRUE;
}

/* Event tracing (ETW): no trace session can be started, so a trace handle is never valid and a
 * message is never delivered. TraceMessage (WPP tracing) reports that with ERROR_INVALID_HANDLE
 * (the logger handle names no session), the answer Windows gives when no session is running. */
APIV(advapi32, ULONG, TraceMessage, (uint64_t logger, ULONG flags, const void *guid, WORD number, ...))
{
    (void)logger;
    (void)flags;
    (void)guid;
    (void)number;
    return ERR_INVALID_HANDLE;
}

/* LUIDs unique for the life of the process (above the privilege LUIDs) */
API(advapi32, BOOL, AllocateLocallyUniqueId, (uint64_t *luid))
{
    static uint64_t next = 0x10000;
    if (!luid) {
        aw_set_last_error(998); /* ERROR_NOACCESS */
        return FALSE;
    }
    *luid = __atomic_fetch_add(&next, 1, __ATOMIC_SEQ_CST);
    return TRUE;
}

/* registry change notification: the file-backed registry has no other writers than this process, so
 * the key never changes behind the caller's back; an asynchronous request leaves the event unsignaled */
API(advapi32, LONG, RegNotifyChangeKeyValue, (HKEY key, BOOL subtree, DWORD filter, HANDLE event, BOOL async))
{
    (void)subtree;
    (void)filter;
    if (!key)
        return 6; /* ERROR_INVALID_HANDLE */
    if (async && !event)
        return 87; /* ERROR_INVALID_PARAMETER */
    return 0;
}
