# Experimental AppInst helper backend (0.2.3-experimental)

This build follows the fresh-process workaround from PS5 PKG Manager issue #11.
It is not a confirmed fix for singleDPI issue #2 on firmware 13.60. Compilation
and host simulations cannot verify Sony services or firmware compatibility.

## Firmware policy and low-firmware impact

`install_backend=auto` (the default) selects `direct` below 9.60 and for unknown
firmware, and `helper` on 9.60 and newer. This is a rollout policy based on
reported failures, not a proven firmware boundary. The 5.50 default still calls
AppInst in the original daemon. No helper, IPC listener, or elfldr connection
starts until a helper install is requested.

Adding embedded code changes the ELF itself, so a 5.50 hardware regression
test is still required. The existing APIs and metadata fields are preserved.

Both TCP 9090 JSON and HTTP 12800 JSON/form requests accept:

- `install_backend`: `auto`, `direct`, or `helper`.
- All existing fields: `url`, `content_name` / `title`, `content_id`, `icon_url`,
  `playgo_scenario_id`, and `ex_uri`.

Example TCP JSON:

```json
{"action":"install","url":"http://NAS:5000/package.pkg","install_backend":"helper"}
```

Use `direct` with the same package and URL for an A/B comparison. Reboot and
reload the same prerequisites before each trial; do not submit both while a
previous task is still active. The installed Content ID is queried with the
existing `status` operation (or HTTP `/status?content_id=...`).

`ping` reports the automatic `install_backend`, `helper_experimental`,
`helper_loader_port`, and `helper_busy`. `ping` also includes the PID to identify the serving instance. An unready
startup logs its reason and exits; it does not retain an API listener. Loading
another instance cannot share API ports with an existing listener.
Ready still describes the daemon's
capability/AuthID/AppInst checks; it does not verify the helper loader or a full
installation. An explicit request override can differ from the ping default.

## Helper lifecycle and dependencies

The separately compiled helper is embedded in the service ELF; deploy only
the service ELF. Each install gets a newly loaded helper. The helper prepares
the Debug AuthID, initializes NetCtl/UserService/Net/AppInst, submits once, and
retains the complete metadata and PlayGo storage until its session ends.

The PS5 must have an **elfldr listening on 127.0.0.1:9021**. Loading the main
ELF using Payload Manager does not by itself establish this requirement.
The daemon binds loopback IPC on 18843 during launch. These ports do not replace
the installation interfaces on 9090/12800 and are unrelated to PKG Manager's
8844 upload API.

A background monitor polls the helper even when the client disconnects. A
partial `playable` PlayGo status does not end the session. Completion requires
all reported bytes and a completed status, or playable with Promote at 100%.
Errors/disconnects and five consecutive `none` polls retire the session. Failed
launches/submissions also close the session. Cleanup sends Terminate, waits for
exit, and kills an unresponsive helper. Subsequent installs get a fresh process.

Only one helper install can be active; a new request returns -2005 until cleanup
finishes. Status snapshots for up to 32 Content IDs survive helper exit.
There is no automatic direct fallback or automatic resubmission: a loader
failure must not be confused with a failed native installation.

### Limits requiring hardware verification

- A successful `res=0` means submission accepted, not installation complete.
- Base/update packages can share a Content ID. Native status may describe the
  already installed base; unlike PKG Manager, singleDPI does not own/count the
  HTTP stream. Verify updates and reinstalls on hardware before release; byte
  and Promote checks alone cannot prove the snapshot belongs to a new task.
- If the service reports full bytes but never emits the above terminal state,
  the helper stays active. Do not force another install until the task is known
  to have ended; restart the service/console for recovery.
- Child processes inherit loader-specific launch conditions. AuthID is checked
  in the helper, but only a console can verify all required capabilities.

## Errors and logs

Native AppInst errors, including 0x80B2116F, are returned unchanged. Local errors:

| Code | Meaning |
| --- | --- |
| -2001 | Helper/elfldr unavailable or helper monitor could not start |
| -2002 | Helper disconnected, invalid reply, or task disappeared |
| -2004 | IPC/initialization/submission timed out |
| -2005 | A helper installation is still active |
| -2006 | Invalid backend or metadata exceeds the fixed IPC field limits |

Only DEBUG=1 appends installation and helper lifecycle diagnostics to
`/data/singleDPI/install-helper.log` **on the PS5**, not on the NAS. Logs do not
include full PKG URL paths, queries or credentials. Build identity, request IDs,
native error/status fields and helper exit details help locate the failing stage. The ordinary build has no diagnostic file I/O. The DEBUG=1 build also writes the startup
log `/data/singleDPI/singleDPI-debug.log`. See [DEBUG_LOG.md](DEBUG_LOG.md) for
the `/diagnostics` and `/logs` APIs, rotation and helper panic records.

## Validation and origin

Host tests exercise fresh process state, metadata lifetime, concurrent request
rejection, native install errors, partial PlayGo, child death, IPC deadlines,
firmware selection, and backend forwarding through v1 and v2. They substitute
native services and an ELF loader and cannot verify PS5 compatibility.

Run on Linux / WSL with `bash tests/run_host_tests.sh`. The tests reserve
loopback ports 9021 and 18843 inside that Linux environment. Build the PS5 ELF
with the existing WSL build script, or `make PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk`.
For DEBUG=1, first run `make clean` so that the startup logger is recompiled.

Reference: https://github.com/itsPLK/ps5-pkg-manager/commit/078cdabf0650dd8ff69e5aab16cc39144a35cc17
Attribution is in NOTICE. No kernel offsets or kstuff patches were copied.
