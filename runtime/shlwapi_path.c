/* anywin runtime - shlwapi path helpers: PathFindFileName, PathFindExtension, PathRemoveFileSpec,
 * PathAddBackslash, PathRemoveBackslash, PathCombine, PathAppend, PathFileExists,
 * PathIsDirectory, PathIsRelative, PathIsRoot, PathIsUNC, PathIsFileSpec, PathStripPath,
 * PathStripToRoot, PathRemoveExtension, PathRenameExtension, PathQuoteSpaces, PathUnquoteSpaces,
 * PathGetArgs, PathRemoveArgs, PathRemoveBlanks, in A and W forms.
 *
 * String work on Windows-style paths, with the MAX_PATH (260) limits of the shlwapi originals.
 * Both '\' and '/' count as separators; what a function adds is '\'. Results that need
 * canonicalising (PathCombine, PathAppend) go through PathCanonicalize (shlwapi.c). The W forms are
 * also exported under kernel32, where kernelbase and the api-ms-win-core-shlwapi-* sets (which the
 * relinker maps to kernel32) provide them on Windows. */
#include "aw.h"

#define AW_MAX_PATH 260
#define CAT_(a, b) a##b
#define CAT(a, b) CAT_(a, b)
#define FN(name) CAT(name, SUF)
#define API2(mod, ret, name, args) API(mod, ret, name, args)

BOOL WINAPI __aw_shlwapi_PathCanonicalizeW(WCHAR *dst, const WCHAR *src);
BOOL WINAPI __aw_shlwapi_PathCanonicalizeA(char *dst, const char *src);
DWORD WINAPI __aw_kernel32_GetFileAttributesW(const WCHAR *name);
DWORD WINAPI __aw_kernel32_GetFileAttributesA(const char *name);

#define CH WCHAR
#define SUF W
#define P_LEN(s) aw_wcslen(s)
#define P_ATTR(s) __aw_kernel32_GetFileAttributesW(s)
#define P_CANON(d, s) __aw_shlwapi_PathCanonicalizeW(d, s)
#include "shlwapi_path_impl.h"
#undef CH
#undef SUF
#undef P_LEN
#undef P_ATTR
#undef P_CANON

#define CH char
#define SUF A
#define P_LEN(s) strlen(s)
#define P_ATTR(s) __aw_kernel32_GetFileAttributesA(s)
#define P_CANON(d, s) __aw_shlwapi_PathCanonicalizeA(d, s)
#include "shlwapi_path_impl.h"

/* kernelbase exports the same helpers */
#define KB(name) ALIAS(kernel32, name##W, __aw_shlwapi_##name##W) ALIAS(kernel32, name##A, __aw_shlwapi_##name##A)
KB(PathFindFileName)
KB(PathFindExtension)
KB(PathIsRelative)
KB(PathIsUNC)
KB(PathIsRoot)
KB(PathIsFileSpec)
KB(PathRemoveFileSpec)
KB(PathStripToRoot)
KB(PathStripPath)
KB(PathRemoveExtension)
KB(PathRenameExtension)
KB(PathAddBackslash)
KB(PathRemoveBackslash)
KB(PathFileExists)
KB(PathCombine)
KB(PathAppend)
KB(PathUnquoteSpaces)
KB(PathQuoteSpaces)
KB(PathGetArgs)
KB(PathRemoveArgs)
KB(PathRemoveBlanks)
