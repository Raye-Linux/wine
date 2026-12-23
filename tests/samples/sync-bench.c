/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* How many waits a second Windows programs get, for NTSync on against off.
 * Each line: test, operations a second. Run by start-bench.py. */
#include <windows.h>
#include <stdio.h>

#define SECONDS 2.0
static HANDLE ping, pong, mutex, sem, many[8];
static volatile LONG stop, count;

static double now(void)
{
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    return (double)t.QuadPart / f.QuadPart;
}

static DWORD WINAPI answer(void *arg)
{
    while (WaitForSingleObject(ping, INFINITE) == WAIT_OBJECT_0 && !stop) SetEvent(pong);
    return 0;
}

static DWORD WINAPI lock_loop(void *arg)
{
    while (!stop)
    {
        WaitForSingleObject(mutex, INFINITE);
        count++;                      /* only ever changed with the mutex held */
        ReleaseMutex(mutex);
    }
    return 0;
}

static DWORD WINAPI any_loop(void *arg)
{
    while (!stop)
    {
        DWORD r = WaitForMultipleObjects(8, many, FALSE, 100);
        if (r < 8) { InterlockedIncrement(&count); SetEvent(many[(r + 1) % 8]); }
    }
    return 0;
}

static void run(const char *name, LPTHREAD_START_ROUTINE fn, int threads)
{
    HANDLE t[8];
    double start;
    int i;
    stop = count = 0;
    start = now();
    for (i = 0; i < threads; i++) t[i] = CreateThread(NULL, 0, fn, NULL, 0, NULL);
    Sleep((DWORD)(SECONDS * 1000));
    stop = 1;
    WaitForMultipleObjects(threads, t, TRUE, INFINITE);
    printf("%s %.0f\n", name, count / (now() - start));
    for (i = 0; i < threads; i++) CloseHandle(t[i]);
}

int main(void)
{
    HANDLE t;
    double start;
    LONG n = 0;
    int i;

    ping = CreateEventA(NULL, FALSE, FALSE, NULL);
    pong = CreateEventA(NULL, FALSE, FALSE, NULL);
    mutex = CreateMutexA(NULL, FALSE, NULL);
    sem = CreateSemaphoreA(NULL, 0, 1, NULL);
    for (i = 0; i < 8; i++) many[i] = CreateEventA(NULL, FALSE, i < 2, NULL);

    start = now();
    while (now() - start < SECONDS)
        for (i = 0; i < 100; i++, n++) { ReleaseSemaphore(sem, 1, NULL); WaitForSingleObject(sem, INFINITE); }
    printf("alone %.0f\n", n / (now() - start));

    t = CreateThread(NULL, 0, answer, NULL, 0, NULL);
    n = 0;
    start = now();
    while (now() - start < SECONDS)
        for (i = 0; i < 100; i++, n++) { SetEvent(ping); WaitForSingleObject(pong, INFINITE); }
    printf("pingpong %.0f\n", n / (now() - start));
    stop = 1;
    SetEvent(ping);
    WaitForSingleObject(t, INFINITE);

    run("mutex4", lock_loop, 4);
    run("any4", any_loop, 4);
    return 0;
}
