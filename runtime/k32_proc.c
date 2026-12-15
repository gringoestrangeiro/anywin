/* kernel32: child processes and process handles.
 *
 * CreateProcessA forks and execs the program directly (no Windows loader). The child's standard
 * handles come from STARTUPINFO when STARTF_USESTDHANDLES is set, else are inherited. An exec
 * failure comes back through a close-on-exec pipe, so CreateProcess reports it like Windows does.
 *
 * A process object (H_PROCESS) holds a refcounted record with the pid. The process handle and the
 * primary-thread handle share one record; whichever handle polls reaps the child (under the record
 * lock) and both report the same exit code. OpenProcess on a pid that is not our child polls with
 * kill(0) and reports 0 when the process has gone. */
#include "aw.h"
#include "k32.h"
#include "modules.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define ERR_FILE_NOT_FOUND 2
#define ERR_ACCESS_DENIED 5
#define ERR_INVALID_HANDLE 6
#define ERR_INVALID_PARAMETER 87
#define CREATE_UNICODE_ENVIRONMENT 0x00000400u
#define DETACHED_PROCESS 0x00000008u
#define STARTF_USESTDHANDLES 0x00000100u
#define STILL_ACTIVE 259

BOOL WINAPI __aw_kernel32_CloseHandle(HANDLE h);
HANDLE aw_current_thread_handle(void);

struct child {
    pid_t pid;
    int refs;
    int reaped;
    int is_child;
    DWORD code;
    /* the Windows name of the program CreateProcess started (NULL: unknown, e.g. OpenProcess) */
    char *image;
    /* priorities given through the record (under child_lock): the class SetPriorityClass or the
     * creation flags set (0: none), the level set on the primary-thread handle, and the nice the
     * process's threads started at (read when first needed, unless CreateProcess set it) */
    DWORD prio_class;
    int prio_level;
    int prio_home, prio_home_known;
    /* DuplicateHandle into this child: a SOCK_SEQPACKET control channel carries descriptors into
     * the child's runtime, which installs them in its handle table. */
    int hctl;
    pthread_mutex_t hctl_lock;
    int hctl_lock_init;
    HANDLE next_handle;
};

static pthread_mutex_t child_lock = PTHREAD_MUTEX_INITIALIZER;
static struct timespec started;

__attribute__((constructor)) static void note_start(void) { clock_gettime(CLOCK_REALTIME, &started); }

static DWORD fail(DWORD e)
{
    aw_set_last_error(e);
    return 0;
}

static DWORD map_errno(int e)
{
    if (e == ENOENT || e == ENOTDIR)
        return ERR_FILE_NOT_FOUND;
    if (e == EACCES || e == EPERM)
        return ERR_ACCESS_DENIED;
    return aw_errno_to_win(e);
}

/* ---- records and polling ------------------------------------------------------ */
static void reap_locked(struct child *c)
{
    if (c->reaped)
        return;
    int st = 0;
    pid_t r = waitpid(c->pid, &st, WNOHANG);
    if (r == c->pid) {
        c->reaped = 1;
        c->code = WIFEXITED(st) ? (DWORD)WEXITSTATUS(st) : WIFSIGNALED(st) ? (DWORD)(128 + WTERMSIG(st)) : 1;
    } else if (r < 0 && errno == ECHILD) {
        /* not our child: it is finished once the pid no longer exists */
        if (kill(c->pid, 0) != 0 && errno == ESRCH) {
            c->reaped = 1;
            c->code = 0;
        }
    }
}

/* sync.c calls this for H_PROCESS objects that are not finished; nonzero when finished */
int aw_process_poll(aw_object *o)
{
    void **ext = aw_obj_ext(o);
    struct child *c = *ext;
    if (aw_obj_finished(o))
        return 1;
    if (!c)
        return 0;
    pthread_mutex_lock(&child_lock);
    reap_locked(c);
    if (c->reaped)
        aw_obj_set_finished(o, c->code);
    pthread_mutex_unlock(&child_lock);
    return aw_obj_finished(o);
}

/* CloseHandle of an H_PROCESS object: drops the record reference */
void aw_process_close(aw_object *o)
{
    void **ext = aw_obj_ext(o);
    struct child *c = *ext;
    *ext = NULL;
    if (!c)
        return;
    pthread_mutex_lock(&child_lock);
    int last = --c->refs == 0;
    pthread_mutex_unlock(&child_lock);
    if (last) {
        if (c->hctl >= 0)
            close(c->hctl);
        if (c->hctl_lock_init)
            pthread_mutex_destroy(&c->hctl_lock);
        free(c->image);
        free(c);
    }
}

static HANDLE make_handle(struct child *c, int shared)
{
    aw_object *o = aw_object_new(H_PROCESS);
    *aw_obj_ext(o) = c;
    if (shared) {
        pthread_mutex_lock(&child_lock);
        c->refs++;
        pthread_mutex_unlock(&child_lock);
    }
    HANDLE h = aw_handle_alloc(H_PROCESS, o);
    if (!h) {
        *aw_obj_ext(o) = NULL;
        free(o);
        return NULL;
    }
    return h;
}

/* The Windows name of the program a child runs: the application name as given, else the first word
 * of the command line. The Unix program it execs is this ELF for the own program, whose name is the
 * PE's (aw_exe_win), as GetModuleFileName reports it. NULL when there is no name. */
static char *child_image(const char *app, const char *cmdline)
{
    char *src = NULL;
    if (app) {
        src = strdup(app);
    } else if (cmdline) {
        const char *p = *cmdline == '"' ? cmdline + 1 : cmdline;
        size_t n = *cmdline == '"' ? strcspn(p, "\"") : strcspn(p, " \t");
        src = malloc(n + 1);
        if (src) {
            memcpy(src, p, n);
            src[n] = 0;
        }
    }
    if (!src)
        return NULL;
    char *u = aw_exe_unix_path(src);
    char *w = !u ? NULL : !strcmp(u, aw_exe_unix) ? strdup(aw_exe_win) : u[0] == '/' ? aw_win_path(u) : strdup(src);
    free(u);
    free(src);
    return w;
}

/* The Windows path of a process's program, for QueryFullProcessImageName: this process's own name;
 * the name a child was started with (kept while any handle to it lives); otherwise the ELF that the
 * process's /proc entry names, converted. NULL with *err set when there is no such process. */
