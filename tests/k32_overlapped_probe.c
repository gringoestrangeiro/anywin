/* ReadFile / WriteFile with an OVERLAPPED: the offset decides where a file is read and written
 * (0xFFFFFFFF:0xFFFFFFFF appends), the file pointer follows the I/O, pipes ignore the offset, and
 * the completion reaches the OVERLAPPED's event and the handle's completion port (none when the
 * event's low bit is set or FILE_SKIP_COMPLETION_PORT_ON_SUCCESS is on). CreateIoCompletionPort with
 * a handle and no existing port creates the port and associates the handle.  Console program; prints
 * "ok ..." / "FAIL ..." per check. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

static int fails;
static void check(int ok, const char *what)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        fails++;
}

static OVERLAPPED at(DWORD lo, DWORD hi, HANDLE ev)
{
    OVERLAPPED o;
    memset(&o, 0, sizeof o);
    o.Offset = lo;
    o.OffsetHigh = hi;
    o.hEvent = ev;
    return o;
}

int main(void)
{
    char dir[MAX_PATH], path[MAX_PATH], buf[64];
    DWORD n = 0;
    GetTempPathA(MAX_PATH, dir);
    GetTempFileNameA(dir, "aov", 0, path);
    HANDLE f = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    check(f != INVALID_HANDLE_VALUE, "CreateFile");
    check(WriteFile(f, "AAAAAAAAAA", 10, &n, NULL) && n == 10, "plain WriteFile");
    SetFilePointer(f, 0, NULL, FILE_BEGIN);

    /* the write goes to the OVERLAPPED offset, not to the file pointer */
    HANDLE ev = CreateEventA(NULL, TRUE, FALSE, NULL);
    OVERLAPPED o = at(4, 0, ev);
    check(WriteFile(f, "BB", 2, &n, &o) && n == 2, "WriteFile at offset 4");
    check(WaitForSingleObject(ev, 0) == WAIT_OBJECT_0, "write completion sets hEvent");
    check(GetOverlappedResult(f, &o, &n, FALSE) && n == 2, "GetOverlappedResult after the write -> 2");
    check(SetFilePointer(f, 0, NULL, FILE_CURRENT) == 6, "file pointer follows the positioned write");

    o = at(0xFFFFFFFF, 0xFFFFFFFF, NULL);
    check(WriteFile(f, "CC", 2, &n, &o) && n == 2, "WriteFile at 0xFFFFFFFF:0xFFFFFFFF");
    check(GetFileSize(f, NULL) == 12, "that write appended");

    ResetEvent(ev);
    o = at(2, 0, ev);
    memset(buf, 0, sizeof buf);
    check(ReadFile(f, buf, 4, &n, &o) && n == 4 && !memcmp(buf, "AABB", 4), "ReadFile at offset 2 -> AABB");
    check(WaitForSingleObject(ev, 0) == WAIT_OBJECT_0, "read completion sets hEvent");
    check(o.InternalHigh == 4, "OVERLAPPED.InternalHigh holds the byte count");
    memset(buf, 0, sizeof buf);
    check(ReadFile(f, buf, 2, &n, NULL) && n == 2 && !memcmp(buf, "AA", 2), "file pointer follows the positioned read");
    o = at(0, 0, NULL);
    memset(buf, 0, sizeof buf);
    check(ReadFile(f, buf, sizeof buf, &n, &o) && n == 12 && !memcmp(buf, "AAAABBAAAACC", 12), "whole file");

    /* completion port: a packet per request, none when the event's low bit is set or on skip-on-success */
    HANDLE port = CreateIoCompletionPort(INVALID_HANDLE_VALUE, NULL, 0, 0);
    check(port && CreateIoCompletionPort(f, port, 0x77, 0) == port, "associate the file with a port");
    o = at(0, 0, NULL);
    check(WriteFile(f, "D", 1, &n, &o), "WriteFile on an associated handle");
    DWORD bytes = 0;
    ULONG_PTR key = 0;
    OVERLAPPED *po = NULL;
    check(GetQueuedCompletionStatus(port, &bytes, &key, &po, 1000) && bytes == 1 && key == 0x77 && po == &o,
          "the write queued its completion packet");
    o = at(0, 0, NULL);
    check(ReadFile(f, buf, 3, &n, &o), "ReadFile on an associated handle");
    check(GetQueuedCompletionStatus(port, &bytes, &key, &po, 1000) && bytes == 3 && po == &o,
          "the read queued its completion packet");
    ResetEvent(ev);
    o = at(0, 0, (HANDLE)((ULONG_PTR)ev | 1));
    check(WriteFile(f, "E", 1, &n, &o), "WriteFile with hEvent|1");
    check(WaitForSingleObject(ev, 0) == WAIT_OBJECT_0, "hEvent|1 still sets the event");
    check(!GetQueuedCompletionStatus(port, &bytes, &key, &po, 0) && GetLastError() == WAIT_TIMEOUT,
          "hEvent|1 queues no packet");
    check(SetFileCompletionNotificationModes(f, FILE_SKIP_COMPLETION_PORT_ON_SUCCESS), "skip on success");
    o = at(0, 0, NULL);
    check(WriteFile(f, "F", 1, &n, &o), "WriteFile with skip on success");
    check(!GetQueuedCompletionStatus(port, &bytes, &key, &po, 0), "skip on success queues no packet");
    CloseHandle(port);

    /* no existing port: CreateIoCompletionPort creates one and associates the handle in one call */
    port = CreateIoCompletionPort(f, NULL, 0x99, 0);
    check(port != NULL && port != INVALID_HANDLE_VALUE, "CreateIoCompletionPort(file, NULL) creates a port");
    check(SetFileCompletionNotificationModes(f, 0), "clear skip on success");
    o = at(0, 0, NULL);
    check(WriteFile(f, "G", 1, &n, &o), "WriteFile after the one-call association");
    check(GetQueuedCompletionStatus(port, &bytes, &key, &po, 1000) && key == 0x99 && po == &o,
          "the new port receives the packet with its key");
    check(CreateIoCompletionPort(f, (HANDLE)(ULONG_PTR)0x1234, 0, 0) == NULL &&
              GetLastError() == ERROR_INVALID_HANDLE,
          "a bogus existing port -> ERROR_INVALID_HANDLE");
    CloseHandle(port);
    CloseHandle(f);
    DeleteFileA(path);

    /* pipes have no position: the offset is ignored */
    HANDLE rd, wr;
    check(CreatePipe(&rd, &wr, NULL, 0), "CreatePipe");
    o = at(100, 0, NULL);
    check(WriteFile(wr, "pipe", 4, &n, &o) && n == 4, "WriteFile with an OVERLAPPED on a pipe");
    o = at(50, 0, NULL);
    memset(buf, 0, sizeof buf);
    check(ReadFile(rd, buf, 4, &n, &o) && n == 4 && !memcmp(buf, "pipe", 4), "ReadFile with an OVERLAPPED on a pipe");
    CloseHandle(rd);
    CloseHandle(wr);
    CloseHandle(ev);

    if (fails)
        return 1;
    printf("k32_overlapped: ok\n");
    return 0;
}
