/* advapi32: security identifiers and security descriptors (self-contained, in-memory structures
 * with the x64 layouts), the current user name, and RegEnumKeyA over RegEnumKeyExA.
 * There is no access-check model: descriptors record owner and DACL for the program to read back,
 * which is what programs that create their own pipes or mutexes rely on. */
#include "aw.h"
#include "k32.h"
#include "net_resolv.h"
#include <errno.h>
#include <unistd.h>

#define ERR_INVALID_PARAMETER 87
#define ERR_INSUFFICIENT_BUFFER 122
#define SID_REVISION 1
#define SID_MAX_SUB_AUTHORITIES 15
#define SECURITY_DESCRIPTOR_REVISION 1
#define SE_OWNER_DEFAULTED 0x0002
#define SE_DACL_PRESENT 0x0004
#define SE_DACL_DEFAULTED 0x0008

LONG WINAPI __aw_advapi32_RegEnumKeyExA(HKEY hkey, DWORD index, LPSTR name, DWORD *cch_name, DWORD *reserved,
                                        LPSTR cls, DWORD *cch_cls, FILETIME *ft);

typedef struct {
    BYTE Revision, SubAuthorityCount;
    BYTE IdentifierAuthority[6];
    DWORD SubAuthority[]; /* SubAuthorityCount entries */
} SID_L;

/* SECURITY_DESCRIPTOR, x64: 40 bytes */
typedef struct {
    BYTE Revision, Sbz1;
    WORD Control;
    void *Owner, *Group, *Sacl, *Dacl;
} SD_L;

static DWORD fail(DWORD e)
{
    aw_set_last_error(e);
    return 0;
}

static DWORD sid_length(const SID_L *s)
{
    return s ? 8u + 4u * s->SubAuthorityCount : 0;
}

API(advapi32, BOOL, AllocateAndInitializeSid, (const BYTE *auth, BYTE count, DWORD s0, DWORD s1, DWORD s2, DWORD s3,
                                              DWORD s4, DWORD s5, DWORD s6, DWORD s7, void **out))
{
    if (!auth || !out || count > 8) {
        fail(ERR_INVALID_PARAMETER);
        return FALSE;
    }
    SID_L *s = calloc(1, 8 + 4 * (size_t)(count ? count : 1));
    if (!s) {
        fail(8);
        return FALSE;
    }
    DWORD subs[8] = {s0, s1, s2, s3, s4, s5, s6, s7};
    s->Revision = SID_REVISION;
    s->SubAuthorityCount = count;
    memcpy(s->IdentifierAuthority, auth, 6);
    for (int i = 0; i < count; i++)
        s->SubAuthority[i] = subs[i];
    *out = s;
    return TRUE;
}

API(advapi32, void *, FreeSid, (void *sid))
{
    free(sid);
    return NULL;
}

API(advapi32, DWORD, GetLengthSid, (const void *sid)) { return sid_length(sid); }

API(advapi32, DWORD, GetSidLengthRequired, (BYTE count)) { return 8u + 4u * count; }

API(advapi32, BOOL, IsValidSid, (const void *sid))
{
    const SID_L *s = sid;
    return s && s->Revision == SID_REVISION && s->SubAuthorityCount <= SID_MAX_SUB_AUTHORITIES;
}

API(advapi32, DWORD *, GetSidSubAuthority, (void *sid, DWORD index))
{
    SID_L *s = sid;
    if (!s || index >= s->SubAuthorityCount)
        return NULL;
    return &s->SubAuthority[index];
}

API(advapi32, BYTE *, GetSidSubAuthorityCount, (void *sid)) { return sid ? &((SID_L *)sid)->SubAuthorityCount : NULL; }

API(advapi32, BYTE *, GetSidIdentifierAuthority, (void *sid))
{
    return sid ? ((SID_L *)sid)->IdentifierAuthority : NULL;
}

API(advapi32, BOOL, CopySid, (DWORD len, void *dst, const void *src))
{
    DWORD n = sid_length(src);
    if (!dst || !n)
        return fail(ERR_INVALID_PARAMETER), FALSE;
    if (len < n)
        return fail(ERR_INSUFFICIENT_BUFFER), FALSE;
    memcpy(dst, src, n);
    return TRUE;
}

API(advapi32, BOOL, EqualSid, (const void *a, const void *b))
{
    DWORD n = sid_length(a);
    if (!n || n != sid_length(b))
        return FALSE;
    return memcmp(a, b, n) == 0;
}

