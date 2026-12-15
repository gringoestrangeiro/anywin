/* Critical sections: recursion and the Windows-visible fields, mutual exclusion under contention,
 * and the x86-64 lock bias (a section first used by one thread is entered with plain stores; the
 * first other thread revokes the bias): revocation while the owner holds the section, TryEnter not
 * blocking on a biased section, a bias owner that has exited, revocation racing with the owner's
 * own enter/leave, and SleepConditionVariableCS on a biased section. Prints "ok <name>" per check
 * and "cs_probe: ok" at the end. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

static int failures;
static void check(int ok, const char *name)
{
    printf("%s %s\n", ok ? "ok" : "FAIL", name);
    fflush(stdout);
    if (!ok)
        failures++;
}

/* ---- mutual exclusion: a non-atomic counter and an "inside" flag ---- */
static CRITICAL_SECTION g_cs;
static volatile LONG g_inside, g_bad;
static long g_count;
static DWORD WINAPI hammer(LPVOID p)
{
    int n = (int)(INT_PTR)p;
    for (int i = 0; i < n; i++) {
        EnterCriticalSection(&g_cs);
        if (g_inside++ != 0)
            g_bad = 1;
        g_count++;
        if (i % 7 == 0) { /* recursion inside contention */
            EnterCriticalSection(&g_cs);
            g_count++;
            LeaveCriticalSection(&g_cs);
            g_count--;
        }
        g_inside--;
        LeaveCriticalSection(&g_cs);
    }
    return 0;
}

static void run_threads(LPTHREAD_START_ROUTINE fn, int nt, void *arg)
{
    HANDLE th[16];
    for (int i = 0; i < nt; i++)
        th[i] = CreateThread(NULL, 0, fn, arg, 0, NULL);
    WaitForMultipleObjects(nt, th, TRUE, INFINITE);
    for (int i = 0; i < nt; i++)
        CloseHandle(th[i]);
}

/* ---- revocation while the bias owner holds the section ---- */
static CRITICAL_SECTION r_cs;
static volatile LONG r_entered;
static DWORD WINAPI enter_and_flag(LPVOID p)
{
    (void)p;
    EnterCriticalSection(&r_cs);
    r_entered = 1;
    LeaveCriticalSection(&r_cs);
    return 0;
}

/* ---- TryEnter from another thread ---- */
static CRITICAL_SECTION t_cs;
static volatile LONG t_result = -1;
static volatile DWORD t_ms;
static DWORD WINAPI try_once(LPVOID p)
{
    (void)p;
    DWORD t0 = GetTickCount();
    BOOL r = TryEnterCriticalSection(&t_cs);
    t_ms = GetTickCount() - t0;
    if (r)
        LeaveCriticalSection(&t_cs);
    t_result = r;
    return 0;
}

/* ---- bias owner that exits ---- */
static CRITICAL_SECTION d_cs;
static DWORD WINAPI use_and_exit(LPVOID p)
{
    (void)p;
    for (int i = 0; i < 1000; i++) {
        EnterCriticalSection(&d_cs);
        LeaveCriticalSection(&d_cs);
    }
    return 0;
}

/* ---- revocation racing the owner: a fresh section per round ---- */
#define RACE_ROUNDS 300
static CRITICAL_SECTION race_cs[RACE_ROUNDS];
static volatile LONG race_inside[RACE_ROUNDS], race_bad;
static volatile LONG race_go[RACE_ROUNDS];
static DWORD WINAPI race_owner(LPVOID p)
{
    (void)p;
    for (int r = 0; r < RACE_ROUNDS; r++) {
        CRITICAL_SECTION *cs = &race_cs[r];
        for (int i = 0; i < 2000; i++) {
            if (i == 50)
                race_go[r] = 1; /* let the other thread in while this one is busy with the section */
            EnterCriticalSection(cs);
            if (race_inside[r]++ != 0)
                race_bad = 1;
            race_inside[r]--;
            LeaveCriticalSection(cs);
        }
    }
    return 0;
}
static DWORD WINAPI race_other(LPVOID p)
{
    (void)p;
    for (int r = 0; r < RACE_ROUNDS; r++) {
        while (!race_go[r])
            YieldProcessor();
        CRITICAL_SECTION *cs = &race_cs[r];
        for (int i = 0; i < 200; i++) {
            BOOL got = (i & 1) ? (EnterCriticalSection(cs), TRUE) : TryEnterCriticalSection(cs);
            if (!got)
                continue;
            if (race_inside[r]++ != 0)
                race_bad = 1;
            race_inside[r]--;
            LeaveCriticalSection(cs);
        }
    }
    return 0;
}

/* ---- condition variable on a biased section ---- */
static CRITICAL_SECTION cv_cs;
static CONDITION_VARIABLE cv = CONDITION_VARIABLE_INIT;
static int cv_queue, cv_consumed;
#define CV_ITEMS 20000
static DWORD WINAPI consumer(LPVOID p)
{
    (void)p;
    EnterCriticalSection(&cv_cs);
    while (cv_consumed < CV_ITEMS) {
        while (cv_queue == 0)
            SleepConditionVariableCS(&cv, &cv_cs, INFINITE);
        cv_queue--;
        cv_consumed++;
        WakeAllConditionVariable(&cv);
    }
    LeaveCriticalSection(&cv_cs);
    return 0;
}