char *aw_process_image_win(HANDLE h, DWORD *err)
{
    if (h == (HANDLE)(intptr_t)-1)
        return strdup(aw_exe_win);
    aw_object *o = aw_handle_get(h, H_PROCESS);
    struct child *c = o ? *aw_obj_ext(o) : NULL;
    if (!c) {
        *err = ERR_INVALID_HANDLE;
        return NULL;
    }
    if (c->image)
        return strdup(c->image);
    if (c->pid == getpid())
        return strdup(aw_exe_win);
    char proc[64], target[4096];
    snprintf(proc, sizeof proc, "/proc/%d/exe", (int)c->pid);
    ssize_t l = readlink(proc, target, sizeof target - 1);
    if (l < 0) {
        *err = map_errno(errno);
        return NULL;
    }
    target[l] = 0;
    char *sfx = strstr(target, " (deleted)"); /* the ELF was replaced after the process started */
    if (sfx && sfx[10] == 0)
        *sfx = 0;
    char *w = aw_win_path(target);
    if (!w)
        *err = ERR_INVALID_PARAMETER;
    return w;
}

static struct child *new_record(pid_t pid, int is_child)
{
    struct child *c = calloc(1, sizeof *c);
    if (!c)
        return NULL;
    c->pid = pid;
    c->refs = 1;
    c->is_child = is_child;
    c->hctl = -1;
    c->next_handle = (HANDLE)(uintptr_t)0x10000;
    return c;
}

/* ---- command line and environment --------------------------------------------- */
/* Splits a Windows command line into argv using the MSVCRT rules (quotes, 2n backslashes, "" inside
 * quotes), the same as msvcrt.c parse_cmdline. */
static char **split_command(const char *cmd, int *argc_out)
{
    size_t cap = 16, argc = 0, len = strlen(cmd);
    char **argv = calloc(cap + 1, sizeof *argv);
    char *buf = malloc(len + 1);
    if (!argv || !buf)
        return NULL;
    const char *p = cmd;
    while (*p) {
        while (*p == ' ' || *p == '\t')
            p++;
        if (!*p)
            break;
        if (argc + 1 >= cap) {
            cap *= 2;
            argv = realloc(argv, (cap + 1) * sizeof *argv);
        }
        char *out = buf + (p - cmd);
        char *start = out;
        int inq = 0;
        while (*p && (inq || (*p != ' ' && *p != '\t'))) {
            if (*p == '\\') {
                int n = 0;
                while (*p == '\\')
                    n++, p++;
                if (*p == '"') {
                    for (int i = 0; i < n / 2; i++)
                        *out++ = '\\';
                    if (n % 2) {
                        *out++ = '"';
                        p++;
                    } else {
                        inq = !inq;
                        p++;
                    }
                } else {
                    for (int i = 0; i < n; i++)
                        *out++ = '\\';
                }
            } else if (*p == '"') {
                if (inq && p[1] == '"') { /* "" inside quotes: a literal quote (msvcrt.c parse_cmdline) */
                    *out++ = '"';
                    p += 2;
                    continue;
                }
                inq = !inq;
                p++;
            } else {
                *out++ = *p++;
            }
        }
        *out = 0;
        argv[argc++] = strdup(start);
    }
    free(buf);
    argv[argc] = NULL;
    *argc_out = (int)argc;
    return argv;
}

static char **env_from_block(const void *block, int wide)
{
    size_t n = 0, cap = 64;
    char **envp = calloc(cap, sizeof *envp);
    if (wide) {
        const WCHAR *w = block;
        while (*w) {
            size_t l = aw_wcslen(w);
            if (n + 1 >= cap)
                envp = realloc(envp, (cap *= 2) * sizeof *envp);
            envp[n++] = aw_w2u(w, -1);
            w += l + 1;
        }
    } else {
        const char *c = block;
        while (*c) {
            size_t l = strlen(c);
            if (n + 1 >= cap)
                envp = realloc(envp, (cap *= 2) * sizeof *envp);
            envp[n++] = strdup(c);
            c += l + 1;
        }
    }
    envp[n] = NULL;
    return envp;
}

static void free_strings(char **v)
{
    if (!v)
        return;
    for (char **p = v; *p; p++)
        free(*p);
    free(v);
}

/* ---- CreateProcess ------------------------------------------------------------------ */
typedef struct {
    DWORD cb;
    LPSTR lpReserved, lpDesktop, lpTitle;
    DWORD dwX, dwY, dwXSize, dwYSize, dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags;
    WORD wShowWindow, cbReserved2;
    BYTE *lpReserved2;
    HANDLE hStdInput, hStdOutput, hStdError;
} STARTUPINFO_A;

typedef struct {
    HANDLE hProcess, hThread;
    DWORD dwProcessId, dwThreadId;
} PROCESS_INFORMATION_L;

int aw_program_open(const char *path); /* k32_childimage.c */
extern char **environ;

/* A copy of envp (the process's own environment when NULL) with ANYWIN_IMAGE_PATH and the
 * inherited handle table added. */
static char **env_with_vars(char **envp, const char *image, const char *inherit, int ctl_fd)
{
    char **from = envp ? envp : environ;
    size_t n = 0;
    while (from && from[n])
        n++;
    char **out = calloc(n + 4, sizeof *out);
    size_t o = 0;
    for (size_t i = 0; i < n; i++)
        if (strncmp(from[i], "ANYWIN_IMAGE_PATH=", 18) && strncmp(from[i], "ANYWIN_INHERIT_HANDLES=", 23) &&
            strncmp(from[i], "ANYWIN_HANDLE_CTL_FD=", 21))
            out[o++] = strdup(from[i]);
    if (image && asprintf(&out[o], "ANYWIN_IMAGE_PATH=%s", image) >= 0)
        o++;
    if (inherit && *inherit && asprintf(&out[o], "ANYWIN_INHERIT_HANDLES=%s", inherit) >= 0)
        o++;
    if (ctl_fd >= 0 && asprintf(&out[o], "ANYWIN_HANDLE_CTL_FD=%d", ctl_fd) >= 0)
        o++;
    out[o] = NULL;
    free_strings(envp);
    return out;
}

/* Serialize the handles to inherit for a child (see aw_handle_inherit_init): one entry per handle,
 * "handle:type:fd:size:image", for the file and mapping objects that carry a descriptor. */