API(advapi32, BOOL, InitializeSecurityDescriptor, (void *sd, DWORD rev))
{
    if (!sd || rev != SECURITY_DESCRIPTOR_REVISION)
        return fail(ERR_INVALID_PARAMETER), FALSE;
    memset(sd, 0, sizeof(SD_L));
    ((SD_L *)sd)->Revision = SECURITY_DESCRIPTOR_REVISION;
    return TRUE;
}

API(advapi32, BOOL, SetSecurityDescriptorDacl, (void *sd, BOOL present, void *dacl, BOOL defaulted))
{
    SD_L *d = sd;
    if (!d || d->Revision != SECURITY_DESCRIPTOR_REVISION)
        return fail(ERR_INVALID_PARAMETER), FALSE;
    d->Dacl = present ? dacl : NULL;
    d->Control = (WORD)((d->Control & ~(SE_DACL_PRESENT | SE_DACL_DEFAULTED)) |
                        (present ? SE_DACL_PRESENT : 0) | (defaulted ? SE_DACL_DEFAULTED : 0));
    return TRUE;
}

/* ACL header: AclRevision, Sbz1, AclSize, AceCount, Sbz2 (8 bytes) */
API(advapi32, BOOL, InitializeAcl, (void *acl, DWORD len, DWORD rev))
{
    if (!acl || (rev != 2 && rev != 4) || len < 8 || len > 0xffff || (len & 3)) {
        fail(ERR_INVALID_PARAMETER);
        return FALSE;
    }
    uint8_t *a = acl;
    memset(a, 0, len);
    a[0] = (uint8_t)rev;
    a[1] = 0;
    *(WORD *)(a + 2) = (WORD)len;
    *(WORD *)(a + 4) = 0;
    *(WORD *)(a + 6) = 0;
    return TRUE;
}

API(advapi32, BOOL, GetAce, (const void *acl, DWORD index, void **ace))
{
    if (!acl || !ace)
        return fail(ERR_INVALID_PARAMETER), FALSE;
    *ace = NULL;
    const uint8_t *a = acl;
    WORD size = *(const WORD *)(a + 2), count = *(const WORD *)(a + 4);
    if ((a[0] != 2 && a[0] != 4) || size < 8 || index >= count)
        return fail(ERR_INVALID_PARAMETER), FALSE;
    DWORD off = 8;
    for (DWORD i = 0; i <= index; i++) {
        if (off + 4 > size || off + 4 > 0xffff)
            return fail(ERR_INVALID_PARAMETER), FALSE;
        WORD alen = *(const WORD *)(a + off + 2);
        if (alen < 4 || off + alen > size)
            return fail(ERR_INVALID_PARAMETER), FALSE;
        if (i == index) {
            *ace = (void *)(a + off);
            return TRUE;
        }
        off += alen;
    }
    return fail(ERR_INVALID_PARAMETER), FALSE;
}

/* A self-relative descriptor has the 20-byte header with 32-bit offsets; an absolute one has the
 * pointer-sized SECURITY_DESCRIPTOR fields (SD_L above). */
typedef struct {
    BYTE Revision, Sbz1;
    WORD Control;
    DWORD Owner, Group, Sacl, Dacl;
} SD_REL;
_Static_assert(sizeof(SD_REL) == 20, "SECURITY_DESCRIPTOR_RELATIVE");

#define SE_SELF_RELATIVE 0x8000
#define SE_SACL_PRESENT 0x0010
#define SE_SACL_DEFAULTED 0x0020

static int sd_get_acl(const void *sd, int which, BOOL *present, void **acl, BOOL *defaulted)
{
    if (!sd || ((const BYTE *)sd)[0] != SECURITY_DESCRIPTOR_REVISION)
        return 0;
    WORD control = *(const WORD *)((const BYTE *)sd + 2);
    if (defaulted)
        *defaulted = (control & (which == 1 ? SE_SACL_DEFAULTED : SE_DACL_DEFAULTED)) != 0;
    void *p = NULL;
    if (control & SE_SELF_RELATIVE) {
        const SD_REL *r = sd;
        DWORD off = which == 1 ? r->Sacl : r->Dacl;
        if (off)
            p = (uint8_t *)sd + off;
    } else {
        const SD_L *a = sd;
        p = which == 1 ? a->Sacl : a->Dacl;
    }
    if (present)
        *present = p != NULL;
    if (acl)
        *acl = p;
    return 1;
}

