# singleDPI 0.2.3-experimental diagnostics

## Separate ordinary and debug builds

Only DEBUG=1 writes diagnostic logs. The ordinary DEBUG=0 build neither creates
nor reads diagnostic files, and has no helper panic logging/handlers. `/diagnostics`
still reports build identity and `debug_log_enabled=false`; file entries report
`enabled=false`, and valid log-tail requests return ENOTSUP.

The debug build writes `/data/singleDPI/install-helper.log` **on the PS5**. This is
not a NAS/Docker path. Each event includes UTC time, monotonic milliseconds,
PID and, for helper installs, a request ID shared across the parent and helper.
Records are written immediately to the kernel cache. Normal records request
fsync at most once per five seconds per process; failure and installation
submission result boundaries request fsync immediately. A sudden power loss may
lose recent cached progress. The file rotates at 1 MiB; the previous file
is `install-helper.log.1`. A separate lock serializes writes across processes.

The common log covers:

- Build version, Git/build identity, compilation time, firmware and backend.
- Capability probing, actual AuthIDs and native AppInst initialization result.
- Install source (TCP v1 / HTTP v2), peer address, backend and metadata presence.
- Validation rejection, busy state, loader connection, helper startup and IPC.
- Native submission boundaries, elapsed time, Content ID, decimal/hex errors
  and known names (including `0x80B2116F`, INVALID_SLOT).
- Native status, downloaded/total/initial bytes, Promote/copy progress and errors.
- Helper retirement, exit status, forced termination and parent disconnection.

Status is sampled on changes or every 30 seconds to avoid logging every poll.
Direct-backend status is logged only when the client queries it. Helper status
comes from its existing background monitor. No additional HTTP probe, native
installation retry or status call is introduced for diagnostics.

A successful submission is not evidence of completed installation. Native
errors are preserved. Logging cannot identify an internal Sony/kstuff failure
from its error code alone; server access logs and console logs may still be
needed. Full URL paths, queries, passwords and tokens are omitted. A URL summary
includes scheme, host, length and a fingerprint for comparing requests. Host,
peer address, Content ID and build information remain visible in these logs.

## Retrieve diagnostics without a filesystem browser

```sh
curl http://PS5_IP:12800/diagnostics
curl 'http://PS5_IP:12800/logs?log=install&max_bytes=8192'
curl 'http://PS5_IP:12800/logs?log=helper_panic&max_bytes=8192'
```

Responses are JSON. `diagnostics` reports the running build, whether startup
debug logging is compiled in, file existence/size/stat errors and the common
logger's last write error. `/logs` returns a bounded tail in its `tail` field.
Valid names: `install`, `install_previous`, `startup`, `startup_previous`,
`helper_panic`. `max_bytes` is 1..8192. Arbitrary filesystem paths are rejected.
The corresponding TCP 9090 requests are:

```json
{"action":"diagnostics"}
{"action":"log_tail","log":"install","max_bytes":"8192"}
```

These diagnostic routes use the same network access model as the existing API.

## Additional DEBUG=1 startup log

DEBUG=1 also writes `/data/singleDPI/singleDPI-debug.log`, including early
startup stages, 9090/12800 socket results and process-fatal signal records.
Its first line is the build version. A session separator marks each restart.
At a version change or at the 1 MiB write limit, the old file is
preserved as `singleDPI-debug.log.previous`. Startup timestamps use local time;
the common installation log uses UTC.

```text
2026-10-03 12:34:56.789 PANIC signal=11 code=1 errno=0 address=0x... context=0x... stage=before_appinst
```

The DEBUG=1 helper has a separate async-signal-safe panic breadcrumb at
`/data/singleDPI/install-helper-panic.log`. It includes PID, signal, phase and
fault address. On startup it rotates at 64 KiB into `install-helper-panic.log.1`.
Phase: 1 IPC, 2 AuthID, 3 network services, 4 AppInst initialization,
5 native install, 6 native status, 7 termination. A breadcrumb is not a stack
trace and cannot catch an uncatchable kill or a whole-console crash.

If all logs are absent, execution may have failed before `main()` (loader or
relocation), or `/data/singleDPI` could not be created/written. Absence alone
cannot distinguish these cases. If HTTP responds, first check `/diagnostics`;
otherwise obtain the payload loader result and system/kernel logs.

If capability/AuthID/AppInst startup checks fail, the payload now logs
`startup_aborted` and exits, rather than keeping an unready diagnostic listener.
Its file logs remain available through the PS5 filesystem. Load prerequisites
before retrying. API listeners are exclusive; repeated loading cannot share
9090/12800 between processes. `ping` includes the PID and build identity.

For a report, include diagnostics JSON, install log, relevant startup/panic
log, exact ELF SHA-256, firmware, kstuff-lite version, complete API response
and whether the same PKG works with the PC Sender. For direct/helper comparison,
reboot and reload prerequisites before each trial. Review logs before sharing.

## Build commands

```powershell
./build_by_wsl2_ubuntu.ps1
./build_by_wsl2_ubuntu.ps1 -DebugLog
```

The first command produces the ordinary ELF; the second produces a separate
-debug-log.elf. Both clean first. For manual make builds, run make clean when
changing DEBUG=0/1 to avoid reusing a helper built with the other setting.

## Early entry marker

The startup log records entered_main before_common_diagnostics before the common
logger runs. A direct stdout marker [singleDPI] entered main is emitted first
for loader capture. Panic handlers are installed before common diagnostics.
These locate startup failures; they do not prove firmware compatibility.
