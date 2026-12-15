/* kernel32: the local atom table (AddAtom, FindAtom, GetAtomName, DeleteAtom).
 * String atoms are 0xC000..0xFFFF, case-insensitive and reference counted; "#n" and MAKEINTATOM(n)
 * name the integer atom n (1..0xBFFF), which is not stored. */
#include "aw.h"
#include <pthread.h>

#define ERR_INVALID_HANDLE 6
#define ERR_NOT_ENOUGH_MEMORY 8
#define ERR_FILE_NOT_FOUND 2
#define ERR_INVALID_PARAMETER 87
#define ERR_INSUFFICIENT_BUFFER 122
#define FIRST_STRING_ATOM 0xC000u
#define MAX_ATOMS 0x4000
#define MAX_ATOM_LEN 255

static struct atom {
    WCHAR *name;
    unsigned refs;
} *atoms;
static int natoms;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

/* >0: an integer atom; 0: a string; <0: not a valid atom name */
static int integer_atom(const WCHAR *s)
{
    if ((uintptr_t)s < 0x10000)
        return (uintptr_t)s && (uintptr_t)s < FIRST_STRING_ATOM ? (int)(uintptr_t)s : -1;
    if (s[0] != '#')
        return 0;
    unsigned v = 0;
    const WCHAR *p = s + 1;
    for (; *p >= '0' && *p <= '9' && v < FIRST_STRING_ATOM; p++)
        v = v * 10 + (*p - '0');
    return *p ? 0 : v && v < FIRST_STRING_ATOM ? (int)v : -1;
}

static WCHAR fold(WCHAR c) { return c >= 'a' && c <= 'z' ? (WCHAR)(c - 32) : c; }

static int find_locked(const WCHAR *s)
{
    for (int i = 0; i < natoms; i++) {
        const WCHAR *a = atoms[i].name, *b = s;
        if (!a)
            continue;
        while (*a && fold(*a) == fold(*b))
            a++, b++;
        if (!*a && !*b)
            return i;
    }
    return -1;
}

static ATOM add(const WCHAR *s)
{
    int n = integer_atom(s);
    if (n)
        return n > 0 ? (ATOM)n : (aw_set_last_error(ERR_INVALID_PARAMETER), (ATOM)0);
    size_t len = aw_wcslen(s);
    if (!len || len > MAX_ATOM_LEN)
        return aw_set_last_error(ERR_INVALID_PARAMETER), (ATOM)0;
    ATOM r = 0;
    pthread_mutex_lock(&lock);
    int i = find_locked(s);
    if (i < 0) {
        for (i = 0; i < natoms && atoms[i].name; i++)
            ;
        if (i == natoms && natoms < MAX_ATOMS) {
            struct atom *grown = realloc(atoms, (size_t)(natoms + 1) * sizeof *atoms);
            if (grown) {
                atoms = grown;
                atoms[natoms].name = NULL;
                atoms[natoms++].refs = 0;
            }
        }
        WCHAR *copy = i < natoms ? malloc((len + 1) * sizeof *copy) : NULL;
        if (copy) {
            memcpy(copy, s, (len + 1) * sizeof *copy);
            atoms[i].name = copy;
            atoms[i].refs = 0;
        } else
            i = -1;
    }
    if (i >= 0) {
        atoms[i].refs++;
        r = (ATOM)(FIRST_STRING_ATOM + i);
    }
    pthread_mutex_unlock(&lock);
    if (!r)
        aw_set_last_error(ERR_NOT_ENOUGH_MEMORY);
    return r;
}

static ATOM find(const WCHAR *s)
{
    int n = integer_atom(s);
    if (n)
        return n > 0 ? (ATOM)n : (aw_set_last_error(ERR_INVALID_PARAMETER), (ATOM)0);
    pthread_mutex_lock(&lock);
    int i = find_locked(s);
    pthread_mutex_unlock(&lock);
    if (i < 0)
        return aw_set_last_error(ERR_FILE_NOT_FOUND), (ATOM)0;
    return (ATOM)(FIRST_STRING_ATOM + i);
}

static UINT name_of(ATOM a, WCHAR *out, int cch)
{
    WCHAR tmp[MAX_ATOM_LEN + 1];
    int len = 0;
    if (!out || cch <= 0)
        return aw_set_last_error(ERR_INSUFFICIENT_BUFFER), 0;
    if (a && a < FIRST_STRING_ATOM) {
        char num[8];
        len = snprintf(num, sizeof num, "#%u", (unsigned)a);
        for (int i = 0; i <= len; i++)
            tmp[i] = (WCHAR)num[i];
    } else {
        pthread_mutex_lock(&lock);
        int i = (int)a - (int)FIRST_STRING_ATOM;
        if (i >= 0 && i < natoms && atoms[i].name) {
            len = (int)aw_wcslen(atoms[i].name);
            memcpy(tmp, atoms[i].name, (size_t)(len + 1) * sizeof *tmp);
        }
        pthread_mutex_unlock(&lock);
    }
    if (!len)
        return aw_set_last_error(ERR_INVALID_HANDLE), 0;
    if (len >= cch)
        len = cch - 1;
    memcpy(out, tmp, (size_t)len * sizeof *out);
    out[len] = 0;
    return (UINT)len;
}

static const WCHAR *wide(const char *s, WCHAR **owned)
{
    *owned = (uintptr_t)s < 0x10000 ? NULL : aw_u2w(s, -1);
    return *owned ? *owned : (const WCHAR *)s;
}

API(kernel32, BOOL, InitAtomTable, (DWORD size))
{
    (void)size;
    return TRUE;
}

API(kernel32, ATOM, AddAtomW, (const WCHAR *s)) { return add(s); }
API(kernel32, ATOM, FindAtomW, (const WCHAR *s)) { return find(s); }
API(kernel32, UINT, GetAtomNameW, (ATOM a, WCHAR *out, int cch)) { return name_of(a, out, cch); }

API(kernel32, ATOM, AddAtomA, (const char *s))
{
    WCHAR *own;
    ATOM r = add(wide(s, &own));
    free(own);
    return r;
}

API(kernel32, ATOM, FindAtomA, (const char *s))
{
    WCHAR *own;
    ATOM r = find(wide(s, &own));
    free(own);
    return r;
}

API(kernel32, UINT, GetAtomNameA, (ATOM a, char *out, int cch))
{
    WCHAR w[MAX_ATOM_LEN + 1];
    if (!out || cch <= 0)
        return aw_set_last_error(ERR_INSUFFICIENT_BUFFER), 0;
    UINT n = name_of(a, w, MAX_ATOM_LEN + 1);
    if (!n)
        return 0;
    char *u = aw_w2u(w, (int)n);
    size_t len = u ? strlen(u) : 0;
    if (len >= (size_t)cch)
        len = (size_t)cch - 1;
    if (len)
        memcpy(out, u, len);
    out[len] = 0;
    free(u);
    return (UINT)len;
}

/* returns 0 on success, the atom itself on failure */
API(kernel32, ATOM, DeleteAtom, (ATOM a))
{
    if (a < FIRST_STRING_ATOM)
        return 0;
    ATOM r = a;
    pthread_mutex_lock(&lock);
    int i = (int)a - (int)FIRST_STRING_ATOM;
    if (i < natoms && atoms[i].name) {
        if (!--atoms[i].refs) {
            free(atoms[i].name);
            atoms[i].name = NULL;
        }
        r = 0;
    }
    pthread_mutex_unlock(&lock);
    if (r)
        aw_set_last_error(ERR_INVALID_HANDLE);
    return r;
}