API(advapi32, BOOL, GetSecurityDescriptorSacl, (const void *sd, BOOL *present, void **sacl, BOOL *defaulted))
{
    if (!present || !sacl || !defaulted || !sd_get_acl(sd, 1, present, sacl, defaulted))
        return fail(ERR_INVALID_PARAMETER), FALSE;
    return TRUE;
}

API(advapi32, BOOL, GetSecurityDescriptorDacl, (const void *sd, BOOL *present, void **dacl, BOOL *defaulted))
{
    if (!present || !dacl || !defaulted || !sd_get_acl(sd, 0, present, dacl, defaulted))
        return fail(ERR_INVALID_PARAMETER), FALSE;
    return TRUE;
}

API(advapi32, BOOL, SetSecurityDescriptorOwner, (void *sd, void *owner, BOOL defaulted))
{
    SD_L *d = sd;
    if (!d || d->Revision != SECURITY_DESCRIPTOR_REVISION)
        return fail(ERR_INVALID_PARAMETER), FALSE;
    d->Owner = owner;
    d->Control = (WORD)((d->Control & ~SE_OWNER_DEFAULTED) | (defaulted ? SE_OWNER_DEFAULTED : 0));
    return TRUE;
}

API(advapi32, BOOL, GetUserNameA, (char *buf, DWORD *size))
{
    if (!buf || !size)
        return fail(ERR_INVALID_PARAMETER), FALSE;
    aw_passwd pw;
    const char *name = aw_getpwuid(getuid(), &pw) == 0 ? pw.name : getenv("USER");
    if (!name)
        name = getenv("LOGNAME");
    if (!name)
        name = "";
    DWORD need = (DWORD)strlen(name) + 1;
    if (*size < need) {
        *size = need;
        return fail(ERR_INSUFFICIENT_BUFFER), FALSE;
    }
    memcpy(buf, name, need);
    *size = need;
    return TRUE;
}

static char *sid_to_string(const SID_L *sid)
{
    if (!sid || sid->Revision != SID_REVISION || sid->SubAuthorityCount > SID_MAX_SUB_AUTHORITIES)
        return NULL;
    char *out = malloc(64 + 12 * (size_t)sid->SubAuthorityCount);
    if (!out)
        return NULL;
    uint64_t auth = 0;
    for (int i = 0; i < 6; i++)
        auth = (auth << 8) | sid->IdentifierAuthority[i];
    int n = sprintf(out, "S-%u-%llu", sid->Revision, (unsigned long long)auth);
    for (int i = 0; i < sid->SubAuthorityCount; i++)
        n += sprintf(out + n, "-%lu", (unsigned long)sid->SubAuthority[i]);
    return out;
}

API(advapi32, BOOL, ConvertSidToStringSidA, (const void *sid, char **out))
{
    if (!sid || !out)
        return fail(ERR_INVALID_PARAMETER), FALSE;
    char *s = sid_to_string(sid);
    if (!s)
        return fail(ERR_INVALID_PARAMETER), FALSE;
    *out = s;
    return TRUE;
}

API(advapi32, BOOL, ConvertSidToStringSidW, (const void *sid, WCHAR **out))
{
    if (!sid || !out)
        return fail(ERR_INVALID_PARAMETER), FALSE;
    char *s = sid_to_string(sid);
    if (!s) {
        fail(ERR_INVALID_PARAMETER);
        return FALSE;
    }
    *out = aw_u2w(s, -1);
    free(s);
    return *out != NULL;
}

API(advapi32, BOOL, OpenThreadToken, (void *thread, DWORD access, BOOL open_as_self, void **token))
{
    (void)thread;
    (void)access;
    (void)open_as_self;
    if (token)
        *token = NULL;
    aw_set_last_error(1008); /* ERROR_NO_TOKEN: no impersonation token on this thread */
    return FALSE;
}

API(advapi32, LONG, RegEnumKeyA, (HKEY hkey, DWORD index, LPSTR name, DWORD cch))
{
    DWORD n = cch;
    return __aw_advapi32_RegEnumKeyExA(hkey, index, name, &n, NULL, NULL, NULL, NULL);
}

/* ---- security descriptors of kernel objects ------------------------------------------------
 * There is no access-check model, as the file note says; a descriptor is a record the program can
 * read back. GetSecurityInfo builds a self-relative descriptor whose owner and group are the
 * effective user and whose DACL grants that user full access, so a caller that checks "may I use
 * this object/file" sees the same answer it would get for a file it created. SetSecurityInfo
 * accepts a descriptor and records nothing (there is nothing to enforce it with). */
