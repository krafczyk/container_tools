# Private startup evidence

The flight recorder is best-effort, process-local structured evidence. It does
not change backend ordering, retry/fallback policy, exit status, supervision,
or recovery authority. Runtime state, projection caches, and manifests remain
independent of it. Nothing reads these events to decide what to run or signal.

## Storage and controls

- An attempt uses
  `$XDG_DATA_HOME/container_tools/startup_logs/<generation>/events.jsonl`.
  When `XDG_DATA_HOME` is **unset or empty**, `$HOME/.local/share` is used.
  Empty, relative, malformed, or unavailable destinations disable
  recording when no valid data-home/HOME selection is available, without an
  alternative destination. Existing diagnostic directories are used as-is:
  reported ownership and permission bits are not admission criteria, symlinked
  data/diagnostic directories work normally, and permissions are not repaired.
  Missing parent directories are requested with mode `0700`.
- `CT_STARTUP_LOG=0` opts out entirely. Other values retain the default.
  `CT_STARTUP_LOG_DETAILS=1` opts into exact path breadcrumbs; other values
  retain redaction. These switches are read once when a generation begins.
- Foreground `exec`/`shell`, persistent `instance exec`/`identity`, and nested
  `host exec`/`doctor` begin generations. Compatibility launchers use the same
  entry boundaries. Failed preparation is included before a profile digest exists.
  Global help/version, bare subcommand `--help`/`--version` requests, inspection,
  mount argument/discovery commands, cache maintenance, and nonempty `CT_DRY_RUN`
  never start or prune diagnostics. Existing command syntax/status is unchanged.
- Generation directories request `0700`, and `events.jsonl` requests `0600`.
  Exclusive creation prevents collisions from mixing streams. All diagnostic
  event descriptors stay above standard streams and are close-on-exec; closed
  stdin/stdout/stderr remain closed. Forked children cannot emit to the parent's
  stream; they must explicitly begin a different generation.
  Advisory locking protects retention only: when locking is unavailable,
  recording continues and that generation is not eligible for automatic pruning.
- Each generation is capped at **256 KiB**, reserving room for one explicit
  `startup/truncated` event with reason `size-limit`; subsequent events stop.
  Paths are limited to 4096 source bytes and marked `path_truncated` if longer.
- Opportunistic pruning retains the newest **16** recognized generations by
  timestamp/name, plus older active writers or generations containing unknown
  files. Writers hold advisory file locks until exit/exec/normal close, so active
  concurrent writers are skipped. Pruning is serialized without waiting for
  another pruner. It only unlinks a recognized `events.jsonl` and then its empty
  generation directory; it never recursively deletes. Unrelated names, symlinks,
  unrecognized file headers, and extra directory contents are preserved.
  A pass examines at most 4096 directory entries and 256 recognized names; it
  prunes only older names within that bounded batch, always preserving at least
  the newest 16 globally. Later starts can finish a large backlog. Thus externally populated trees,
  many active writers, unknown contents, or failed cleanup can exceed retention.
  A private `.prune.lock` at the startup-log root is retained.

## Schema 1

Each successfully written record is one JSON object on one line:

| Field | Meaning |
| --- | --- |
| `schema` | Numeric version, currently `1` |
| `generation` | Unique attempt directory name; not an instance/profile identity |
| `retention_locked` | Whether an advisory writer lock protects this generation; false disables automatic pruning of it, not logging |
| `hostname`, `pid`, `build` | Origin host, owning process, compiled source build identity |
| `sequence` | Increasing generation-local record order, starting at 1 |
| `wall_seconds`, `wall_nanoseconds` | Realtime timestamp components |
| `elapsed_ns` | Elapsed monotonic time since generation initialization |
| `operation` | Fixed startup operation code |
| `stage`, `event`, `reason` | Fixed non-sensitive codes, never raw external messages |
| `result`, `errno` | Numeric outcome/status and relevant filesystem errno, or zero |
| `path` | Optional, detail-opt-in-only filesystem path |
| `path_truncated` | Present and true when a detail path exceeded its byte limit |

Quotes, backslashes, and control bytes are escaped. Non-ASCII path bytes use
`\u00XX` **byte** escapes, not UTF-8 interpretation; reconstruct path bytes by
mapping each decoded codepoint 0–255 back to its byte. No raw path bytes can
introduce another line or invalid JSON. Hostnames are escaped the same way.
There are no payload argv, environment values, credentials, probe nonces, raw
mount tables, backend output, or private transcripts, even in detail mode.
Paths themselves may be sensitive; only opt in when that disclosure is intended.

Events cover mount-config reads/validation, projection cache lock/decision/
publication, direct/fallback discovery, excluded-source skips, and breadcrumbs
before and after projection scanning and cached-source realpath/stat/opendir
work. Persistent events cover preparation, liveness, locks, pending recovery,
start, and dispatch. Nested events cover backend lookup, layout assembly and
specific unsupported-layout reasons, planner rejection (`not-launched`), executed
probe status, timeout/interruption, infrastructure/cleanup uncertainty, and
fallback. Numeric statuses preserve the existing runtime/supervisor meanings.

`dispatch/about-to-exec` means only that the launcher is about to replace itself,
**not** that the payload started or succeeded. A normal command return records
`startup/end` and its status. Successful exec closes the recorder, so there is no
payload-success/end event. Handled probe interruptions emit a breadcrumb before
the existing signal re-raise. Uncatchable termination or a blocked filesystem may
leave only the last begin breadcrumb; no extra signal handlers are installed.

## Residual limits

Recording errors never affect command stdout or launch status and never cause
fallback to a different data directory. They attempt at most one fixed stderr
warning per generation, then continue without further recording. Warning failures,
including a closed stderr pipe or file-size-limited stderr file, do not fail the
launch. Recorder writes consume only their own newly generated `SIGPIPE` or
`SIGXFSZ`; inherited resource limits, signal masks/dispositions, and already
pending signals remain unchanged. Application-generated signals are not
globally suppressed.

All recorder work, including initialization, warnings, pruning, and close, is
excluded from an active compound layout storage deadline. The remaining layout
budget resumes unchanged afterward; an already expired deadline remains expired.
If the timer cannot safely be suspended, that diagnostic call is skipped rather
than performing unguarded I/O. This does not remove or reset the layout deadline.
Writes are synchronous, without a daemon, logger
worker, or fsync-per-event durability promise. Kernel I/O on a stalled shared
filesystem cannot be guaranteed nonblocking or hard-latency-bounded. Use
`CT_STARTUP_LOG=0` to avoid diagnostic filesystem I/O. Abrupt process death,
disk-full, or partial I/O can leave an incomplete final record; readers should
ignore an incomplete trailing line. Absence of an event is not proof of success
or failure. Backend stdout/stderr is still **not retained**.

Source API calls only emit when their caller has explicitly begun a recorder;
ordinary unit tests remain inert. CTest defaults recording off for existing
fixtures; recorder-specific tests explicitly use isolated data directories.