static char *inherit_serialize(const HANDLE *hs, int n, int *fds, int *nfds, int maxfds)
{
    char *out = calloc(1, 4096);
    if (!out)
        return NULL;
    size_t len = 0;
    for (int i = 0; i < n; i++) {
        aw_object *o = aw_handle_object(hs[i]);
        if (!o)
            continue;
        int type = aw_obj_type(o), fd = aw_obj_fd(o);
        if ((type != H_FILE && type != H_MAPPING) || fd < 0)
            continue;
        uint64_t size = type == H_MAPPING ? (uint64_t)(uintptr_t)*aw_obj_ext(o) : 0;
        int image = type == H_MAPPING ? *aw_obj_image(o) : 0;
        DWORD access = type == H_MAPPING ? *aw_obj_access(o) : 0;
        if (len + 128 > 4096)
            break;
        len += (size_t)snprintf(out + len, 4096 - len, "%s%lx:%d:%x:%llx:%d:%x", len ? ";" : "",
                                (unsigned long)(uintptr_t)hs[i], type, (unsigned)fd,
                                (unsigned long long)size, image, (unsigned)access);
        if (*nfds < maxfds) {
            int u = 0;
            for (int k = 0; k < *nfds; k++)
                if (fds[k] == fd)
                    u = 1;
            if (!u)
                fds[(*nfds)++] = fd;
        }
    }
    return out;
}

/* ---- handles duplicated between this process and its children --------------------------------
 * The control channel of each child carries requests from the parent: install a local file or
 * mapping handle into the child's handle table, export a child handle to the parent (with
 * DUPLICATE_CLOSE_SOURCE optionally closing it in the child), or close a child handle. */
#define XFER_MAGIC 0x41574844u
#define XFER_OP_INSTALL 0
#define XFER_OP_EXPORT 1
#define XFER_OP_CLOSE 2
struct xfer_req {
    uint32_t magic;
    int32_t op;
    int32_t type;
    uint32_t handle;
    uint32_t access;
    uint32_t inherit;
    uint32_t image;
    uint32_t close_source;
    uint64_t size;
};
struct xfer_resp {
    int32_t status; /* 0 = ok/installed, 1 = slot taken, 2 = error */
    int32_t type;
    uint32_t access;
    uint32_t inherit;
    uint32_t image;
    uint32_t pad;
    uint64_t size;
};
_Static_assert(sizeof(struct xfer_req) == 40, "xfer_req");
_Static_assert(sizeof(struct xfer_resp) == 32, "xfer_resp");

struct xfer_child_args {
    int fd;
};

static int send_resp_pkt(int fd, const struct xfer_resp *resp, int passfd)
{
    if (passfd < 0)
        return send(fd, resp, sizeof *resp, MSG_NOSIGNAL) == (ssize_t)sizeof *resp;
    struct iovec iov = {(void *)resp, sizeof *resp};
    char cbuf[CMSG_SPACE(sizeof(int))];
    memset(cbuf, 0, sizeof cbuf);
    struct msghdr mh;
    memset(&mh, 0, sizeof mh);
    mh.msg_iov = &iov;
    mh.msg_iovlen = 1;
    mh.msg_control = cbuf;
    mh.msg_controllen = sizeof cbuf;
    struct cmsghdr *cm = CMSG_FIRSTHDR(&mh);
    cm->cmsg_level = SOL_SOCKET;
    cm->cmsg_type = SCM_RIGHTS;
    cm->cmsg_len = CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(cm), &passfd, sizeof(int));
    for (;;) {
        ssize_t r = sendmsg(fd, &mh, MSG_NOSIGNAL);
        if (r == (ssize_t)sizeof *resp)
            return 1;
        if (r < 0 && errno == EINTR)
            continue;
        return 0;
    }
}

static int recv_resp_pkt(int fd, struct xfer_resp *resp, int *gotfd)
{
    *gotfd = -1;
    struct iovec iov = {resp, sizeof *resp};
    char cbuf[CMSG_SPACE(sizeof(int))];
    struct msghdr mh;
    memset(&mh, 0, sizeof mh);
    mh.msg_iov = &iov;
    mh.msg_iovlen = 1;
    mh.msg_control = cbuf;
    mh.msg_controllen = sizeof cbuf;
    ssize_t r;
    do {
        r = recvmsg(fd, &mh, MSG_CMSG_CLOEXEC);
    } while (r < 0 && errno == EINTR);
    if (r != (ssize_t)sizeof *resp)
        return 0;
    for (struct cmsghdr *cm = CMSG_FIRSTHDR(&mh); cm; cm = CMSG_NXTHDR(&mh, cm))
        if (cm->cmsg_level == SOL_SOCKET && cm->cmsg_type == SCM_RIGHTS &&
            cm->cmsg_len >= CMSG_LEN(sizeof(int))) {
            memcpy(gotfd, CMSG_DATA(cm), sizeof(int));
            break;
        }
    return 1;
}