#define ERROR_SUCCESS 0
#define ERR_INVALID_HANDLE 6
#define SE_SELF_RELATIVE 0x8000
#define SE_DACL_AUTO_INHERITED 0x0400
#define GENERIC_ALL 0x10000000u
#define FILE_ALL_ACCESS 0x001F01FFu
#define ACL_REVISION 2
#define ACCESS_ALLOWED_ACE_TYPE 0
#define ACCESS_DENIED_ACE_TYPE 1

static const SID_L *effective_user_sid(void)
{
    static struct {
        BYTE Revision, SubAuthorityCount;
        BYTE IdentifierAuthority[6];
        DWORD SubAuthority[4];
    } sid;
    static int ready;
    if (!ready) {
        sid.Revision = SID_REVISION;
        sid.SubAuthorityCount = 4;
        sid.IdentifierAuthority[5] = 5; /* SECURITY_NT_AUTHORITY */
        sid.SubAuthority[0] = 21;       /* SECURITY_NT_NON_UNIQUE */
        sid.SubAuthority[1] = (DWORD)geteuid();
        sid.SubAuthority[2] = (DWORD)getegid();
        sid.SubAuthority[3] = 1000;
        ready = 1;
    }
    return (const SID_L *)&sid;
}

/* One ACCESS_ALLOWED ACE for the user, in a 40-byte ACL. */
static void put_dacl(uint8_t *acl, const SID_L *sid, DWORD sidlen)
{
    acl[0] = ACL_REVISION;
    acl[1] = 0;
    *(WORD *)(acl + 2) = (WORD)(8 + 8 + sidlen);
    *(WORD *)(acl + 4) = 1;
    *(WORD *)(acl + 6) = 0;
    acl[8] = ACCESS_ALLOWED_ACE_TYPE;
    acl[9] = 0;
    *(WORD *)(acl + 10) = (WORD)(8 + sidlen);
    *(DWORD *)(acl + 12) = GENERIC_ALL | FILE_ALL_ACCESS;
    memcpy(acl + 16, sid, sidlen);
}

API(advapi32, DWORD, GetSecurityInfo,
    (HANDLE handle, int object_type, DWORD info, void **owner, void **group, void **dacl, void **sacl,
     void **sd_out))
{
    (void)object_type;
    if (!sd_out)
        return ERR_INVALID_PARAMETER;
    *sd_out = NULL;
    if (owner)
        *owner = NULL;
    if (group)
        *group = NULL;
    if (dacl)
        *dacl = NULL;
    if (sacl)
        *sacl = NULL;
    if (handle != (HANDLE)(intptr_t)-1 && handle != INVALID_HANDLE_VALUE && !aw_handle_object(handle))
        return ERR_INVALID_HANDLE;
    const SID_L *sid = effective_user_sid();
    DWORD sidlen = 8 + 4 * (DWORD)sid->SubAuthorityCount;
    DWORD aclsize = 8 + 8 + sidlen;
    DWORD size = 20 + sidlen + sidlen + aclsize;
    uint8_t *sd = calloc(1, size);
    if (!sd)
        return 8; /* ERROR_NOT_ENOUGH_MEMORY */
    sd[0] = SECURITY_DESCRIPTOR_REVISION;
    sd[1] = 0;
    WORD control = SE_SELF_RELATIVE | SE_DACL_PRESENT | SE_DACL_AUTO_INHERITED;
    memcpy(sd + 2, &control, 2);
    DWORD off_owner = 20, off_group = 20 + sidlen, off_dacl = 20 + sidlen + sidlen;
    memcpy(sd + 4, &off_owner, 4);
    memcpy(sd + 8, &off_group, 4);
    DWORD off_sacl = 0;
    memcpy(sd + 12, &off_sacl, 4);
    memcpy(sd + 16, &off_dacl, 4);
    memcpy(sd + off_owner, sid, sidlen);
    memcpy(sd + off_group, sid, sidlen);
    put_dacl(sd + off_dacl, sid, sidlen);
    if (owner && (info & 1))
        *owner = sd + off_owner;
    if (group && (info & 2))
        *group = sd + off_group;
    if (dacl && (info & 4))
        *dacl = sd + off_dacl;
    *sd_out = sd;
    return ERROR_SUCCESS;
}

API(advapi32, DWORD, SetSecurityInfo,
    (HANDLE handle, int object_type, DWORD info, const void *owner, const void *group, const void *dacl,
     const void *sacl))
{
    (void)object_type;
    (void)info;
    (void)owner;
    (void)group;
    (void)dacl;
    (void)sacl;
    if (handle != (HANDLE)(intptr_t)-1 && handle != INVALID_HANDLE_VALUE && !aw_handle_object(handle))
        return ERR_INVALID_HANDLE;
    return ERROR_SUCCESS;
}

