/* Deterministic SDK fixture. Every operation below stays in this process. */
#include "fixture.h"
#include <string.h>
static HANDLE entered, released;
static LONG armed, retired, gated, scan_window;
static struct ownership_stats stats;

__declspec(dllexport) BOOL WINAPI DLA_TestPrepare(void)
{
    entered = CreateEventW(NULL, TRUE, FALSE, NULL);
    released = CreateEventW(NULL, TRUE, FALSE, NULL);
    return entered && released;
}
__declspec(dllexport) DWORD WINAPI DLA_TestWaitRead(DWORD ms)
{
    return WaitForSingleObject(entered, ms);
}
__declspec(dllexport) BOOL WINAPI DLA_TestRelease(void)
{
    return SetEvent(released);
}
__declspec(dllexport) void WINAPI DLA_TestScanWindow(BOOL active)
{
    InterlockedExchange(&scan_window, active);
}
__declspec(dllexport) void WINAPI DLA_TestStats(struct ownership_stats *out)
{
    *out = stats;
}
static void observed(ULONG index, LONG *counter)
{
    if (!index && InterlockedCompareExchange(&scan_window, 0, 0))
        InterlockedIncrement(counter);
}
__declspec(dllexport) HANDLE WINAPI CH375OpenDevice(ULONG index)
{
    observed(index, &stats.open);
    return index ? INVALID_HANDLE_VALUE : (HANDLE)(ULONG_PTR)0x1234;
}
__declspec(dllexport) void WINAPI CH375CloseDevice(ULONG index)
{
    observed(index, &stats.close);
}
__declspec(dllexport) ULONG WINAPI CH375GetUsbID(ULONG index)
{
    observed(index, &stats.id);
    return 0x55371a86;
}
__declspec(dllexport) BOOL WINAPI CH375SetTimeout(ULONG index, ULONG a, ULONG b)
{
    (void)a; (void)b;
    observed(index, &stats.timeout);
    return TRUE;
}
__declspec(dllexport) BOOL WINAPI CH375SetTimeoutEx(ULONG index,
        ULONG a, ULONG b, ULONG c, ULONG d)
{
    (void)a; (void)b; (void)c; (void)d;
    observed(index, &stats.timeout);
    return TRUE;
}
__declspec(dllexport) BOOL WINAPI CH375WriteData(ULONG index, PVOID data, PULONG size)
{
    const unsigned char *p = data;
    observed(index, &stats.write);
    if (*size >= 10 && p[8] == 0x0a && p[9] == 0x12)
        InterlockedExchange(&armed, 1);
    if (*size >= 10 && p[8] == 0x0a && p[9] == 0x15 && armed)
        InterlockedExchange(&retired, 1);
    return TRUE;
}
__declspec(dllexport) BOOL WINAPI CH375ReadEndP(ULONG index,
        ULONG pipe, PVOID data, PULONG size)
{
    unsigned char *p = data;
    observed(index, pipe == 2 ? &stats.model_read : &stats.sample_read);
    if (pipe == 2) {
        if (*size < 19)
            return FALSE;
        memset(p, 0, 19);
        p[0] = 0x0a; p[1] = 2; p[2] = 0x0d;
        memcpy(p + 13, "DL32", 4); p[18] = 0x0b;
        *size = 19;
        return TRUE;
    }
    if (!armed || retired) {
        *size = 0;
        return TRUE;
    }
    if (!InterlockedCompareExchange(&gated, 1, 0)) {
        stats.read_thread = GetCurrentThreadId();
        SetEvent(entered);
        if (WaitForSingleObject(released, 5000) != WAIT_OBJECT_0) {
            *size = 0;
            SetLastError(ERROR_SEM_TIMEOUT);
            return FALSE;
        }
    }
    memset(p, 0, *size);
    return TRUE;
}
