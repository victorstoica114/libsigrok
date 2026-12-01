/* Private software fixture ABI; no USB or device operations. */
#ifndef OWNERSHIP_FIXTURE_H
#define OWNERSHIP_FIXTURE_H
#include <windows.h>
struct ownership_stats {
    LONG open, close, id, timeout, write, model_read, sample_read;
    DWORD read_thread;
};
#endif