static void *handle_ctl_thread(void *p)
{
    struct xfer_child_args *a = p;
    int fd = a->fd;
    free(a);
    for (;;) {
        struct xfer_req req;
        struct iovec iov = {&req, sizeof req};
        char cbuf[CMSG_SPACE(sizeof(int))];
        struct msghdr mh;
        memset(&mh, 0, sizeof mh);
        mh.msg_iov = &iov;
        mh.msg_iovlen = 1;
        mh.msg_control = cbuf;
        mh.msg_controllen = sizeof cbuf;
        ssize_t r = recvmsg(fd, &mh, MSG_CMSG_CLOEXEC);
        if (r <= 0)
            break;
        if (r != (ssize_t)sizeof req || req.magic != XFER_MAGIC)
            continue;
        int gotfd = -1;
        for (struct cmsghdr *cm = CMSG_FIRSTHDR(&mh); cm; cm = CMSG_NXTHDR(&mh, cm))
            if (cm->cmsg_level == SOL_SOCKET && cm->cmsg_type == SCM_RIGHTS)
                memcpy(&gotfd, CMSG_DATA(cm), sizeof gotfd);
        struct xfer_resp resp;
        memset(&resp, 0, sizeof resp);
        resp.status = 2;
        if (req.op == XFER_OP_INSTALL) {
            if (gotfd >= 0 && (req.type == H_FILE || req.type == H_MAPPING)) {
                aw_object *o = aw_object_new(req.type);
                aw_obj_set_fd(o, gotfd);
                if (req.type == H_MAPPING) {
                    *aw_obj_ext(o) = (void *)(uintptr_t)req.size;
                    *aw_obj_image(o) = (int)req.image;
                    *aw_obj_access(o) = req.access;
                }
                *aw_obj_inherit(o) = req.inherit ? 1 : 0;
                if (aw_handle_install((HANDLE)(uintptr_t)req.handle, o)) {
                    resp.status = 0;
                    gotfd = -1; /* owned by the handle object */
                } else {
                    resp.status = 1;
                    free(o);
                }
            }
            if (gotfd >= 0)
                close(gotfd);
            send_resp_pkt(fd, &resp, -1);
        } else if (req.op == XFER_OP_EXPORT) {
            if (gotfd >= 0) {
                close(gotfd);
                gotfd = -1;
            }
            aw_object *o = aw_handle_object((HANDLE)(uintptr_t)req.handle);
            int otype = o ? aw_obj_type(o) : -1;
            if (o && (otype == H_FILE || otype == H_MAPPING) && aw_obj_fd(o) >= 0) {
                int sfd = aw_obj_fd(o);
                resp.status = 0;
                resp.type = otype;
                resp.access = *aw_obj_access(o);
                resp.inherit = *aw_obj_inherit(o);
                resp.image = *aw_obj_image(o);
                resp.size = otype == H_MAPPING ? (uint64_t)(uintptr_t)*aw_obj_ext(o) : 0;
                int sent = send_resp_pkt(fd, &resp, sfd);
                if (req.close_source)
                    __aw_kernel32_CloseHandle((HANDLE)(uintptr_t)req.handle);
                if (!sent)
                    break;
            } else {
                send_resp_pkt(fd, &resp, -1);
            }
        } else if (req.op == XFER_OP_CLOSE) {
            if (gotfd >= 0) {
                close(gotfd);
                gotfd = -1;
            }
            if (__aw_kernel32_CloseHandle((HANDLE)(uintptr_t)req.handle))
                resp.status = 0;
            send_resp_pkt(fd, &resp, -1);
        }
    }
    close(fd);
    return NULL;
}

static void handle_ctl_start(int fd)
{
    struct xfer_child_args *a = malloc(sizeof *a);
    if (!a) {
        close(fd);
        return;
    }
    a->fd = fd;
    pthread_t t;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&t, &at, handle_ctl_thread, a) != 0) {
        free(a);
        close(fd);
    }
    pthread_attr_destroy(&at);
}

/* One request/response transaction on a child's control channel (hctl_lock held). */
static int ctl_xfer_locked(struct child *c, const struct xfer_req *req, int sfd, struct xfer_resp *resp,
                           int *rfd)
{
    *rfd = -1;
    struct iovec iov = {(void *)req, sizeof *req};
    char cbuf[CMSG_SPACE(sizeof(int))];
    struct msghdr mh;
    memset(&mh, 0, sizeof mh);
    mh.msg_iov = &iov;
    mh.msg_iovlen = 1;
    if (sfd >= 0) {
        memset(cbuf, 0, sizeof cbuf);
        mh.msg_control = cbuf;
        mh.msg_controllen = sizeof cbuf;
        struct cmsghdr *cm = CMSG_FIRSTHDR(&mh);
        cm->cmsg_level = SOL_SOCKET;
        cm->cmsg_type = SCM_RIGHTS;
        cm->cmsg_len = CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(cm), &sfd, sizeof(int));
    }
    ssize_t r;
    do {
        r = sendmsg(c->hctl, &mh, MSG_NOSIGNAL);
    } while (r < 0 && errno == EINTR);
    if (r != (ssize_t)sizeof *req)
        return 0;
    return recv_resp_pkt(c->hctl, resp, rfd);
}

static struct child *child_of(HANDLE proc)
{
    aw_object *po = aw_handle_get(proc, H_PROCESS);
    struct child *c = po ? *aw_obj_ext(po) : NULL;
    return c && c->is_child && c->pid != getpid() ? c : NULL;
}

int aw_process_is_self(HANDLE h)
{
    if ((intptr_t)h == -1)
        return 1;
    aw_object *o = aw_handle_get(h, H_PROCESS);
    struct child *c = o ? *aw_obj_ext(o) : NULL;
    return c && c->pid == getpid();
}

int aw_process_is_child(HANDLE h)
{
    return child_of(h) != NULL;
}

/* DuplicateHandle from this process into a child process: 1 success, 0 failure (last error set),
 * -1 when the target is not a child (the caller duplicates locally). */
int aw_child_duplicate_handle(HANDLE target, HANDLE src, DWORD access, BOOL inherit, DWORD options, HANDLE *out)
{
    struct child *c = child_of(target);
    if (!c)
        return -1;
    if (c->hctl < 0) {
        aw_set_last_error(6);
        return 0;
    }
    aw_object *so = aw_handle_object(src);
    int stype = so ? aw_obj_type(so) : -1;
    int sfd = so ? aw_obj_fd(so) : -1;
    if (!so || (stype != H_FILE && stype != H_MAPPING) || sfd < 0) {
        aw_set_last_error(6);
        return 0;
    }
    DWORD want = 0;
    if (stype == H_MAPPING) {
        DWORD orig = *aw_obj_access(so) ? *aw_obj_access(so) : 0x1f;
        want = (options & 2 /* DUPLICATE_SAME_ACCESS */) ? orig : access;
        if (want & ~orig) {
            aw_set_last_error(5);
            return 0;
        }
    }
    HANDLE result = NULL;
    int ok = 0;
    pthread_mutex_lock(&c->hctl_lock);
    for (int tries = 0; tries < 1024; tries++) {
        HANDLE cand = c->next_handle;
        if ((uintptr_t)cand + 4 > 0x3fffc) {
            aw_set_last_error(6);
            break;
        }
        c->next_handle = (HANDLE)((uintptr_t)cand + 4);
        struct xfer_req req;
        memset(&req, 0, sizeof req);
        req.magic = XFER_MAGIC;
        req.op = XFER_OP_INSTALL;
        req.type = stype;
        req.handle = (uint32_t)(uintptr_t)cand;
        req.access = want;
        req.inherit = inherit ? 1 : 0;
        req.image = stype == H_MAPPING ? *aw_obj_image(so) : 0;
        req.size = stype == H_MAPPING ? (uint64_t)(uintptr_t)*aw_obj_ext(so) : 0;
        struct xfer_resp resp;
        int rfd = -1;
        if (!ctl_xfer_locked(c, &req, sfd, &resp, &rfd)) {
            aw_set_last_error(6);
            break;
        }
        if (rfd >= 0)
            close(rfd);
        if (resp.status == 0) {
            result = cand;
            ok = 1;
            break;
        }
        if (resp.status != 1)
            break;
    }
    pthread_mutex_unlock(&c->hctl_lock);
    if (!ok)
        return 0;
    if (out)
        *out = result;
    if (options & 1) /* DUPLICATE_CLOSE_SOURCE */
        __aw_kernel32_CloseHandle(src);
    return 1;
}