/* EXPLICIT_ACCESS_A (x64): access mask, access mode, inheritance, then a TRUSTEE_A (pMultipleTrustee,
 * operation, form, type, ptstrName). The ACL is one block: header plus one ACE per entry. */
typedef struct {
    DWORD access, mode, inheritance;
    AW_PAD64(pad)
    void *multiple;
    DWORD operation, form, type;
    AW_PAD64(pad2)
    void *name;
} EXPLICIT_ACCESS_A_L;
_Static_assert(sizeof(EXPLICIT_ACCESS_A_L) == (AW_X86 ? 32 : 48), "EXPLICIT_ACCESS_A layout");

API(advapi32, DWORD, SetEntriesInAclA,
    (DWORD count, const EXPLICIT_ACCESS_A_L *entries, const void *old_acl, void **new_acl))
{
    (void)old_acl;
    if (!new_acl || (count && !entries))
        return ERR_INVALID_PARAMETER;
    *new_acl = NULL;
    DWORD size = 8, naces = 0;
    for (DWORD i = 0; i < count; i++) {
        const EXPLICIT_ACCESS_A_L *e = &entries[i];
        if (e->multiple || e->operation || e->form != 0 /* TRUSTEE_IS_SID */ || !e->name)
            return ERR_INVALID_PARAMETER;
        if (e->mode == 4) /* REVOKE_ACCESS: nothing to revoke from an ACL this function builds */
            continue;
        if (e->mode != 1 && e->mode != 2 && e->mode != 3) /* GRANT / SET / DENY */
            return ERR_INVALID_PARAMETER;
        const SID_L *sid = e->name;
        if (sid->Revision != SID_REVISION || sid->SubAuthorityCount > SID_MAX_SUB_AUTHORITIES)
            return 1337; /* ERROR_INVALID_SID */
        size += 8 + sid_length(sid);
        naces++;
    }
    if (size > 0xFFFF)
        return 1336; /* ERROR_INVALID_ACL */
    uint8_t *acl = calloc(1, size);
    if (!acl)
        return 8;
    acl[0] = ACL_REVISION;
    *(WORD *)(acl + 2) = (WORD)size;
    *(WORD *)(acl + 4) = (WORD)naces;
    DWORD off = 8;
    for (DWORD i = 0; i < count; i++) {
        const EXPLICIT_ACCESS_A_L *e = &entries[i];
        if (e->mode == 4)
            continue;
        const SID_L *sid = e->name;
        DWORD sidlen = sid_length(sid);
        acl[off + 0] = (uint8_t)(e->mode == 3 ? ACCESS_DENIED_ACE_TYPE : ACCESS_ALLOWED_ACE_TYPE);
        acl[off + 1] = (uint8_t)e->inheritance;
        *(WORD *)(acl + off + 2) = (WORD)(8 + sidlen);
        *(DWORD *)(acl + off + 4) = e->access;
        memcpy(acl + off + 8, sid, sidlen);
        off += 8 + sidlen;
    }
    *new_acl = acl;
    return ERROR_SUCCESS;
}

/* ---- trustees, named security, tokens -------------------------------------------------------- */

/* TRUSTEE_W / TRUSTEE_A: pMultipleTrustee, operation, form, type, ptstrName (the layouts of the
 * A and W forms are the same; with TRUSTEE_IS_SID the name field holds the SID in both) */
typedef struct {
    void *multiple;
    DWORD operation, form, type;
    AW_PAD64(pad)
    void *name;
} TRUSTEE_L;

#define TRUSTEE_IS_SID 0
#define TRUSTEE_IS_UNKNOWN 0

API(advapi32, DWORD, SetEntriesInAclW,
    (DWORD count, const EXPLICIT_ACCESS_A_L *entries, const void *old_acl, void **new_acl))
{
    return __aw_advapi32_SetEntriesInAclA(count, entries, old_acl, new_acl);
}

API(advapi32, void, BuildTrusteeWithSidW, (TRUSTEE_L *t, void *sid))
{
    if (!t)
        return;
    t->multiple = NULL;
    t->operation = 0; /* NO_MULTIPLE_TRUSTEE */
    t->form = TRUSTEE_IS_SID;
    t->type = TRUSTEE_IS_UNKNOWN;
    t->name = sid;
}

