#define COBJMACROS
#include <windows.h>
#include <oleauto.h>
#include <stdio.h>

#define CHECK(expr) do { if (!(expr)) { printf("line %d failed: %s\n", __LINE__, #expr); return 1; } } while (0)

static ULONG refs = 1;
static ULONG WINAPI retain(IUnknown *p) { return ++refs; }
static ULONG WINAPI release(IUnknown *p) { return --refs; }
static IUnknownVtbl methods = {NULL, retain, release};
static IUnknown object = {&methods};

int main(void)
{
    SAFEARRAYBOUND bounds[] = {{3, -2}, {2, 8}};
    LONG index[] = {-1, 9}, bad[] = {-3, 9}, value = 123, result = 0;
    VARTYPE vt;
    GUID iid;
    SAFEARRAY *a = SafeArrayCreate(VT_I4, 2, bounds), *copy = NULL;
    CHECK(a && SafeArrayGetElemsize(a) == 4 && SafeArrayGetElemsize(NULL) == 0);
    CHECK(SafeArrayGetVartype(a, &vt) == S_OK && vt == VT_I4);
    CHECK(SafeArrayGetIID(a, &iid) == E_INVALIDARG);
    CHECK(SafeArrayPutElement(a, index, &value) == S_OK);
    CHECK(SafeArrayLock(a) == S_OK);
    LONG *data;
    CHECK(SafeArrayAccessData(a, (void **)&data) == S_OK && data[4] == value);
    CHECK(SafeArrayGetElement(a, index, &result) == S_OK && result == value);
    CHECK(SafeArrayGetElement(a, bad, &result) == DISP_E_BADINDEX && a->cLocks == 2);
    CHECK(SafeArrayGetElement(a, index, NULL) == E_INVALIDARG);
    CHECK(SafeArrayCopy(a, &copy) == S_OK && !copy->cLocks && copy->pvData != data);
    CHECK(SafeArrayUnlock(a) == S_OK && SafeArrayDestroy(a) == DISP_E_ARRAYISLOCKED);
    CHECK(SafeArrayUnaccessData(a) == S_OK && SafeArrayUnlock(a) == E_UNEXPECTED);
    CHECK(SafeArrayDestroy(a) == S_OK);
    result = 0;
    CHECK(SafeArrayGetElement(copy, index, &result) == S_OK && result == value);
    CHECK(SafeArrayDestroy(copy) == S_OK);
    CHECK(SafeArrayCopy(NULL, &copy) == S_OK && !copy);

    LONG zero = 0;
    for (int variant = 0; variant <= 1; variant++) {
        a = SafeArrayCreateVector(variant ? VT_VARIANT : VT_BSTR, 0, 1);
        VARIANT in, out;
        VariantInit(&in);
        V_VT(&in) = VT_BSTR;
        V_BSTR(&in) = SysAllocStringByteLen("A\0B", 3);
        CHECK(a && SafeArrayPutElement(a, &zero, variant ? (void *)&in : (void *)V_BSTR(&in)) == S_OK);
        CHECK(VariantClear(&in) == S_OK);
        CHECK(SafeArrayCopy(a, &copy) == S_OK && SafeArrayDestroy(a) == S_OK);
        memset(&out, 0xff, sizeof(out));
        if (!variant)
            V_VT(&out) = VT_BSTR;
        CHECK(SafeArrayGetElement(copy, &zero, variant ? (void *)&out : (void *)&V_BSTR(&out)) == S_OK);
        CHECK(SafeArrayDestroy(copy) == S_OK);
        CHECK(V_VT(&out) == VT_BSTR && SysStringByteLen(V_BSTR(&out)) == 3);
        CHECK(!memcmp(V_BSTR(&out), "A\0B", 3) && VariantClear(&out) == S_OK);
    }

    a = SafeArrayCreateVector(VT_UNKNOWN, 0, 1);
    CHECK(a && SafeArrayGetElemsize(a) == sizeof(void *));
    CHECK(SafeArrayGetVartype(a, &vt) == S_OK && vt == VT_UNKNOWN);
    CHECK(SafeArrayGetIID(a, &iid) == S_OK && IsEqualGUID(&iid, &IID_IUnknown));
    CHECK(SafeArraySetIID(a, &IID_IStream) == S_OK);
    CHECK(SafeArrayPutElement(a, &zero, &object) == S_OK && refs == 2);
    CHECK(SafeArrayCopy(a, &copy) == S_OK && refs == 3);
    CHECK(SafeArrayGetIID(copy, &iid) == S_OK && IsEqualGUID(&iid, &IID_IStream));
    IUnknown *got = NULL;
    CHECK(SafeArrayGetElement(copy, &zero, &got) == S_OK && got == &object && refs == 4);
    CHECK(SafeArrayDestroy(a) == S_OK && SafeArrayDestroy(copy) == S_OK && refs == 2);
    CHECK(IUnknown_Release(got) == 1);
    puts("safearray ok");
    return 0;
}