/* DuplicateHandle with a child process as the source process, importing the handle into this
 * process: 1 success, 0 failure (last error set), -1 when the source is not a child. */
int aw_child_export_handle(HANDLE source, HANDLE src, DWORD access, BOOL inherit, DWORD options, HANDLE *out)
{
    struct child *c = child_of(source);
    if (!c)
        return -1;
    if (c->hctl < 0) {
        aw_set_last_error(6);
        return 0;
    }
    struct xfer_req req;
    memset(&req, 0, sizeof req);
    req.magic = XFER_MAGIC;
    req.op = XFER_OP_EXPORT;
    req.handle = (uint32_t)(uintptr_t)src;
    req.close_source = (options & 1) ? 1 : 0;
    struct xfer_resp resp;
    int rfd = -1;
    pthread_mutex_lock(&c->hctl_lock);
    int tr = ctl_xfer_locked(c, &req, -1, &resp, &rfd);
    pthread_mutex_unlock(&c->hctl_lock);
    if (!tr) {
        if (rfd >= 0)
            close(rfd);
        aw_set_last_error(6);
        return 0;
    }
    if (resp.status != 0 || rfd < 0 || (resp.type != H_FILE && resp.type != H_MAPPING)) {
        if (rfd >= 0)
            close(rfd);
        aw_set_last_error(6);
        return 0;
    }
    DWORD store_access = 0;
    if (resp.type == H_MAPPING) {
        DWORD orig = resp.access ? resp.access : 0x1f;
        DWORD want = (options & 2 /* DUPLICATE_SAME_ACCESS */) ? orig : access;
        if (want & ~orig) {
            close(rfd);
            aw_set_last_error(5);
            return 0;
        }
        store_access = want ? want : orig;
    }
    HANDLE h = aw_handle_import(resp.type, rfd, store_access, inherit ? 1 : 0, (int)resp.image, resp.size);
    if (!h) {
        close(rfd);
        aw_set_last_error(8);
        return 0;
    }
    if (out)
        *out = h;
    return 1;
}

/* Close a handle in a child process (DuplicateHandle with target process NULL). */
int aw_child_close_handle(HANDLE source, HANDLE src)
{
    struct child *c = child_of(source);
    if (!c)
        return -1;
    if (c->hctl < 0) {
        aw_set_last_error(6);
        return 0;
    }
    struct xfer_req req;
    memset(&req, 0, sizeof req);
    req.magic = XFER_MAGIC;
    req.op = XFER_OP_CLOSE;
    req.handle = (uint32_t)(uintptr_t)src;
    struct xfer_resp resp;
    int rfd = -1;
    pthread_mutex_lock(&c->hctl_lock);
    int tr = ctl_xfer_locked(c, &req, -1, &resp, &rfd);
    pthread_mutex_unlock(&c->hctl_lock);
    if (rfd >= 0)
        close(rfd);
    if (!tr) {
        aw_set_last_error(6);
        return 0;
    }
    if (resp.status != 0) {
        aw_set_last_error(6);
        return 0;
    }
    return 1;
}

/* Child startup: rebuild the handles the parent passed at their same numeric values. The
 * descriptors stayed open across execve (the parent cleared FD_CLOEXEC before executing). */
void aw_handle_inherit_init(void)
{
    const char *cfd = getenv("ANYWIN_HANDLE_CTL_FD");
    if (cfd && *cfd) {
        int fd = atoi(cfd);
        unsetenv("ANYWIN_HANDLE_CTL_FD");
        if (fd >= 0)
            handle_ctl_start(fd);
    }
    const char *env = getenv("ANYWIN_INHERIT_HANDLES");
    if (!env)
        return;
    char *copy = strdup(env);
    unsetenv("ANYWIN_INHERIT_HANDLES");
    if (!copy)
        return;
    for (char *e = copy; e && *e;) {
        char *next = strchr(e, ';');
        if (next)
            *next++ = 0;
        unsigned long h = 0, fd = 0, image = 0, access = 0;
        unsigned long long size = 0;
        int type = 0;
        if (sscanf(e, "%lx:%d:%lx:%llx:%lu:%lx", &h, &type, &fd, &size, &image, &access) >= 4) {
            if ((type == H_FILE || type == H_MAPPING) && (int)fd >= 0) {
                aw_object *o = aw_object_new(type);
                aw_obj_set_fd(o, (int)fd);
                if (type == H_MAPPING) {
                    *aw_obj_ext(o) = (void *)(uintptr_t)size;
                    *aw_obj_image(o) = (int)image;
                    *aw_obj_access(o) = (DWORD)access;
                }
                *aw_obj_inherit(o) = 1;
                if (!aw_handle_install((HANDLE)(uintptr_t)h, o)) {
                }
            }
        }
        e = next;
    }
    free(copy);
}

