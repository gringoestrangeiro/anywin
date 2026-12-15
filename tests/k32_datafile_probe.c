/* A PE file that is not part of the program, loaded as data: resources of PE32 and PE32+ files can
 * be read and enumerated, and none of its code runs. See tests/k32_datafile.sh. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

static int fails, checks;
#define CHECK(name, cond)                                              \
    do {                                                               \
        checks++;                                                      \
        if (!(cond)) {                                                 \
            printf("FAIL %s: %s (err %lu)\n", file, name, GetLastError()); \
            fails++;                                                   \
        }                                                              \
    } while (0)

static BOOL CALLBACK count_names(HMODULE h, LPCSTR type, LPSTR name, LONG_PTR sum)
{
    (void)h;
    (void)type;
    *(unsigned *)sum += (unsigned)(UINT_PTR)name;
    return TRUE;
}

static BOOL CALLBACK count_types(HMODULE h, LPSTR type, LONG_PTR seen)
{
    (void)h;
    if (IS_INTRESOURCE(type))
        *(int *)seen |= type == RT_RCDATA ? 1 : type == RT_STRING ? 2 : 0;
    else if (!strcmp(type, "CUSTOMKIND"))
        *(int *)seen |= 4;
    return TRUE;
}

static BOOL CALLBACK count_langs(HMODULE h, LPCSTR type, LPCSTR name, WORD lang, LONG_PTR n)
{
    (void)h;
    (void)type;
    (void)name;
    (void)lang;
    ++*(int *)n;
    return TRUE;
}

static void check_file(const char *file, DWORD flags)
{
    HMODULE h = LoadLibraryExA(file, NULL, flags);
    CHECK("load as data", h != NULL);
    if (!h)
        return;
    HRSRC r = FindResourceA(h, MAKEINTRESOURCEA(202), (LPCSTR)RT_RCDATA);
    CHECK("FindResource", r != NULL);
    HGLOBAL g = r ? LoadResource(h, r) : NULL;
    const char *p = g ? LockResource(g) : NULL;
    CHECK("LoadResource", p && !strcmp(p, "payload-two") && SizeofResource(h, r) == 12);
    char s[64];
    CHECK("LoadString", LoadStringA(h, 5, s, sizeof s) == 18 && !strcmp(s, "from the data file"));
    unsigned sum = 0;
    CHECK("EnumResourceNames",
          EnumResourceNamesA(h, (LPCSTR)RT_RCDATA, count_names, (LONG_PTR)&sum) && sum == 303);
    int types = 0, langs = 0;
    CHECK("EnumResourceTypes", EnumResourceTypesA(h, count_types, (LONG_PTR)&types) && types == 7);
    CHECK("EnumResourceLanguages", EnumResourceLanguagesA(h, (LPCSTR)RT_RCDATA, MAKEINTRESOURCEA(101), count_langs,
                                                          (LONG_PTR)&langs) && langs == 1);
    CHECK("FreeLibrary", FreeLibrary(h));
}

int main(void)
{
    static const char *files[] = {"res32.dll", "res64.dll"};
    for (int i = 0; i < 2; i++)
        if (GetFileAttributesA(files[i]) != INVALID_FILE_ATTRIBUTES) {
            check_file(files[i], LOAD_LIBRARY_AS_DATAFILE);
            check_file(files[i], LOAD_LIBRARY_AS_IMAGE_RESOURCE);
        }
    printf("checks=%d fails=%d\n", checks, fails);
    return fails != 0;
}