API(advapi32, void, BuildTrusteeWithSidA, (TRUSTEE_L *t, void *sid))
{
    __aw_advapi32_BuildTrusteeWithSidW(t, sid);
}

/* The one SID this runtime hands out is the effective user's: it maps to the Unix account, in the
 * computer's domain (the NetBIOS computer name, as for a local Windows account). Every other SID is
 * not mapped, as Windows reports for a SID with no account. */
BOOL WINAPI __aw_kernel32_GetComputerNameW(WCHAR *buf, DWORD *size);

static int sid_is_user(const void *sid)
{
    const SID_L *u = effective_user_sid();
    return sid && sid_length(sid) == sid_length(u) && memcmp(sid, u, sid_length(u)) == 0;
}

/* the account and domain names, as malloc'd UTF-16 strings */
static int account_names(WCHAR **acct, WCHAR **domain)
{
    aw_passwd pw;
    const char *name = aw_getpwuid(getuid(), &pw) == 0 ? pw.name : getenv("USER");
    if (!name)
        name = getenv("LOGNAME");
    *acct = aw_u2w(name ? name : "", -1);
    WCHAR host[64];
    DWORD n = 64;
    if (!__aw_kernel32_GetComputerNameW(host, &n))
        aw_u2w_buf("WORKGROUP", -1, host, 63);
    size_t hl = (aw_wcslen(host) + 1) * sizeof(WCHAR);
    *domain = malloc(hl);
    if (*domain)
        memcpy(*domain, host, hl);
    if (!*acct || !*domain) {
        free(*acct);
        free(*domain);
        return 0;
    }
    return 1;
}

/* one string result: on success *cch is the length without the terminator; when the buffer is
 * missing or too small, *cch is the size needed with it and the caller fails */
static int put_name_w(const WCHAR *s, WCHAR *buf, DWORD *cch)
{
    DWORD n = (DWORD)aw_wcslen(s);
    if (!buf || *cch <= n) {
        *cch = n + 1;
        return 0;
    }
    memcpy(buf, s, (n + 1) * sizeof(WCHAR));
    *cch = n;
    return 1;
}

static int put_name_a(const WCHAR *s, char *buf, DWORD *cch)
{
    char *u = aw_w2u(s, -1);
    if (!u)
        return 0;
    DWORD n = (DWORD)strlen(u);
    int ok = buf && *cch > n;
    if (ok) {
        memcpy(buf, u, n + 1);
        *cch = n;
    } else {
        *cch = n + 1;
    }
    free(u);
    return ok;
}

static BOOL lookup_account_sid(const void *sid, void *name, DWORD *cch_name, void *domain, DWORD *cch_domain,
                               DWORD *use, int wide)
{
    if (!sid_is_user(sid)) {
        aw_set_last_error(1332); /* ERROR_NONE_MAPPED */
        return FALSE;
    }
    if (!cch_name || !cch_domain)
        return fail(ERR_INVALID_PARAMETER), FALSE;
    WCHAR *acct, *dom;
    if (!account_names(&acct, &dom))
        return fail(8), FALSE; /* ERROR_NOT_ENOUGH_MEMORY */
    int ok_n = wide ? put_name_w(acct, name, cch_name) : put_name_a(acct, name, cch_name);
    int ok_d = wide ? put_name_w(dom, domain, cch_domain) : put_name_a(dom, domain, cch_domain);
    free(acct);
    free(dom);
    if (use)
        *use = 1; /* SidTypeUser */
    if (!ok_n || !ok_d)
        return fail(ERR_INSUFFICIENT_BUFFER), FALSE;
    return TRUE;
}

API(advapi32, BOOL, LookupAccountSidW, (const WCHAR *system, const void *sid, WCHAR *name, DWORD *cch_name,
                                        WCHAR *domain, DWORD *cch_domain, DWORD *use))
{
    (void)system;
    return lookup_account_sid(sid, name, cch_name, domain, cch_domain, use, 1);
}

API(advapi32, BOOL, LookupAccountSidA, (const char *system, const void *sid, char *name, DWORD *cch_name,
                                        char *domain, DWORD *cch_domain, DWORD *use))
{
    (void)system;
    return lookup_account_sid(sid, name, cch_name, domain, cch_domain, use, 0);
}

/* Tokens are pseudo handles (OpenProcessToken); duplicating one makes another like it. There is no
 * impersonation to model, so ImpersonateLoggedOnUser accepts the token and RevertToSelf reports
 * that nothing is in force any more. */