/* Forks, redirects the standard handles, and execs. Returns 0 or a Windows error code. */
static DWORD spawn(const char *app, char *cmdline, const char *cwd, const void *env, int env_wide, DWORD flags,
                   int nice, const STARTUPINFO_A *si, pid_t *pid_out, const char *inherit_meta,
                   const int *inh_fds, int ninh_fds, int *ctl_out)
{
    int argc = 0;
    char **argv = cmdline ? split_command(cmdline, &argc) : NULL;
    if (!app && (!argv || !argv[0])) {
        free_strings(argv);
        return ERR_INVALID_PARAMETER;
    }
    /* a program named on the command line only may be a Windows path (C:\dir\tool.exe) */
    char *prog = app ? aw_exe_unix_path(app)
                 : strchr(argv[0], '\\') || (argv[0][0] && argv[0][1] == ':') ? aw_exe_unix_path(argv[0])
                 : !strcasecmp(argv[0], aw_exe_win)                            ? strdup(aw_exe_unix)
                                                                               : strdup(argv[0]);
    char *dir = cwd ? aw_unix_path(cwd) : NULL;
    int ctl[2] = {-1, -1};
    if (ctl_out)
        socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, ctl);
    char **envp = env ? env_from_block(env, env_wide) : NULL;
    if (!argv || !argv[0]) {
        /* no command line: argv[0] is the program itself */
        free(argv);
        argv = calloc(2, sizeof *argv);
        argv[0] = strdup(prog);
    }
    /* a PE file that was relinked into this ELF runs from there (relative to the child's folder) */
    int progfd = -1;
    if (strcmp(prog, aw_exe_unix)) {
        char *full = NULL, here[4096];
        const char *base = dir ? dir : getcwd(here, sizeof here);
        if (prog[0] == '/' || !base || asprintf(&full, "%s/%s", base, prog) < 0)
            full = strdup(prog);
        progfd = aw_program_open(full);
        if (progfd >= 0)
            envp = env_with_vars(envp, full, inherit_meta, ctl[1]);
        free(full);
    } else if (aw_image_path_unix[0]) {
        envp = env_with_vars(envp, aw_image_path_unix, inherit_meta, ctl[1]); /* a bundled program running itself */
    }
    if (!envp && inherit_meta && *inherit_meta)
        envp = env_with_vars(envp, NULL, inherit_meta, ctl[1]);
    int inh[3] = {-1, -1, -1};
    if (si && (si->dwFlags & STARTF_USESTDHANDLES)) {
        HANDLE hs[3] = {si->hStdInput, si->hStdOutput, si->hStdError};
        for (int i = 0; i < 3; i++)
            inh[i] = aw_handle_fd(hs[i]);
    }
    int pfd[2];
    if (pipe2(pfd, O_CLOEXEC) != 0) {
        DWORD e = map_errno(errno);
        free_strings(argv);
        free_strings(envp);
        free(prog);
        free(dir);
        if (progfd >= 0)
            close(progfd);
        if (ctl[0] >= 0)
            close(ctl[0]);
        if (ctl[1] >= 0)
            close(ctl[1]);
        return e;
    }
    fflush(NULL); /* buffered output must not be written twice by the child */
    pid_t pid = fork();
    if (pid < 0) {
        DWORD e = map_errno(errno);
        close(pfd[0]);
        close(pfd[1]);
        free_strings(argv);
        free_strings(envp);
        free(prog);
        free(dir);
        if (progfd >= 0)
            close(progfd);
        if (ctl[0] >= 0)
            close(ctl[0]);
        if (ctl[1] >= 0)
            close(ctl[1]);
        return e;
    }
    if (pid == 0) {
        close(pfd[0]);
        if (ctl[0] >= 0)
            close(ctl[0]);
        if (ctl[1] >= 0) {
            int fl = fcntl(ctl[1], F_GETFD);
            if (fl >= 0)
                fcntl(ctl[1], F_SETFD, fl & ~FD_CLOEXEC);
        }
        if (flags & DETACHED_PROCESS)
            setsid();
        if (nice != INT_MIN) /* not the forking thread's nice, which its level may have moved */
            setpriority(PRIO_PROCESS, 0, nice);
        if (inh[0] >= 0 || inh[1] >= 0 || inh[2] >= 0) {
            /* duplicate every source first: a source may be one of the target fds */
            int src[3];
            for (int i = 0; i < 3; i++)
                src[i] = inh[i] >= 0 ? fcntl(inh[i], F_DUPFD, 10) : -1;
            for (int i = 0; i < 3; i++)
                if (src[i] >= 0)
                    dup2(src[i], i);
            for (int i = 0; i < 3; i++)
                if (src[i] >= 0)
                    close(src[i]);
        }
        /* inherit_meta lists file/mapping handles: their descriptors must survive execve */
        for (int i = 0; i < ninh_fds; i++) {
            int fl = fcntl(inh_fds[i], F_GETFD);
            if (fl >= 0)
                fcntl(inh_fds[i], F_SETFD, fl & ~FD_CLOEXEC);
        }
        if (dir && chdir(dir) != 0) {
            int e = errno;
            (void)!write(pfd[1], &e, sizeof e);
            _exit(127);
        }
        if (progfd >= 0)
            fexecve(progfd, argv, envp);
        else if (envp)
            execve(prog, argv, envp);
        else
            execv(prog, argv);
        int e = errno;
        (void)!write(pfd[1], &e, sizeof e);
        _exit(127);
    }
    close(pfd[1]);
    if (ctl[1] >= 0)
        close(ctl[1]);
    if (progfd >= 0)
        close(progfd);
    int err = 0;
    ssize_t r;
    do
        r = read(pfd[0], &err, sizeof err);
    while (r < 0 && errno == EINTR);
    close(pfd[0]);
    /* a file the program wrote itself has no execute permission (Windows has none), hence EACCES */
    int is_pe = r == (ssize_t)sizeof err && (err == ENOEXEC || err == EACCES) && aw_report_unbundled_program(prog);
    free_strings(argv);
    free_strings(envp);
    free(prog);
    free(dir);
    if (r == (ssize_t)sizeof err) {
        int st;
        waitpid(pid, &st, 0); /* the child exited after reporting the failure */
        if (ctl[0] >= 0)
            close(ctl[0]);
        return is_pe ? 193 /* ERROR_BAD_EXE_FORMAT */ : map_errno(err);
    }
    if (ctl_out)
        *ctl_out = ctl[0];
    else if (ctl[0] >= 0)
        close(ctl[0]);
    *pid_out = pid;
    return 0;
}

struct attr_entry_t { uintptr_t attr; SIZE_T size; void *value; };

