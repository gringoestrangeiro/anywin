/* Body of the shlwapi path helpers, included twice by shlwapi_path.c: once with CH = WCHAR and
 * SUF = W, once with CH = char and SUF = A (narrow strings are UTF-8, where '\\', '/', ':', '.',
 * '"' and ' ' never occur inside a multi-byte character, so byte-wise scanning is exact).
 * Expects: CH, SUF, P_LEN(s), P_ATTR(s) (GetFileAttributes of the path), P_CANON(dst, src). */

static int CAT(is_sep_, SUF)(CH c) { return c == '\\' || c == '/'; }

/* the drive or UNC root: "X:\", "X:", "\", "\\server\share\" ; returns its length */
static size_t CAT(root_len_, SUF)(const CH *p)
{
    if (!p || !*p)
        return 0;
    if (p[0] && p[1] == ':')
        return CAT(is_sep_, SUF)(p[2]) ? 3 : 2;
    if (CAT(is_sep_, SUF)(p[0]) && CAT(is_sep_, SUF)(p[1])) { /* \\server\share\ */
        size_t i = 2;
        for (int part = 0; part < 2 && p[i]; part++) {
            while (p[i] && !CAT(is_sep_, SUF)(p[i]))
                i++;
            if (p[i])
                i++;
        }
        return i;
    }
    return CAT(is_sep_, SUF)(p[0]) ? 1 : 0;
}

API2(shlwapi, CH *, FN(PathFindFileName), (const CH *path))
{
    if (!path)
        return NULL;
    const CH *last = path;
    for (const CH *p = path; *p; p++)
        if ((CAT(is_sep_, SUF)(*p) || *p == ':') && p[1] && !CAT(is_sep_, SUF)(p[1]))
            last = p + 1;
    return (CH *)last;
}

/* the last '.' of the last component; spaces and separators start the search again */
API2(shlwapi, CH *, FN(PathFindExtension), (const CH *path))
{
    if (!path)
        return NULL;
    const CH *dot = NULL, *p = path;
    for (; *p; p++) {
        if (CAT(is_sep_, SUF)(*p) || *p == ' ')
            dot = NULL;
        else if (*p == '.')
            dot = p;
    }
    return (CH *)(dot ? dot : p);
}

API2(shlwapi, BOOL, FN(PathIsRelative), (const CH *path))
{
    if (!path || !*path)
        return TRUE;
    return !(CAT(is_sep_, SUF)(path[0]) || (path[0] && path[1] == ':'));
}

API2(shlwapi, BOOL, FN(PathIsUNC), (const CH *path))
{
    return path && CAT(is_sep_, SUF)(path[0]) && CAT(is_sep_, SUF)(path[1]) && path[2] != '?';
}

API2(shlwapi, BOOL, FN(PathIsRoot), (const CH *path))
{
    if (!path || !*path)
        return FALSE;
    size_t r = CAT(root_len_, SUF)(path);
    if (!r || path[r])
        return FALSE;
    return path[1] == ':' ? r == 3 : TRUE; /* "X:" alone is not a root, "X:\" is */
}

API2(shlwapi, BOOL, FN(PathIsFileSpec), (const CH *path))
{
    if (!path)
        return FALSE;
    for (const CH *p = path; *p; p++)
        if (CAT(is_sep_, SUF)(*p) || *p == ':')
            return FALSE;
    return TRUE;
}

/* removes the last component and the separator before it, keeping the root */
API2(shlwapi, BOOL, FN(PathRemoveFileSpec), (CH *path))
{
    if (!path)
        return FALSE;
    CH *p = path, *spec = path;
    if (CAT(is_sep_, SUF)(*p)) /* a leading "\" or "\\" stays */
        spec = ++p;
    if (CAT(is_sep_, SUF)(*p))
        spec = ++p;
    for (; *p; p++) {
        if (CAT(is_sep_, SUF)(*p))
            spec = p;
        else if (*p == ':') { /* "X:\": the separator after the drive is part of the root */
            spec = p + 1;
            if (CAT(is_sep_, SUF)(p[1]))
                spec = ++p + 1;
        }
    }
    if (!*spec)
        return FALSE;
    *spec = 0;
    return TRUE;
}

