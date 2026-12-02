# Windows WCH scan ownership regression

This optional native Windows test uses the real driver and session with a
private, deterministic replacement SDK. No vendor binary is needed. Run it
without an analyzer attached to the Windows test machine. It is not part of
the default test suite and does not qualify electrical acquisition.

The contract is that Scan must not issue SDK calls on a connection owned by
an existing device in the same driver context, whether idle/open or with a live worker. After closing
that connection, scanning must work again. The fixture records calls on the
owned index and holds the worker in a read using Win32 events. It does not
simulate corruption to obtain a failure.

In an MSYS2 UCRT64 shell, with a built/installed libsigrok prefix that enables
the `fnirsi-dla32` driver:

```sh
prefix=/absolute/path/to/libsigrok-prefix
scratch=$(mktemp -d)
export PKG_CONFIG_PATH="$prefix/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
cc -shared -O2 -Wall -Wextra -Werror \
  tests/fnirsi-dla32-wch-scan/fake-sdk.c -o "$scratch/fake-sdk.dll"
cc -O2 -Wall -Wextra -Werror tests/fnirsi-dla32-wch-scan/scan-probe.c \
  $(pkg-config --cflags --libs libsigrok) -o "$scratch/scan-probe.exe"
for mode in control idle-scan live-scan; do
  PATH="$prefix/bin:$PATH" \
    FNIRSI_WCH_DLL="$(cygpath -aw "$scratch/fake-sdk.dll")" \
    DLA_EXPECTED_LIBSIGROK_DLL="$(cygpath -aw "$prefix/bin/libsigrok-4.dll")" \
    "$scratch/scan-probe.exe" "$mode" || exit 1
done
```

Each process checks the actual core DLL path, native worker identity,
HEADER/END, all 32,000 delivered zero bytes, completion status, session
destruction/close and a fresh scan after closing. All three must exit zero.
`idle-scan` and `live-scan` must return no additional device and make zero
SDK calls during the ownership check. On the original driver they return a
duplicate and make eight SDK calls on the owned index; both exit one, while
the control passes.

These observations establish the unwanted SDK calls. They do not establish
physical data corruption, the cause of first-data timeouts, a universal SDK
deadline or arbitrary-channel continuity.
It does not cover separate libsigrok contexts or other processes sharing
the vendor SDK.

## Retained instances of the same index

Two scans made before opening either result can return distinct instances
of the same WCH index. Opening the second must be refused before any SDK
call while the first is open, including while its native worker runs.
After the first connection is closed, the retained instance must open and
close normally. This remains a same-driver-context contract.

Build and run the additional regression in the same UCRT64 shell and scratch
directory used above:

```sh
cc -O2 -Wall -Wextra -Werror tests/fnirsi-dla32-wch-scan/open-probe.c \
  $(pkg-config --cflags --libs libsigrok) -o "$scratch/open-probe.exe"
for mode in control idle-open live-open; do
  PATH="$prefix/bin:$PATH" \
    FNIRSI_WCH_DLL="$(cygpath -aw "$scratch/fake-sdk.dll")" \
    DLA_EXPECTED_LIBSIGROK_DLL="$(cygpath -aw "$prefix/bin/libsigrok-4.dll")" \
    "$scratch/open-probe.exe" "$mode" || exit 1
done
```

This probe holds two closed results from initial scans. It gates the real
worker with the same fixture, requires zero SDK calls from the refused
second open, and checks normal reuse after closing the first connection.
Before the Open guard, the idle/live cases make seven SDK calls and succeed
in reopening the owned index; each probe exits one. This demonstrates the
unwanted SDK calls, without simulating data corruption.