API(advapi32, BOOL, DuplicateToken, (HANDLE token, int level, HANDLE *out))
{
    (void)level;
    if (!aw_handle_object(token))
        return fail(ERR_INVALID_HANDLE), FALSE;
    if (!out)
        return fail(ERR_INVALID_PARAMETER), FALSE;
    aw_object *o = aw_object_new(H_FILE);
    HANDLE h = o ? aw_handle_alloc(H_FILE, o) : NULL;
    if (!h) {
        free(o);
        aw_set_last_error(8);
        return FALSE;
    }
    *out = h;
    aw_set_last_error(0);
    return TRUE;
}

API(advapi32, BOOL, ImpersonateLoggedOnUser, (HANDLE token))
{
    if (!aw_handle_object(token)) {
        aw_set_last_error(ERR_INVALID_HANDLE);
        return FALSE;
    }
    return TRUE;
}

API(advapi32, BOOL, RevertToSelf, (void)) { return TRUE; }

/* Named security info over the same descriptors GetSecurityInfo builds: every name answers as the
 * effective user's own object would. */
API(advapi32, DWORD, GetNamedSecurityInfoW, (const WCHAR *name, int object_type, DWORD info, void **owner,
                                             void **group, void **dacl, void **sacl, void **sd_out))
{
    (void)name;
    return __aw_advapi32_GetSecurityInfo((HANDLE)(intptr_t)-1, object_type, info, owner, group, dacl, sacl,
                                         sd_out);
}

API(advapi32, DWORD, SetNamedSecurityInfoW, (const WCHAR *name, int object_type, DWORD info, const void *owner,
                                             const void *group, const void *dacl, const void *sacl))
{
    (void)name;
    return __aw_advapi32_SetSecurityInfo((HANDLE)(intptr_t)-1, object_type, info, owner, group, dacl, sacl);
}

/* The rights an ACL gives a trustee: the ACEs for its SID or for Everyone, in order, an access-denied
 * ACE taking away what no earlier ACE granted (inherit-only ACEs do not apply to the object). A
 * trustee given by name is the effective user, the only account there is. A NULL ACL grants all. */
#define INHERIT_ONLY_ACE 0x08
static const BYTE world_sid[12] = {SID_REVISION, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0}; /* S-1-1-0 */

API(advapi32, DWORD, GetEffectiveRightsFromAclW, (const void *acl, const TRUSTEE_L *trustee, DWORD *mask))
{
    if (!trustee || !mask || trustee->multiple)
        return ERR_INVALID_PARAMETER;
    if (!acl) {
        *mask = 0x001FFFFFu; /* STANDARD_RIGHTS_ALL | SPECIFIC_RIGHTS_ALL */
        return ERROR_SUCCESS;
    }
    const void *who = trustee->form == TRUSTEE_IS_SID ? trustee->name : effective_user_sid();
    if (!who)
        return ERR_INVALID_PARAMETER;
    const BYTE *a = acl;
    WORD size = *(const WORD *)(a + 2), count = *(const WORD *)(a + 4);
    DWORD allowed = 0, denied = 0, off = 8;
    for (WORD i = 0; i < count && off + 8 <= size; i++) {
        BYTE type = a[off], flags = a[off + 1];
        WORD len = *(const WORD *)(a + off + 2);
        if (len < 8 || off + len > size)
            return 1336; /* ERROR_INVALID_ACL */
        DWORD m = *(const DWORD *)(a + off + 4);
        const SID_L *sid = (const SID_L *)(a + off + 8);
        if ((type == ACCESS_ALLOWED_ACE_TYPE || type == ACCESS_DENIED_ACE_TYPE) && !(flags & INHERIT_ONLY_ACE) &&
            len >= 8 + 8 && len >= 8 + sid_length(sid)) {
            DWORD sl = sid_length(sid);
            int match = (sl == sid_length(who) && !memcmp(sid, who, sl)) ||
                        (sl == sizeof world_sid && !memcmp(sid, world_sid, sl));
            if (match) {
                if (type == ACCESS_ALLOWED_ACE_TYPE)
                    allowed |= m & ~denied;
                else
                    denied |= m & ~allowed;
            }
        }
        off += len;
    }
    *mask = allowed;
    return ERROR_SUCCESS;
}

API(advapi32, BOOL, CreateProcessWithLogonW,
    (const WCHAR *user, const WCHAR *domain, const WCHAR *password, DWORD flags, const WCHAR *program,
     WCHAR *cmdline, DWORD cflags, void *env, const WCHAR *dir, const void *si, void *pi))
{
    (void)user;
    (void)domain;
    (void)password;
    (void)flags;
    (void)program;
    (void)cmdline;
    (void)cflags;
    (void)env;
    (void)dir;
    (void)si;
    (void)pi;
    /* logon sessions do not exist here; callers that ask for one get the call-not-implemented error */
    aw_set_last_error(120);
    return FALSE;
}