API(kernel32, BOOL, CreateProcessA, (const char *app, char *cmdline, void *pattr, void *tattr, BOOL inherit,
                                     DWORD flags, void *env, const char *cwd, STARTUPINFO_A *si,
                                     PROCESS_INFORMATION_L *pi))
{
    (void)pattr;
    (void)tattr;
    if (!pi || !si || si->cb < sizeof(STARTUPINFO_A) - 16)
        return fail(ERR_INVALID_PARAMETER), FALSE;
    if (!app && !cmdline)
        return fail(ERR_INVALID_PARAMETER), FALSE;
    /* handles the child table must contain after CreateProcess */
    HANDLE inherited[512];
    int ninherited = 0;
    int explicit_list = 0;
    if ((flags & 0x00080000u /* EXTENDED_STARTUPINFO_PRESENT */) &&
        si->cb >= sizeof(STARTUPINFO_A) + sizeof(void *)) {
        void *al = *(void **)((char *)si + sizeof(STARTUPINFO_A));
        if (al) {
            DWORD count = ((DWORD *)al)[1];
            unsigned char *base = (unsigned char *)al + 2 * sizeof(DWORD);
            for (DWORD k = 0; k < count && k < 64; k++) {
                unsigned char *ent = base + (size_t)k * sizeof(struct attr_entry_t);
                uintptr_t attr = *(uintptr_t *)ent;
                SIZE_T size = *(SIZE_T *)(ent + sizeof(uintptr_t));
                void *val = *(void **)(ent + sizeof(uintptr_t) + sizeof(SIZE_T));
                if (attr == 0x00020002u /* PROC_THREAD_ATTRIBUTE_HANDLE_LIST */ && val && size >= sizeof(HANDLE)) {
                    explicit_list = 1;
                    int cnt = (int)(size / sizeof(HANDLE));
                    for (int j = 0; j < cnt && ninherited < 512; j++) {
                        HANDLE h = ((const HANDLE *)val)[j];
                        if (aw_handle_object(h))
                            inherited[ninherited++] = h;
                    }
                }
            }
        }
    }
    if (!explicit_list && inherit) {
        int total = aw_handle_list_inheritable(NULL, 0);
        if (total > 0) {
            HANDLE *tmp = malloc((size_t)total * sizeof(HANDLE));
            if (tmp) {
                int got = aw_handle_list_inheritable(tmp, total);
                for (int i = 0; i < got && ninherited < 512; i++)
                    inherited[ninherited++] = tmp[i];
                free(tmp);
            }
        }
    }
    int inh_fds[512];
    int ninh_fds = 0;
    char *inherit_meta = ninherited ? inherit_serialize(inherited, ninherited, inh_fds, &ninh_fds, 512) : NULL;
    pid_t pid = 0;
    DWORD cls = 0;
    int nice = aw_child_nice(flags, &cls);
    int ctl_parent = -1;
    DWORD e = spawn(app, cmdline, cwd, env, (flags & CREATE_UNICODE_ENVIRONMENT) ? 1 : 0, flags, nice, si, &pid,
                    inherit_meta, inh_fds, ninh_fds, &ctl_parent);
    free(inherit_meta);
    if (e)
        return fail(e), FALSE;
    struct child *c = new_record(pid, 1);
    if (c) {
        c->prio_class = cls;
        if (nice != INT_MIN) {
            c->prio_home = nice;
            c->prio_home_known = 1;
        }
        c->hctl = ctl_parent;
        if (ctl_parent >= 0) {
            pthread_mutex_init(&c->hctl_lock, NULL);
            c->hctl_lock_init = 1;
        }
    } else if (ctl_parent >= 0) {
        close(ctl_parent);
    }
    HANDLE hp = c ? make_handle(c, 0) : NULL;
    HANDLE ht = hp ? make_handle(c, 1) : NULL;
    if (!ht) {
        if (hp)
            __aw_kernel32_CloseHandle(hp);
        else if (c) {
            if (c->hctl >= 0)
                close(c->hctl);
            if (c->hctl_lock_init)
                pthread_mutex_destroy(&c->hctl_lock);
            free(c);
        }
        kill(pid, SIGKILL);
        waitpid(pid, NULL, 0);
        return fail(8), FALSE;
    }
    c->image = child_image(app, cmdline);
    pi->hProcess = hp;
    pi->hThread = ht;
    pi->dwProcessId = (DWORD)pid;
    pi->dwThreadId = (DWORD)pid; /* the runtime has no separate thread id for the primary thread */
    aw_set_last_error(0);
    return TRUE;
}

API(kernel32, BOOL, GetExitCodeProcess, (HANDLE h, DWORD *code))
{
    if (h == (HANDLE)-1) { /* the current process */
        if (code)
            *code = STILL_ACTIVE;
        return TRUE;
    }
    aw_object *o = aw_handle_get(h, H_PROCESS);
    if (!o)
        return fail(ERR_INVALID_HANDLE), FALSE;
    aw_process_poll(o);
    if (code)
        *code = aw_obj_finished(o) ? aw_obj_exit_code(o) : STILL_ACTIVE;
    return TRUE;
}

API(kernel32, HANDLE, OpenProcess, (DWORD access, BOOL inherit, DWORD pid))
{
    (void)access;
    (void)inherit;
    if (pid == 0)
        return fail(ERR_INVALID_PARAMETER), NULL;
    if (kill((pid_t)pid, 0) != 0 && errno == ESRCH)
        return fail(ERR_INVALID_PARAMETER), NULL;
    struct child *c = new_record((pid_t)pid, 0);
    if (!c)
        return fail(8), NULL;
    HANDLE h = make_handle(c, 0);
    if (!h) {
        free(c);
        return fail(8), NULL;
    }
    return h;
}

/* pid of a process handle: this process for the pseudo handle (-1); 0 when h is not a process */
int aw_process_pid(HANDLE h)
{
    if (h == (HANDLE)-1)
        return (int)getpid();
    aw_object *o = aw_handle_get(h, H_PROCESS);
    struct child *c = o ? *aw_obj_ext(o) : NULL;
    return c && !c->reaped ? (int)c->pid : 0; /* a reaped child's pid may belong to another process now */
}

/* ---- priority classes ----------------------------------------------------------------
 * This process's class and its threads' levels are kept in sync.c ("priorities"). For another
 * process the record keeps what was set through it; a class nobody set is read from the nice of
 * the process's main thread. */

/* the record of a process handle, or NULL */
static struct child *record_of(HANDLE h)
{
    aw_object *o = aw_handle_get(h, H_PROCESS);
    return o ? *aw_obj_ext(o) : NULL;
}

static int child_home_locked(struct child *c)
{
    if (!c->prio_home_known) {
        errno = 0;
        int n = getpriority(PRIO_PROCESS, (id_t)c->pid);
        c->prio_home = n == -1 && errno ? 0 : n;
        c->prio_home_known = 1;
    }
    return c->prio_home;
}

/* the nice of a NORMAL-level thread of the record's process */
static int child_class_nice_locked(struct child *c)
{
    return c->prio_class ? aw_priority_class_nice(c->prio_class) : child_home_locked(c);
}

/* Moves the nice of every thread of pid by `by`, so the levels its threads have among themselves
 * stay (within the nice range). */
