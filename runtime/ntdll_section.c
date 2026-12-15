/* anywin runtime - ntdll section and virtual-memory entry points.
 *
 * NtQuerySection answers SECTION_BASIC_INFORMATION for the file mappings of CreateFileMappingW
 * (a pagefile-backed mapping is SEC_COMMIT, an image section SEC_IMAGE, and the mapped size is the
 * object's size). NtQueryVirtualMemory class 0 is VirtualQuery with an NTSTATUS result;
 * NtUnmapViewOfSection unmaps a view; NtClose is CloseHandle with the NT handle error. */
#include "aw.h"
#include "k32.h"

#define STATUS_SUCCESS 0
#define STATUS_INFO_LENGTH_MISMATCH ((LONG)0xC0000004u)
#define STATUS_INVALID_HANDLE ((LONG)0xC0000008u)
#define STATUS_INVALID_PARAMETER ((LONG)0xC000000Du)
#define STATUS_INVALID_INFO_CLASS ((LONG)0xC0000003u)
#define STATUS_ACCESS_DENIED ((LONG)0xC0000022u)
#define STATUS_NOT_SUPPORTED ((LONG)0xC00000BBu)

#define SEC_IMAGE 0x01000000u
#define SEC_COMMIT 0x08000000u

extern BOOL WINAPI __aw_kernel32_UnmapViewOfFile(void *addr);
extern BOOL WINAPI __aw_kernel32_CloseHandle(HANDLE h);
extern SIZE_T WINAPI __aw_kernel32_VirtualQuery(const void *addr, void *buf, SIZE_T len);

typedef struct {
    USHORT Length, MaximumLength;
    WCHAR *Buffer;
} NT_USTR;

API(ntdll, LONG, NtQuerySection, (HANDLE section, DWORD cls, void *info, SIZE_T len, SIZE_T *retlen))
{
    size_t need = AW_X86 ? 16 : 24;
    if (cls != 0) {
        if (retlen)
            *retlen = 0;
        return STATUS_INVALID_INFO_CLASS;
    }
    if (retlen)
        *retlen = need;
    if (!info)
        return STATUS_INVALID_PARAMETER;
    if (len < need)
        return STATUS_INFO_LENGTH_MISMATCH;
    aw_object *o = aw_handle_get(section, H_MAPPING);
    TRACE("NtQuerySection(%p, cls %lu, len %zu) -> %s", (void *)section, (unsigned long)cls, (size_t)len, o ? "mapping" : "invalid");
    if (!o)
        return STATUS_INVALID_HANDLE;
    uint64_t size = (uint64_t)(uintptr_t)*aw_obj_ext(o);
    uint32_t attrs = *aw_obj_image(o) ? SEC_IMAGE : SEC_COMMIT;
    uint8_t *p = info;
    memset(p, 0, need);
    /* SECTION_BASIC_INFORMATION: BaseAddress (pointer), Attributes (ULONG), Size (LARGE_INTEGER) */
    size_t off_attrs = sizeof(void *);
    size_t off_size = AW_X86 ? 8 : 16;
    *(uint32_t *)(p + off_attrs) = attrs;
    memcpy(p + off_size, &size, sizeof size);
    return STATUS_SUCCESS;
}

API(ntdll, LONG, NtQueryVirtualMemory,
    (HANDLE process, const void *base, DWORD cls, void *info, SIZE_T len, SIZE_T *retlen))
{
    if (process != (HANDLE)(intptr_t)-1 && !aw_handle_get(process, H_PROCESS))
        return STATUS_INVALID_HANDLE;
    if (cls != 0)
        return STATUS_INVALID_INFO_CLASS;
    size_t need = AW_X86 ? 28 : 48;
    if (retlen)
        *retlen = need;
    if (!info)
        return STATUS_INVALID_PARAMETER;
    if (len < need)
        return STATUS_INFO_LENGTH_MISMATCH;
    if (!__aw_kernel32_VirtualQuery(base, info, len))
        return STATUS_INVALID_PARAMETER;
    return STATUS_SUCCESS;
}

API(ntdll, LONG, NtUnmapViewOfSection, (HANDLE process, void *base))
{
    if (process != (HANDLE)(intptr_t)-1 && !aw_handle_get(process, H_PROCESS))
        return STATUS_INVALID_HANDLE;
    if (!base)
        return STATUS_INVALID_PARAMETER;
    return __aw_kernel32_UnmapViewOfFile(base) ? STATUS_SUCCESS : STATUS_INVALID_PARAMETER;
}

API(ntdll, LONG, NtClose, (HANDLE h))
{
    if (!h)
        return STATUS_INVALID_HANDLE;
    return __aw_kernel32_CloseHandle(h) ? STATUS_SUCCESS : STATUS_INVALID_HANDLE;
}

API(ntdll, void, RtlInitUnicodeString, (NT_USTR *dst, const WCHAR *src))
{
    if (!dst)
        return;
    if (!src) {
        dst->Length = 0;
        dst->MaximumLength = 0;
        dst->Buffer = NULL;
        return;
    }
    size_t n = aw_wcslen(src);
    if (n > 0x7fff)
        n = 0x7fff;
    dst->Length = (USHORT)(n * sizeof(WCHAR));
    dst->MaximumLength = (USHORT)((n + 1) * sizeof(WCHAR));
    dst->Buffer = (WCHAR *)src;
}

ALIAS(ntdll, ZwQuerySection, __aw_ntdll_NtQuerySection)
ALIAS(ntdll, ZwQueryVirtualMemory, __aw_ntdll_NtQueryVirtualMemory)
ALIAS(ntdll, ZwUnmapViewOfSection, __aw_ntdll_NtUnmapViewOfSection)
ALIAS(ntdll, ZwClose, __aw_ntdll_NtClose)