API2(shlwapi, BOOL, FN(PathStripToRoot), (CH *path))
{
    if (!path)
        return FALSE;
    size_t r = CAT(root_len_, SUF)(path);
    path[r] = 0;
    return r != 0;
}

API2(shlwapi, void, FN(PathStripPath), (CH *path))
{
    if (!path)
        return;
    CH *f = CAT(__aw_shlwapi_PathFindFileName, SUF)(path);
    if (f != path)
        memmove(path, f, (P_LEN(f) + 1) * sizeof(CH));
}

API2(shlwapi, void, FN(PathRemoveExtension), (CH *path))
{
    if (path)
        *CAT(__aw_shlwapi_PathFindExtension, SUF)(path) = 0;
}

/* replaces (or adds) the extension; FALSE when the result would not fit in MAX_PATH */
API2(shlwapi, BOOL, FN(PathRenameExtension), (CH *path, const CH *ext))
{
    if (!path || !ext)
        return FALSE;
    CH *e = CAT(__aw_shlwapi_PathFindExtension, SUF)(path);
    size_t keep = (size_t)(e - path), el = P_LEN(ext);
    if (keep + el >= AW_MAX_PATH)
        return FALSE;
    memcpy(e, ext, (el + 1) * sizeof(CH));
    return TRUE;
}

/* a pointer to the terminating NUL, after adding "\" when the path does not end with one */
API2(shlwapi, CH *, FN(PathAddBackslash), (CH *path))
{
    if (!path)
        return NULL;
    size_t n = P_LEN(path);
    if (n && !CAT(is_sep_, SUF)(path[n - 1])) {
        if (n + 1 >= AW_MAX_PATH)
            return NULL;
        path[n++] = '\\';
        path[n] = 0;
    }
    return path + n;
}

/* drops one trailing "\" unless it belongs to a root; returns where the string now ends (the last
 * character when nothing was removed) */
API2(shlwapi, CH *, FN(PathRemoveBackslash), (CH *path))
{
    if (!path)
        return NULL;
    size_t n = P_LEN(path);
    if (!n)
        return path;
    CH *last = path + n - 1;
    if (*last == '\\' && !CAT(__aw_shlwapi_PathIsRoot, SUF)(path))
        *last = 0;
    return last;
}

API2(shlwapi, BOOL, FN(PathFileExists), (const CH *path))
{
    return path && P_ATTR(path) != 0xFFFFFFFFu;
}

API2(shlwapi, BOOL, FN(PathIsDirectory), (const CH *path))
{
    if (!path)
        return FALSE;
    DWORD a = P_ATTR(path);
    return a != 0xFFFFFFFFu && (a & 0x10) ? 0x10 : FALSE; /* FILE_ATTRIBUTE_DIRECTORY */
}

/* "dir" + "file" joined by one "\" and canonicalised; an absolute file replaces dir, a file that
 * starts with "\" goes below dir's root. dest may be dir. */