static void shift_threads(pid_t pid, int by, int home, int floor)
{
    if (!by)
        return;
    char path[64];
    snprintf(path, sizeof path, "/proc/%d/task", (int)pid);
    DIR *d = opendir(path);
    if (!d)
        return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        char *end;
        unsigned long tid = strtoul(e->d_name, &end, 10);
        if (!tid || *end)
            continue;
        errno = 0;
        int n = getpriority(PRIO_PROCESS, (id_t)tid);
        if (n == -1 && errno)
            continue;
        setpriority(PRIO_PROCESS, (id_t)tid, aw_nice_allowed(n + by, home, floor));
    }
    closedir(d);
}

API(kernel32, DWORD, GetPriorityClass, (HANDLE h))
{
    int pid = aw_process_pid(h);
    if (!pid)
        return fail(ERR_INVALID_HANDLE);
    if (pid == (int)getpid())
        return aw_priority_class();
    struct child *c = record_of(h);
    pthread_mutex_lock(&child_lock);
    DWORD cls = c ? c->prio_class : 0;
    pthread_mutex_unlock(&child_lock);
    if (cls)
        return cls;
    errno = 0;
    int nice = getpriority(PRIO_PROCESS, (id_t)pid);
    if (nice == -1 && errno)
        return fail(map_errno(errno));
    return aw_priority_class_of_nice(nice);
}

/* Background mode (PROCESS_MODE_BACKGROUND_BEGIN / END) is for the current process only. Without the
 * right to reach nice -20, REALTIME becomes HIGH (see aw_set_priority_class). */
API(kernel32, BOOL, SetPriorityClass, (HANDLE h, DWORD cls))
{
    int pid = aw_process_pid(h);
    if (!pid)
        return fail(ERR_INVALID_HANDLE), FALSE;
    if (pid == (int)getpid()) {
        DWORD e = aw_set_priority_class(cls);
        if (e)
            return fail(e), FALSE;
        aw_set_last_error(0);
        return TRUE;
    }
    int nice = aw_priority_class_nice(cls);
    struct child *c = record_of(h);
    if (nice == INT_MIN)
        return fail(ERR_INVALID_PARAMETER), FALSE;
    if (!c)
        return fail(ERR_INVALID_HANDLE), FALSE;
    int floor = aw_nice_floor(pid);
    if (cls == AW_REALTIME_PRIORITY_CLASS && floor > -20) {
        cls = AW_HIGH_PRIORITY_CLASS;
        nice = aw_priority_class_nice(cls);
    }
    pthread_mutex_lock(&child_lock);
    if (c->reaped) { /* its pid may name another process now */
        pthread_mutex_unlock(&child_lock);
        return fail(ERR_INVALID_HANDLE), FALSE;
    }
    int home = child_home_locked(c);
    shift_threads(c->pid, nice - child_class_nice_locked(c), home, floor);
    c->prio_class = cls;
    pthread_mutex_unlock(&child_lock);
    aw_set_last_error(0);
    return TRUE;
}

/* SetThreadPriority on a process handle: the primary-thread handle CreateProcess returns is the
 * process record, so the level goes to the process's main thread (whose tid is the pid). */
BOOL aw_process_set_thread_priority(HANDLE h, int level)
{
    struct child *c = record_of(h);
    int pid = aw_process_pid(h);
    if (!c || !pid)
        return fail(ERR_INVALID_HANDLE), FALSE;
    int floor = aw_nice_floor(pid);
    pthread_mutex_lock(&child_lock);
    if (!c->reaped) {
        int home = child_home_locked(c);
        int want = child_class_nice_locked(c) + aw_priority_level_delta(level);
        setpriority(PRIO_PROCESS, (id_t)c->pid, aw_nice_allowed(want, home, floor));
    }
    c->prio_level = level;
    pthread_mutex_unlock(&child_lock);
    return TRUE;
}

int aw_process_get_thread_priority(HANDLE h)
{
    struct child *c = record_of(h);
    if (!c)
        return fail(ERR_INVALID_HANDLE), 0x7fffffff; /* THREAD_PRIORITY_ERROR_RETURN */
    pthread_mutex_lock(&child_lock);
    int level = c->prio_level;
    pthread_mutex_unlock(&child_lock);
    return level;
}

/* ---- times ---------------------------------------------------------------------------- */
static void put_ft(FILETIME *ft, uint64_t v)
{
    ft->dwLowDateTime = (DWORD)v;
    ft->dwHighDateTime = (DWORD)(v >> 32);
}

static uint64_t tv_100ns(struct timeval tv) { return (uint64_t)tv.tv_sec * 10000000ull + (uint64_t)tv.tv_usec * 10u; }

static void fill_times(int who, FILETIME *creation, FILETIME *exit, FILETIME *kernel, FILETIME *user, int finished)
{
    struct rusage ru;
    if (getrusage(who, &ru) != 0)
        memset(&ru, 0, sizeof ru);
    if (creation) {
        uint64_t start = ((uint64_t)started.tv_sec + 11644473600ull) * 10000000ull + (uint64_t)started.tv_nsec / 100u;
        put_ft(creation, start);
    }
    if (exit)
        put_ft(exit, finished ? aw_now_filetime() : 0);
    if (kernel)
        put_ft(kernel, tv_100ns(ru.ru_stime));
    if (user)
        put_ft(user, tv_100ns(ru.ru_utime));
}

API(kernel32, BOOL, GetProcessTimes, (HANDLE h, FILETIME *creation, FILETIME *exit, FILETIME *kernel, FILETIME *user))
{
    if (h == (HANDLE)-1) {
        fill_times(RUSAGE_SELF, creation, exit, kernel, user, 0);
        return TRUE;
    }
    aw_object *o = aw_handle_get(h, H_PROCESS);
    if (!o)
        return fail(ERR_INVALID_HANDLE), FALSE;
    aw_process_poll(o);
    struct child *c = *aw_obj_ext(o);
    /* the children's usage is cumulative for all children: it is the best figure available */
    fill_times(c && c->is_child ? RUSAGE_CHILDREN : RUSAGE_SELF, creation, exit, kernel, user,
               aw_obj_finished(o));
    return TRUE;
}

API(kernel32, BOOL, GetThreadTimes, (HANDLE h, FILETIME *creation, FILETIME *exit, FILETIME *kernel, FILETIME *user))
{
    /* the calling thread's own usage; other threads are reported with the process total */
    int who = (h == (HANDLE)-2 || h == aw_current_thread_handle()) ? RUSAGE_THREAD : RUSAGE_SELF;
    if (!h)
        return fail(ERR_INVALID_HANDLE), FALSE;
    fill_times(who, creation, exit, kernel, user, 0);
    return TRUE;
}