/* ---- many sections ---- */
#define M_SECTIONS 64
#define M_THREADS 8
#define M_ITERS 50000
static CRITICAL_SECTION m_cs[M_SECTIONS];
static long m_count[M_SECTIONS];
static volatile LONG m_inside[M_SECTIONS], m_bad, m_ready, m_phase;
static DWORD WINAPI many_worker(LPVOID p)
{
    (void)p;
    LONG id = InterlockedIncrement(&m_ready) - 1;
    for (int i = id; i < M_SECTIONS; i += M_THREADS) { /* bias my share */
        EnterCriticalSection(&m_cs[i]);
        m_count[i]++;
        LeaveCriticalSection(&m_cs[i]);
    }
    while (m_ready < M_THREADS)
        YieldProcessor();
    unsigned s = (unsigned)id * 2654435761u + 1;
    for (int i = 0; i < M_ITERS; i++) {
        s = s * 1103515245u + 12345u;
        int k = (s >> 8) % M_SECTIONS;
        EnterCriticalSection(&m_cs[k]);
        if (m_inside[k]++ != 0)
            m_bad = 1;
        m_count[k]++;
        m_inside[k]--;
        LeaveCriticalSection(&m_cs[k]);
    }
    return 0;
}

/* ---- SuspendThread while the thread enters and leaves biased sections (a garbage collector's
 * pattern: stop a thread anywhere, then take locks it may have been about to take) ---- */
#define S_SECTIONS 4096
static CRITICAL_SECTION s_cs[S_SECTIONS];
static volatile LONG s_stop, s_pos;
static long s_count[S_SECTIONS];
static DWORD WINAPI suspend_target(LPVOID p)
{
    (void)p;
    while (!s_stop) {
        LONG k = s_pos;
        for (int i = 0; i < 64; i++) {
            EnterCriticalSection(&s_cs[k]);
            s_count[k]++;
            LeaveCriticalSection(&s_cs[k]);
        }
        s_pos = (k + 1) % S_SECTIONS; /* moves on to a fresh section: biased to this thread again */
    }
    return 0;
}