API2(shlwapi, CH *, FN(PathCombine), (CH *dest, const CH *dir, const CH *file))
{
    if (!dest)
        return NULL;
    if (!dir && !file) {
        dest[0] = 0;
        return NULL;
    }
    CH tmp[AW_MAX_PATH * 2 + 2];
    size_t n = 0;
    if (!file || !*file) {
        n = P_LEN(dir);
        if (n >= AW_MAX_PATH)
            goto toolong;
        memcpy(tmp, dir, (n + 1) * sizeof(CH));
    } else if (!dir || !*dir || (file[0] && file[1] == ':') || CAT(__aw_shlwapi_PathIsUNC, SUF)(file)) {
        n = P_LEN(file);
        if (n >= AW_MAX_PATH)
            goto toolong;
        memcpy(tmp, file, (n + 1) * sizeof(CH));
    } else {
        size_t dl = CAT(is_sep_, SUF)(file[0]) ? CAT(root_len_, SUF)(dir) : P_LEN(dir);
        size_t fl = P_LEN(file);
        if (dl + fl + 1 >= AW_MAX_PATH)
            goto toolong;
        memcpy(tmp, dir, dl * sizeof(CH));
        n = dl;
        if (CAT(is_sep_, SUF)(file[0])) {
            while (CAT(is_sep_, SUF)(*file))
                file++;
            fl = P_LEN(file);
            if (n && !CAT(is_sep_, SUF)(tmp[n - 1]))
                tmp[n++] = '\\';
        } else if (n && !CAT(is_sep_, SUF)(tmp[n - 1])) {
            tmp[n++] = '\\';
        }
        memcpy(tmp + n, file, (fl + 1) * sizeof(CH));
    }
    if (!P_CANON(dest, tmp))
        goto toolong;
    return dest;
toolong:
    dest[0] = 0;
    return NULL;
}

/* appends `more` with one "\" between them; leading separators of a relative `more` are dropped */
API2(shlwapi, BOOL, FN(PathAppend), (CH *path, const CH *more))
{
    if (!path || !more)
        return FALSE;
    if (!CAT(__aw_shlwapi_PathIsUNC, SUF)(more) && !(more[0] && more[1] == ':'))
        while (CAT(is_sep_, SUF)(*more))
            more++;
    return CAT(__aw_shlwapi_PathCombine, SUF)(path, path, more) != NULL;
}

API2(shlwapi, BOOL, FN(PathUnquoteSpaces), (CH *path))
{
    if (!path || path[0] != '"')
        return FALSE;
    size_t n = P_LEN(path);
    if (n < 2 || path[n - 1] != '"')
        return FALSE;
    memmove(path, path + 1, (n - 2) * sizeof(CH));
    path[n - 2] = 0;
    return TRUE;
}

API2(shlwapi, BOOL, FN(PathQuoteSpaces), (CH *path))
{
    if (!path)
        return FALSE;
    size_t n = P_LEN(path);
    int space = 0;
    for (size_t i = 0; i < n; i++)
        if (path[i] == ' ')
            space = 1;
    if (!space)
        return FALSE;
    if (n + 3 > AW_MAX_PATH)
        return FALSE;
    memmove(path + 1, path, n * sizeof(CH));
    path[0] = '"';
    path[n + 1] = '"';
    path[n + 2] = 0;
    return TRUE;
}

/* the arguments of a command line: after the first space outside quotes */
API2(shlwapi, CH *, FN(PathGetArgs), (const CH *path))
{
    if (!path)
        return NULL;
    int quoted = 0;
    for (; *path; path++) {
        if (*path == '"')
            quoted = !quoted;
        else if (*path == ' ' && !quoted)
            return (CH *)path + 1;
    }
    return (CH *)path;
}

API2(shlwapi, void, FN(PathRemoveArgs), (CH *path))
{
    if (!path)
        return;
    CH *a = CAT(__aw_shlwapi_PathGetArgs, SUF)(path);
    if (*a)
        a[-1] = 0;
    else { /* no arguments: a trailing space still goes */
        size_t n = P_LEN(path);
        if (n && path[n - 1] == ' ')
            path[n - 1] = 0;
    }
}

API2(shlwapi, void, FN(PathRemoveBlanks), (CH *path))
{
    if (!path)
        return;
    CH *s = path;
    while (*s == ' ')
        s++;
    size_t n = P_LEN(s);
    while (n && s[n - 1] == ' ')
        n--;
    memmove(path, s, n * sizeof(CH));
    path[n] = 0;
}
