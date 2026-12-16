#include <windows.h>
#include <stdio.h>

/* Exercise every position in the synthesized tables, including both ends.
 * This layout check is specific to anywin's in-memory system DLLs. */
static int matches(HMODULE module)
{
    BYTE *base = (BYTE *)module;
    if (!base)
        return 0;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    DWORD rva = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress;
    if (!rva)
        return 0;
    IMAGE_EXPORT_DIRECTORY *dir = (IMAGE_EXPORT_DIRECTORY *)(base + rva);
    DWORD *names = (DWORD *)(base + dir->AddressOfNames);
    WORD *indices = (WORD *)(base + dir->AddressOfNameOrdinals);
    DWORD *addresses = (DWORD *)(base + dir->AddressOfFunctions);
    for (DWORD i = 0; i < dir->NumberOfNames; ++i) {
        const char *name = (char *)base + names[i];
        if ((BYTE *)GetProcAddress(module, name) != base + addresses[indices[i]]) {
            printf("FAIL %s\n", name);
            return 0;
        }
    }
    return dir->NumberOfNames != 0;
}

int main(void)
{
    HMODULE k = GetModuleHandleA("kernel32.dll"), o = LoadLibraryA("oleaut32.dll");
    int fails = 0;
#define CHECK(expr) do { if (expr) printf("ok %s\n", #expr); \
    else { printf("FAIL %s\n", #expr); fails++; } } while (0)
    CHECK(matches(k));
    CHECK(matches(o));
    CHECK(!GetProcAddress(k, "writefile") && GetLastError() == ERROR_PROC_NOT_FOUND);
    CHECK(!GetProcAddress(k, "SafeArrayCopy"));
    CHECK(GetProcAddress(o, MAKEINTRESOURCEA(27)) == GetProcAddress(o, "SafeArrayCopy"));
    CHECK(!GetProcAddress(o, MAKEINTRESOURCEA(65535)));
    CHECK(!GetProcAddress((HMODULE)(UINT_PTR)123, "WriteFile") && GetLastError() == ERROR_PROC_NOT_FOUND);
    printf("done fails=%d\n", fails);
    return fails != 0;
}