int main(void)
{
    DWORD me = GetCurrentThreadId();
    CRITICAL_SECTION cs;

    /* recursion and the fields programs look at */
    InitializeCriticalSection(&cs);
    check(cs.LockCount == -1 && cs.RecursionCount == 0 && cs.OwningThread == 0, "init fields");
    EnterCriticalSection(&cs);
    check((DWORD)(ULONG_PTR)cs.OwningThread == me && cs.RecursionCount == 1, "owner and recursion 1");
    EnterCriticalSection(&cs);
    check(TryEnterCriticalSection(&cs) && cs.RecursionCount == 3, "recursion 3 via TryEnter");
    LeaveCriticalSection(&cs);
    LeaveCriticalSection(&cs);
    check((DWORD)(ULONG_PTR)cs.OwningThread == me && cs.RecursionCount == 1, "still owned after two leaves");
    LeaveCriticalSection(&cs);
    check(cs.OwningThread == 0 && cs.RecursionCount == 0, "released");
    DeleteCriticalSection(&cs);

    /* spin count: kept and returned by SetCriticalSectionSpinCount */
    InitializeCriticalSectionAndSpinCount(&cs, 4000);
    check(SetCriticalSectionSpinCount(&cs, 100) == 4000, "spin count kept");
    EnterCriticalSection(&cs);
    LeaveCriticalSection(&cs);
    check(SetCriticalSectionSpinCount(&cs, 0) == 100, "spin count after use");
    DeleteCriticalSection(&cs);

    /* contention: the main thread biases g_cs first, then 4 threads revoke and hammer it */
    InitializeCriticalSection(&g_cs);
    for (int i = 0; i < 100000; i++) {
        EnterCriticalSection(&g_cs);
        g_count++;
        LeaveCriticalSection(&g_cs);
    }
    run_threads(hammer, 4, (void *)(INT_PTR)200000);
    check(!g_bad && g_count == 100000 + 4 * 200000, "mutual exclusion, 4 threads after a biased start");
    /* and the main thread goes on using it in normal mode */
    for (int i = 0; i < 1000; i++) {
        EnterCriticalSection(&g_cs);
        g_count++;
        LeaveCriticalSection(&g_cs);
    }
    check(g_count == 100000 + 4 * 200000 + 1000, "owner after revocation");

    /* revocation while the owner holds the section: the other thread must wait */
    InitializeCriticalSection(&r_cs);
    EnterCriticalSection(&r_cs);
    EnterCriticalSection(&r_cs);
    HANDLE th = CreateThread(NULL, 0, enter_and_flag, NULL, 0, NULL);
    Sleep(100);
    check(r_entered == 0, "other thread waits while the bias owner holds");
    LeaveCriticalSection(&r_cs);
    Sleep(50);
    check(r_entered == 0, "other thread waits through the owner's recursion");
    LeaveCriticalSection(&r_cs);
    check(WaitForSingleObject(th, 5000) == WAIT_OBJECT_0 && r_entered == 1, "other thread enters after the leave");
    CloseHandle(th);
    EnterCriticalSection(&r_cs);
    check((DWORD)(ULONG_PTR)r_cs.OwningThread == me, "owner enters again in normal mode");
    LeaveCriticalSection(&r_cs);

    /* TryEnter from another thread does not block on a held biased section */
    InitializeCriticalSection(&t_cs);
    EnterCriticalSection(&t_cs);
    th = CreateThread(NULL, 0, try_once, NULL, 0, NULL);
    check(WaitForSingleObject(th, 5000) == WAIT_OBJECT_0 && t_result == 0 && t_ms < 1000, "TryEnter fails at once while held");
    CloseHandle(th);
    LeaveCriticalSection(&t_cs);
    t_result = -1;
    th = CreateThread(NULL, 0, try_once, NULL, 0, NULL);
    check(WaitForSingleObject(th, 5000) == WAIT_OBJECT_0 && t_result == 1, "TryEnter succeeds once released");
    CloseHandle(th);
    EnterCriticalSection(&t_cs);
    check(t_cs.RecursionCount == 1, "owner enters after the TryEnter revocation");
    LeaveCriticalSection(&t_cs);

    /* the bias owner exited */
    InitializeCriticalSection(&d_cs);
    th = CreateThread(NULL, 0, use_and_exit, NULL, 0, NULL);
    WaitForSingleObject(th, INFINITE);
    CloseHandle(th);
    EnterCriticalSection(&d_cs);
    check((DWORD)(ULONG_PTR)d_cs.OwningThread == me, "enter after the bias owner exited");
    LeaveCriticalSection(&d_cs);

    /* revocation racing the owner's enter/leave, fresh sections */
    for (int r = 0; r < RACE_ROUNDS; r++)
        InitializeCriticalSection(&race_cs[r]);
    HANDLE ra = CreateThread(NULL, 0, race_owner, NULL, 0, NULL);
    HANDLE rb = CreateThread(NULL, 0, race_other, NULL, 0, NULL);
    check(WaitForSingleObject(ra, 60000) == WAIT_OBJECT_0 && WaitForSingleObject(rb, 60000) == WAIT_OBJECT_0,
          "revocation race finishes");
    check(!race_bad, "revocation race keeps mutual exclusion");
    CloseHandle(ra);
    CloseHandle(rb);

    /* condition variable: the producer (main) biased cv_cs before the consumer started */
    InitializeCriticalSection(&cv_cs);
    EnterCriticalSection(&cv_cs);
    LeaveCriticalSection(&cv_cs);
    th = CreateThread(NULL, 0, consumer, NULL, 0, NULL);
    for (int i = 0; i < CV_ITEMS; i++) {
        EnterCriticalSection(&cv_cs);
        while (cv_queue >= 4)
            SleepConditionVariableCS(&cv, &cv_cs, INFINITE);
        cv_queue++;
        WakeAllConditionVariable(&cv);
        LeaveCriticalSection(&cv_cs);
    }
    check(WaitForSingleObject(th, 30000) == WAIT_OBJECT_0 && cv_consumed == CV_ITEMS, "SleepConditionVariableCS");
    CloseHandle(th);

    /* many sections, each biased to a different thread first, then all shared (concurrent revocations) */
    for (int i = 0; i < M_SECTIONS; i++)
        InitializeCriticalSection(&m_cs[i]);
    m_phase = 0;
    run_threads(many_worker, M_THREADS, NULL);
    long total = 0;
    for (int i = 0; i < M_SECTIONS; i++)
        total += m_count[i];
    check(!m_bad && total == (long)M_THREADS * (M_SECTIONS / M_THREADS + M_ITERS), "many sections, concurrent revocations");

    /* suspend/resume a thread busy with biased sections; while it is stopped, enter the section it
     * was on unless it holds it (it is stopped outside the enter window, as on Windows) */
    for (int i = 0; i < S_SECTIONS; i++)
        InitializeCriticalSection(&s_cs[i]);
    th = CreateThread(NULL, 0, suspend_target, NULL, 0, NULL);
    int s_entered = 0, s_ok = 1;
    for (int i = 0; i < 3000 && s_ok; i++) {
        Sleep(0);
        if (SuspendThread(th) == (DWORD)-1) {
            s_ok = 0;
            break;
        }
        LONG k = s_pos;
        if (TryEnterCriticalSection(&s_cs[k])) {
            s_count[k]++;
            LeaveCriticalSection(&s_cs[k]);
            s_entered++;
        }
        ResumeThread(th);
    }
    s_stop = 1;
    check(s_ok && WaitForSingleObject(th, 10000) == WAIT_OBJECT_0, "suspend/resume during biased enter and leave");
    check(s_entered > 0, "sections entered while the bias owner was suspended");
    CloseHandle(th);

    printf(failures ? "cs_probe: FAILED (%d)\n" : "cs_probe: ok\n", failures);
    return failures ? 1 : 0;
}
