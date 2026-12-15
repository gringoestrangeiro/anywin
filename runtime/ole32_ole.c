/* anywin runtime - OLE initialization, drag and drop registration and storage mediums (ole32).
 *
 * OleInitialize / OleUninitialize set up the thread's COM apartment like CoInitializeEx (com.c).
 * RegisterDragDrop keeps the window's IDropTarget (one reference) in a window property, as Windows
 * does, until RevokeDragDrop; no drag source exists in this runtime, so the target is never called.
 * ReleaseStgMedium frees a STGMEDIUM by its type as documented: the data is freed only when
 * pUnkForRelease is NULL, otherwise that object is released and owns the data.
 * No OLE server is registered, so OleCreate fails as for an unknown class, and with no other
 * application to drop on, DoDragDrop ends as a cancelled drag. */
#include "user32_int.h"

#define S_OK 0
#define E_INVALIDARG ((HRESULT)0x80070057u)
#define DRAGDROP_E_NOTREGISTERED ((HRESULT)0x80040100u)
#define DRAGDROP_E_ALREADYREGISTERED ((HRESULT)0x80040101u)
#define DRAGDROP_E_INVALIDHWND ((HRESULT)0x80040102u)

#define TYMED_HGLOBAL 1
#define TYMED_FILE 2
#define TYMED_ISTREAM 4
#define TYMED_ISTORAGE 8
#define TYMED_GDI 16
#define TYMED_MFPICT 32
#define TYMED_ENHMF 64
#define TYMED_NULL 0

/* IUnknown: QueryInterface, AddRef, Release */
typedef struct aw_unknown aw_unknown;
typedef struct {
    HRESULT(WINAPI *QueryInterface)(aw_unknown *, const void *, void **);
    ULONG(WINAPI *AddRef)(aw_unknown *);
    ULONG(WINAPI *Release)(aw_unknown *);
} aw_unknown_vtbl;
struct aw_unknown {
    const aw_unknown_vtbl *vtbl;
};

typedef struct {
    DWORD tymed;
    union {
        void *handle; /* hBitmap, hMetaFilePict, hEnhMetaFile, hGlobal */
        WCHAR *lpszFileName;
        aw_unknown *pstm, *pstg;
    } u;
    aw_unknown *pUnkForRelease;
} aw_stgmedium;

extern HRESULT WINAPI __aw_ole32_CoInitializeEx(void *reserved, DWORD coinit);
extern void WINAPI __aw_ole32_CoUninitialize(void);
extern void WINAPI __aw_ole32_CoTaskMemFree(void *p);
extern HGLOBAL WINAPI __aw_kernel32_GlobalFree(HGLOBAL h);
extern BOOL WINAPI __aw_kernel32_DeleteFileW(const WCHAR *name);
extern BOOL WINAPI __aw_gdi32_DeleteObject(HGDIOBJ h);
extern BOOL WINAPI __aw_user32_SetPropW(HWND h, LPCWSTR n, HANDLE d);
extern HANDLE WINAPI __aw_user32_GetPropW(HWND h, LPCWSTR n);
extern HANDLE WINAPI __aw_user32_RemovePropW(HWND h, LPCWSTR n);

/* the property Windows stores the target under */
static const WCHAR drop_target_prop[] = {'O', 'l', 'e', 'D', 'r', 'o', 'p', 'T', 'a', 'r', 'g', 'e', 't',
                                         'I', 'n', 't', 'e', 'r', 'f', 'a', 'c', 'e', 0};

API(ole32, HRESULT, OleInitialize, (void *reserved))
{
    (void)reserved;
    return __aw_ole32_CoInitializeEx(NULL, 2 /* COINIT_APARTMENTTHREADED */);
}

API(ole32, void, OleUninitialize, (void)) { __aw_ole32_CoUninitialize(); }

API(ole32, HRESULT, RegisterDragDrop, (HWND hwnd, aw_unknown *target))
{
    if (!target)
        return E_INVALIDARG;
    if (!aw_hwnd_valid(hwnd))
        return DRAGDROP_E_INVALIDHWND;
    if (__aw_user32_GetPropW(hwnd, drop_target_prop))
        return DRAGDROP_E_ALREADYREGISTERED;
    target->vtbl->AddRef(target);
    if (!__aw_user32_SetPropW(hwnd, drop_target_prop, (HANDLE)target)) {
        target->vtbl->Release(target);
        return DRAGDROP_E_INVALIDHWND;
    }
    return S_OK;
}

