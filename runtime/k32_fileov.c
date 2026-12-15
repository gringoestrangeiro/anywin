/* kernel32: overlapped ReadFile/WriteFile on stream handles (pipes, sockets, terminals).
 *
 * A seekable file completes in the call (file.c / kernel32.c). A stream handle cannot be read or
 * written without blocking, so with an OVERLAPPED the request is handed to a worker: OVERLAPPED
 * goes to STATUS_PENDING, ReadFile/WriteFile return FALSE with ERROR_IO_PENDING, and the worker
 * waits for readiness (cancelable through an eventfd), does the transfer and completes through
 * aw_iocp_complete (OVERLAPPED fields, hEvent and the handle's completion port). CancelIo(Ex)
 * wakes the worker and waits for the completion; CloseHandle cancels and waits before closing the
 * descriptor. */
#include "aw.h"
#include "k32.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#define ERROR_IO_PENDING 997
#define ERROR_NOT_ENOUGH_MEMORY 8
#define STATUS_PENDING 0x103u
#define STATUS_CANCELLED 0xC0000120u
#define STATUS_PIPE_BROKEN 0xC000014Bu
#define STATUS_UNSUCCESSFUL 0xC0000001u

struct ovop {
    struct ovop *next;
    aw_object *obj;
    HANDLE h;
    int fd;
    int write;
    void *buf;
    DWORD n;
    void *ov;
    int efd; /* written to cancel */
    volatile int cancel_sent;
};

static pthread_mutex_t ov_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ov_idle = PTHREAD_COND_INITIALIZER;
static struct ovop *ov_list;

/* 0 when ready, -1 when cancelled, -2 on a poll error */
static int wait_ready(struct ovop *o, short events)
{
    for (;;) {
        struct pollfd pf[2] = {{.fd = o->fd, .events = events}, {.fd = o->efd, .events = POLLIN}};
        int r = poll(pf, 2, -1);
        if (r < 0 && errno == EINTR)
            continue;
        if (r < 0)
            return -2;
        if (pf[1].revents & POLLIN)
            return -1;
        if (pf[0].revents & (events | POLLHUP | POLLERR | POLLNVAL))
            return 0;
    }
}

static uint32_t errno_status(int e)
{
    if (e == EPIPE || e == ECONNRESET || e == ENOTCONN)
        return STATUS_PIPE_BROKEN;
    return STATUS_UNSUCCESSFUL;
}

static void ov_finish(struct ovop *o, uint32_t status, uint64_t bytes)
{
    if (status == 0 && aw_iocp_skip_success(o->h))
        aw_iocp_complete(NULL, o->ov, 0, bytes);
    else
        aw_iocp_complete(o->h, o->ov, status, bytes);
    close(o->efd);
    pthread_mutex_lock(&ov_lock);
    for (struct ovop **pp = &ov_list; *pp; pp = &(*pp)->next)
        if (*pp == o) {
            *pp = o->next;
            break;
        }
    pthread_cond_broadcast(&ov_idle);
    pthread_mutex_unlock(&ov_lock);
    free(o);
}

static void *ov_worker(void *arg)
{
    struct ovop *o = arg;
    struct stat st;
    int is_sock = fstat(o->fd, &st) == 0 && S_ISSOCK(st.st_mode);
    if (!o->write) {
        for (;;) {
            int w = wait_ready(o, POLLIN);
            if (w == -1) {
                ov_finish(o, STATUS_CANCELLED, 0);
                return NULL;
            }
            if (w == -2) {
                ov_finish(o, STATUS_UNSUCCESSFUL, 0);
                return NULL;
            }
            ssize_t r;
            if (is_sock)
                r = recv(o->fd, o->buf, o->n, MSG_DONTWAIT);
            else
                r = read(o->fd, o->buf, o->n);
            if (r < 0 && errno == EINTR)
                continue;
            if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
                continue;
            if (r < 0) {
                ov_finish(o, errno_status(errno), 0);
            } else if (r == 0) {
                ov_finish(o, STATUS_PIPE_BROKEN, 0);
            } else {
                ov_finish(o, 0, (uint64_t)r);
            }
            return NULL;
        }
    }
    DWORD done = 0;
    while (done < o->n) {
        int w = wait_ready(o, POLLOUT);
        if (w == -1) {
            ov_finish(o, STATUS_CANCELLED, done);
            return NULL;
        }
        if (w == -2) {
            ov_finish(o, STATUS_UNSUCCESSFUL, done);
            return NULL;
        }
        DWORD chunk = o->n - done;
        if (chunk > 4096)
            chunk = 4096;
        ssize_t r;
        if (is_sock)
            r = send(o->fd, (const char *)o->buf + done, chunk, MSG_DONTWAIT | MSG_NOSIGNAL);
        else
            r = write(o->fd, (const char *)o->buf + done, chunk);
        if (r < 0 && errno == EINTR)
            continue;
        if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            continue;
        if (r < 0) {
            ov_finish(o, errno_status(errno), done);
            return NULL;
        }
        done += (DWORD)r;
    }
    ov_finish(o, 0, done);
    return NULL;
}

