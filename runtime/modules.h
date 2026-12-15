/* anywin runtime - embedded module registry (contract: runtime/modtab.h).
 * Index 0 is always the program itself; a runtime linked without a relinker-emitted table
 * (weak __aw_modules) describes the exe only, read from its PE headers. */
#ifndef AW_MODULES_H
#define AW_MODULES_H
#include "aw.h"
#include "modtab.h"

#define AW_TLS_SLOTS 256                     /* TLS indices (modules with a TLS directory) per thread */

int aw_strict(void);                         /* ANYWIN_STRICT=1 */

/* registry queries; indices are into the module table (-1 when not found) */
int aw_mod_count(void);
const aw_module *aw_mod_get(int i);
int aw_mod_find_name(const char *name);     /* "foo", "foo.dll", "C:\\x\\Foo.DLL": basename, case-insensitive */
int aw_mod_find_addr(uint64_t addr);         /* module whose [base, base+size) contains addr */
int aw_mod_find_handle(const void *h);       /* module whose base == h */
/* the image whose resources h names (NULL: the exe), embedded or loaded as data; else NULL */
const uint8_t *aw_resource_image(const void *h);
/* the resource directory of such an image and its end, read as the image's own header says (a data
 * file may be of the other bitness); NULL without one */
const uint8_t *aw_resource_dir(const uint8_t *image, const uint8_t **end);

/* startup and process/thread lifetime (modules.c, called from start.c and sync.c) */
void aw_modules_init(void);                  /* before the main thread's TEB: TLS indices */
void aw_modules_attach_static(void);         /* PROCESS_ATTACH of the static DLLs, then exe TLS callbacks */
void aw_modules_tls_thread_init(void **tls); /* per-thread TLS blocks of the attached modules */
void aw_modules_process_detach(void);        /* PROCESS_DETACH, reverse attach order, once (ExitProcess) */

/* system fakes (kernel32.c): consulted after the embedded modules miss */
HMODULE aw_fake_load(const char *name);     /* fake module for a DLL name, NULL if none */
int aw_fake_is(const void *h);
const char *aw_fake_name(const void *h);
int aw_fake_free(const void *h);             /* -1 if h is not a fake module, else 0 */
void *aw_fake_proc(const void *h, const char *name, uint32_t ord, int by_ord);
HMODULE aw_fake_from_addr(uint64_t addr);    /* fake module that exports addr, NULL if none */

/* PEB.Ldr (ntdll_ldr.c) */
void *aw_ldr_init(void);                     /* startup: lists the exe, ntdll, kernel32; returns PEB_LDR_DATA */
void aw_ldr_add_module(void *base, uint32_t size, void *entry, const char *winpath);
void aw_ldr_remove_module(const void *base);
typedef struct {
    void *base;
    uint32_t size;
    WCHAR name[256], path[260];
} aw_ldr_mod;
int aw_ldr_snapshot(aw_ldr_mod *out, int max); /* modules in load order; returns the count (may exceed max) */

/* KUSER_SHARED_DATA (ntdll_kusd.c) */
void aw_kusd_init(void);                     /* startup: reserves the page at 0x7ffe0000 */
int aw_kusd_fault(const void *addr);         /* fault handler: 1 when a first read was served */
void **aw_teb_tls_array(void);              /* start.c: this thread's ThreadLocalStoragePointer */

/* CreateProcess could not start path: if it is a Windows program (not relinked into this one with
 * --program), says so and returns 1 */
int aw_report_unbundled_program(const char *path);
#endif
