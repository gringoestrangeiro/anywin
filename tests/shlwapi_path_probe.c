/* shlwapi path helpers (A and W): PathFindFileName, PathFindExtension, PathRemoveFileSpec,
 * PathAddBackslash, PathRemoveBackslash, PathCombine, PathAppend, PathFileExists, PathIsDirectory,
 * PathIsRelative, PathIsRoot, PathIsUNC, PathStripPath, PathStripToRoot, PathRemoveExtension,
 * PathRenameExtension, PathQuoteSpaces, PathUnquoteSpaces, PathGetArgs, PathRemoveArgs,
 * PathRemoveBlanks.  Console program; prints "ok ..." / "FAIL ..." per check. */
#include <windows.h>
#include <shlwapi.h>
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

int main(void)
{
    WCHAR w[MAX_PATH];
    char a[MAX_PATH];
    check(!wcscmp(PathFindFileNameW(L"C:\\dir\\file.txt"), L"file.txt"), "PathFindFileNameW");
    check(!wcscmp(PathFindFileNameW(L"C:\\dir\\sub\\"), L"sub\\"), "PathFindFileNameW, trailing separator");
    check(!strcmp(PathFindFileNameA("C:/dir/x.bin"), "x.bin"), "PathFindFileNameA with '/'");
    check(!wcscmp(PathFindExtensionW(L"C:\\a.b\\file.tar.gz"), L".gz"), "PathFindExtensionW");
    const WCHAR *noext = L"C:\\a.b\\file";
    check(PathFindExtensionW(noext) == noext + wcslen(noext), "no extension -> the terminator");
    check(!strcmp(PathFindExtensionA("my file.txt"), ".txt"), "PathFindExtensionA");

    wcscpy(w, L"C:\\dir\\file.txt");
    check(PathRemoveFileSpecW(w) && !wcscmp(w, L"C:\\dir"), "PathRemoveFileSpecW");
    check(PathRemoveFileSpecW(w) && !wcscmp(w, L"C:\\"), "PathRemoveFileSpecW keeps the root");
    check(!PathRemoveFileSpecW(w) && !wcscmp(w, L"C:\\"), "PathRemoveFileSpecW on a root -> FALSE");
    strcpy(a, "file.txt");
    check(PathRemoveFileSpecA(a) && !strcmp(a, ""), "PathRemoveFileSpecA of a bare name");

    wcscpy(w, L"C:\\dir");
    WCHAR *end = PathAddBackslashW(w);
    check(end && !wcscmp(w, L"C:\\dir\\") && *end == 0 && end == w + 7, "PathAddBackslashW");
    check(PathAddBackslashW(w) == w + 7 && !wcscmp(w, L"C:\\dir\\"), "PathAddBackslashW is idempotent");
    PathRemoveBackslashW(w);
    check(!wcscmp(w, L"C:\\dir"), "PathRemoveBackslashW");
    wcscpy(w, L"C:\\");
    PathRemoveBackslashW(w);
    check(!wcscmp(w, L"C:\\"), "PathRemoveBackslashW keeps a root");

    check(PathCombineW(w, L"C:\\dir", L"sub\\file") == w && !wcscmp(w, L"C:\\dir\\sub\\file"), "PathCombineW");
    check(PathCombineW(w, L"C:\\dir\\", L"..\\x") == w && !wcscmp(w, L"C:\\x"), "PathCombineW canonicalises");
    check(PathCombineW(w, L"C:\\dir", L"D:\\abs") == w && !wcscmp(w, L"D:\\abs"), "PathCombineW absolute file");
    check(PathCombineW(w, L"C:\\dir\\sub", L"\\top") == w && !wcscmp(w, L"C:\\top"), "PathCombineW rooted file");
    check(PathCombineA(a, "C:\\dir", "f.txt") == a && !strcmp(a, "C:\\dir\\f.txt"), "PathCombineA");
    wcscpy(w, L"C:\\dir");
    check(PathAppendW(w, L"\\more\\x.y") && !wcscmp(w, L"C:\\dir\\more\\x.y"), "PathAppendW drops leading separators");
    strcpy(a, "C:\\dir\\");
    check(PathAppendA(a, "f") && !strcmp(a, "C:\\dir\\f"), "PathAppendA");

    check(PathIsRelativeW(L"dir\\f") && !PathIsRelativeW(L"C:\\f") && !PathIsRelativeW(L"\\f"), "PathIsRelativeW");
    check(PathIsRootW(L"C:\\") && PathIsRootW(L"\\") && PathIsRootW(L"\\\\server\\share") && !PathIsRootW(L"C:\\a"),
          "PathIsRootW");
    check(PathIsUNCW(L"\\\\server\\share") && !PathIsUNCW(L"C:\\x"), "PathIsUNCW");
    check(PathIsFileSpecW(L"file.txt") && !PathIsFileSpecW(L"d\\file.txt"), "PathIsFileSpecW");

    wcscpy(w, L"C:\\dir\\file.txt");
    PathStripPathW(w);
    check(!wcscmp(w, L"file.txt"), "PathStripPathW");
    wcscpy(w, L"C:\\dir\\file.txt");
    check(PathStripToRootW(w) && !wcscmp(w, L"C:\\"), "PathStripToRootW");
    wcscpy(w, L"C:\\dir\\file.txt");
    PathRemoveExtensionW(w);
    check(!wcscmp(w, L"C:\\dir\\file"), "PathRemoveExtensionW");
    check(PathRenameExtensionW(w, L".dat") && !wcscmp(w, L"C:\\dir\\file.dat"), "PathRenameExtensionW");

    wcscpy(w, L"C:\\Program Files\\app.exe");
    check(PathQuoteSpacesW(w) && !wcscmp(w, L"\"C:\\Program Files\\app.exe\""), "PathQuoteSpacesW");
    PathUnquoteSpacesW(w);
    check(!wcscmp(w, L"C:\\Program Files\\app.exe"), "PathUnquoteSpacesW");
    check(!wcscmp(PathGetArgsW(L"\"C:\\a b\\x.exe\" -v file"), L"-v file"), "PathGetArgsW skips the quoted part");
    wcscpy(w, L"app.exe -v");
    PathRemoveArgsW(w);
    check(!wcscmp(w, L"app.exe"), "PathRemoveArgsW");
    wcscpy(w, L"  padded  ");
    PathRemoveBlanksW(w);
    check(!wcscmp(w, L"padded"), "PathRemoveBlanksW");

    /* the file system ones */
    GetTempPathW(MAX_PATH, w);
    check(PathFileExistsW(w) && PathIsDirectoryW(w), "temp directory exists and is a directory");
    GetTempFileNameW(w, L"pth", 0, w);
    check(PathFileExistsW(w) && !PathIsDirectoryW(w), "a file exists and is not a directory");
    DeleteFileW(w);
    check(!PathFileExistsW(w), "a deleted file does not exist");
    check(!PathFileExistsA("Z:\\no\\such\\thing"), "PathFileExistsA of a missing path");

    if (fails)
        return 1;
    printf("shlwapi_path: ok\n");
    return 0;
}