BOOL WINAPI aw_fileov_io(HANDLE h, aw_object *o, int write, void *buf, DWORD n, DWORD *transferred, void *ov)
{
    if (transferred)
        *transferred = 0;
    if (!ov)
        return FALSE;
    if (!buf && n) {
        aw_set_last_error(87);
        return FALSE;
    }
    int fd = aw_obj_fd(o);
    if (fd < 0) {
        aw_set_last_error(6);
        return FALSE;
    }
    if (n == 0) {
        if (aw_iocp_skip_success(h))
            aw_iocp_complete(NULL, ov, 0, 0);
        else
            aw_iocp_complete(h, ov, 0, 0);
        return TRUE;
    }
    HANDLE ev = AW_OV_EVENT(ov);
    if (ev) {
        aw_object *eo = aw_handle_get(ev, H_EVENT);
        if (eo)
            aw_obj_reset(eo);
    }
    struct ovop *op = calloc(1, sizeof *op);
    if (!op) {
        aw_set_last_error(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    op->efd = eventfd(0, EFD_CLOEXEC);
    if (op->efd < 0) {
        int e = errno;
        free(op);
        aw_set_last_error(aw_errno_to_win(e));
        return FALSE;
    }
    op->obj = o;
    op->h = h;
    op->fd = fd;
    op->write = write;
    op->buf = buf;
    op->n = n;
    op->ov = ov;
    __atomic_store_n(&AW_OV_STATUS(ov), (ULONG_PTR)STATUS_PENDING, __ATOMIC_RELEASE);
    __atomic_store_n(&AW_OV_BYTES(ov), 0, __ATOMIC_RELEASE);
    pthread_mutex_lock(&ov_lock);
    op->next = ov_list;
    ov_list = op;
    pthread_mutex_unlock(&ov_lock);
    pthread_t t;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&a, 256 * 1024);
    int rc = pthread_create(&t, &a, ov_worker, op);
    pthread_attr_destroy(&a);
    if (rc != 0) {
        op->cancel_sent = 1;
        pthread_mutex_lock(&ov_lock);
        for (struct ovop **pp = &ov_list; *pp; pp = &(*pp)->next)
            if (*pp == op) {
                *pp = op->next;
                break;
            }
        pthread_cond_broadcast(&ov_idle);
        pthread_mutex_unlock(&ov_lock);
        close(op->efd);
        free(op);
        __atomic_store_n(&AW_OV_STATUS(ov), (ULONG_PTR)STATUS_UNSUCCESSFUL, __ATOMIC_RELEASE);
        aw_set_last_error(aw_errno_to_win(rc));
        return FALSE;
    }
    aw_set_last_error(ERROR_IO_PENDING);
    return FALSE;
}

/* CancelIo / CancelIoEx: writes the cancel event of matching pending stream requests and waits for
 * their completions (so the OVERLAPPED is complete and any completion packet queued when this
 * returns). Returns 1 if there was a matching request. */
int aw_fileov_cancel(aw_object *o, void *ov)
{
    int found = 0;
    pthread_mutex_lock(&ov_lock);
    for (;;) {
        struct ovop *op = NULL;
        for (struct ovop *p = ov_list; p; p = p->next)
            if (p->obj == o && (!ov || p->ov == ov)) {
                op = p;
                break;
            }
        if (!op)
            break;
        found = 1;
        if (!op->cancel_sent) {
            op->cancel_sent = 1;
            uint64_t one = 1;
            ssize_t r = write(op->efd, &one, sizeof one);
            (void)r;
        }
        pthread_cond_wait(&ov_idle, &ov_lock);
    }
    pthread_mutex_unlock(&ov_lock);
    return found;
}

void aw_fileov_release(aw_object *o)
{
    pthread_mutex_lock(&ov_lock);
    for (;;) {
        int any = 0;
        for (struct ovop *p = ov_list; p; p = p->next)
            if (p->obj == o) {
                any = 1;
                if (!p->cancel_sent) {
                    p->cancel_sent = 1;
                    uint64_t one = 1;
                    ssize_t r = write(p->efd, &one, sizeof one);
                    (void)r;
                }
            }
        if (!any)
            break;
        pthread_cond_wait(&ov_idle, &ov_lock);
    }
    pthread_mutex_unlock(&ov_lock);
}
