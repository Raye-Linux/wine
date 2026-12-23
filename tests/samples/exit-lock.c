/* exit-lock.exe [shared]: ends while a thread of its own holds a lock that is
 * asked for during the exit. Windows ends the process with code 7 or a code of
 * its own; a layer that waits for the dead thread never comes back. */
#include <windows.h>

static SRWLOCK lock = SRWLOCK_INIT;

static void WINAPI at_exit(void *shared)
{
    if (shared == (void *)1) AcquireSRWLockShared(&lock);
    else AcquireSRWLockExclusive(&lock);
}

static DWORD WINAPI holder(void *ready)
{
    AcquireSRWLockExclusive(&lock);
    SetEvent(ready);
    Sleep(INFINITE);
    return 0;
}

int main(int argc, char **argv)
{
    HANDLE ready = CreateEventW(NULL, FALSE, FALSE, NULL);

    (void)argv;
    FlsSetValue(FlsAlloc(at_exit), (void *)(ULONG_PTR)(argc > 1 ? 1 : 2));
    CloseHandle(CreateThread(NULL, 0, holder, ready, 0, NULL));
    WaitForSingleObject(ready, INFINITE);
    ExitProcess(7);
}