API(ole32, HRESULT, RevokeDragDrop, (HWND hwnd))
{
    if (!aw_hwnd_valid(hwnd))
        return DRAGDROP_E_INVALIDHWND;
    aw_unknown *target = (aw_unknown *)__aw_user32_RemovePropW(hwnd, drop_target_prop);
    if (!target)
        return DRAGDROP_E_NOTREGISTERED;
    target->vtbl->Release(target);
    return S_OK;
}

API(ole32, void, ReleaseStgMedium, (aw_stgmedium *m))
{
    if (!m)
        return;
    int own = m->pUnkForRelease == NULL;
    switch (m->tymed) {
    case TYMED_HGLOBAL:
        if (own && m->u.handle)
            __aw_kernel32_GlobalFree(m->u.handle);
        break;
    case TYMED_FILE:
        if (m->u.lpszFileName) {
            if (own)
                __aw_kernel32_DeleteFileW(m->u.lpszFileName);
            __aw_ole32_CoTaskMemFree(m->u.lpszFileName);
        }
        break;
    case TYMED_ISTREAM:
    case TYMED_ISTORAGE:
        if (m->u.pstm)
            m->u.pstm->vtbl->Release(m->u.pstm);
        break;
    case TYMED_GDI:
        if (own && m->u.handle)
            __aw_gdi32_DeleteObject(m->u.handle);
        break;
    case TYMED_MFPICT: /* no metafile support: the METAFILEPICT block itself is still freed */
        if (own && m->u.handle)
            __aw_kernel32_GlobalFree(m->u.handle);
        break;
    default: /* TYMED_ENHMF: no enhanced metafiles exist in this runtime */
        break;
    }
    m->tymed = TYMED_NULL;
    if (m->pUnkForRelease) {
        m->pUnkForRelease->vtbl->Release(m->pUnkForRelease);
        m->pUnkForRelease = NULL;
    }
}

#define REGDB_E_CLASSNOTREG ((HRESULT)0x80040154u)
#define DRAGDROP_S_CANCEL ((HRESULT)0x00040101)

API(ole32, HRESULT, OleCreate, (const void *clsid, const void *iid, DWORD renderopt, void *format, void *site,
                                void *storage, void **out))
{
    (void)renderopt;
    (void)format;
    (void)site;
    (void)storage;
    if (!out)
        return E_INVALIDARG;
    *out = NULL;
    return clsid && iid ? REGDB_E_CLASSNOTREG : E_INVALIDARG;
}

/* tells an object that supports IRunnableObject; any other object needs nothing and gives S_OK */
API(ole32, HRESULT, OleSetContainedObject, (aw_unknown * object, BOOL contained))
{
    static const struct {
        uint32_t d1;
        uint16_t d2, d3;
        uint8_t d4[8];
    } iid_runnable = {0x00000126, 0, 0, {0xC0, 0, 0, 0, 0, 0, 0, 0x46}};
    if (!object)
        return E_INVALIDARG;
    void *runnable = NULL;
    if (object->vtbl->QueryInterface(object, &iid_runnable, &runnable) < 0 || !runnable)
        return S_OK;
    /* IUnknown, GetRunningClass, Run, IsRunning, LockRunning, SetContainedObject */
    void **vtbl = *(void ***)runnable;
    HRESULT hr = ((HRESULT(WINAPI *)(void *, BOOL))vtbl[7])(runnable, contained);
    ((aw_unknown *)runnable)->vtbl->Release((aw_unknown *)runnable);
    return hr;
}

API(ole32, HRESULT, DoDragDrop, (void *data, void *source, DWORD ok_effects, DWORD *effect))
{
    (void)ok_effects;
    if (!data || !source || !effect)
        return E_INVALIDARG;
    *effect = 0; /* DROPEFFECT_NONE */
    return DRAGDROP_S_CANCEL;
}