/* ---- kernel object security through the accessor API ------------------------------------- */
/* The runtime has no per-object access model; a kernel object's security is the same effective
 * user's descriptor GetSecurityInfo builds. GetKernelObjectSecurity writes that self-relative
 * descriptor into the caller's buffer and reports the required size as Windows does. */
#define SE_OWNER_DEFAULTED 0x0002
#define SE_GROUP_DEFAULTED 0x0004
API(advapi32, BOOL, GetKernelObjectSecurity, (HANDLE handle, DWORD info, void *sd, DWORD len, DWORD *needed))
{
    if (!needed || (handle != (HANDLE)(intptr_t)-1 && handle != INVALID_HANDLE_VALUE && !aw_handle_object(handle)))
        return fail(ERR_INVALID_PARAMETER), FALSE;
    const SID_L *sid = effective_user_sid();
    DWORD sidlen = 8 + 4 * (DWORD)sid->SubAuthorityCount;
    int want_owner = (info & 1) != 0, want_group = (info & 2) != 0;
    int want_dacl = (info & 4) != 0, want_sacl = (info & (8 | 0x10)) != 0;
    DWORD daclsize = 8 + 8 + sidlen; /* one allowed ACE for the user */
    DWORD saclsize = 28;             /* one mandatory label ACE (medium integrity, no-write-up) */
    DWORD size = 20;
    DWORD off_owner = 0, off_group = 0, off_sacl = 0, off_dacl = 0;
    if (want_owner) {
        off_owner = size;
        size += sidlen;
    }
    if (want_group) {
        off_group = size;
        size += sidlen;
    }
    if (want_sacl) {
        off_sacl = size;
        size += saclsize;
    }
    if (want_dacl) {
        off_dacl = size;
        size += daclsize;
    }
    *needed = size;
    if (!sd || len < size)
        return fail(ERR_INSUFFICIENT_BUFFER), FALSE;
    uint8_t *out = sd;
    memset(out, 0, size);
    out[0] = SECURITY_DESCRIPTOR_REVISION;
    WORD control = SE_SELF_RELATIVE;
    if (want_dacl)
        control |= SE_DACL_PRESENT | SE_DACL_AUTO_INHERITED;
    if (want_sacl)
        control |= SE_SACL_PRESENT;
    memcpy(out + 2, &control, 2);
    memcpy(out + 4, &off_owner, 4);
    memcpy(out + 8, &off_group, 4);
    memcpy(out + 12, &off_sacl, 4);
    memcpy(out + 16, &off_dacl, 4);
    if (want_owner)
        memcpy(out + off_owner, sid, sidlen);
    if (want_group)
        memcpy(out + off_group, sid, sidlen);
    if (want_dacl)
        put_dacl(out + off_dacl, sid, sidlen);
    if (want_sacl) {
        uint8_t *sacl = out + off_sacl;
        sacl[0] = ACL_REVISION;
        *(WORD *)(sacl + 2) = (WORD)saclsize;
        *(WORD *)(sacl + 4) = 1;
        uint8_t *ace = sacl + 8;
        ace[0] = 0x11; /* SYSTEM_MANDATORY_LABEL_ACE_TYPE */
        ace[1] = 0;
        *(WORD *)(ace + 2) = 20;
        *(DWORD *)(ace + 4) = 1; /* SYSTEM_MANDATORY_LABEL_NO_WRITE_UP */
        /* S-1-16-8192: Medium Mandatory Level */
        ace[8] = SID_REVISION;
        ace[9] = 1;
        ace[10] = 0; ace[11] = 0; ace[12] = 0; ace[13] = 0; ace[14] = 0; ace[15] = 16;
        *(DWORD *)(ace + 16) = 0x2000;
    }
    return TRUE;
}

API(advapi32, BOOL, SetKernelObjectSecurity, (HANDLE handle, DWORD info, const void *sd))
{
    (void)info;
    if (!sd || (handle != (HANDLE)(intptr_t)-1 && handle != INVALID_HANDLE_VALUE && !aw_handle_object(handle)) ||
        *(const BYTE *)sd != SECURITY_DESCRIPTOR_REVISION)
        return fail(ERR_INVALID_PARAMETER), FALSE;
    return TRUE;
}
