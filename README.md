# Container Tools

`ct_exec.sh` and `ct_shell.sh` preserve the foreground command names used by
existing callers across Docker, Podman, SingularityCE, and Apptainer.

## C11 Runtime Bootstrap

The C11 runtime installs one static `container-tools` executable and five generated
compatibility-script trampolines under a caller-selected prefix. The installed compatibility commands delegate directly
to the native `exec`, `shell`, `instance exec`, `mount detect`, and `mount args`
operations; they have no Bash fallback. Each script invokes only its sibling
`container-tools`, so copying or symlinking it outside the package `bin/`
directory fails explicitly rather than selecting `PATH`. There is no sourceable
Bash library in the package or repository product surface. Selected-root `host exec` validates strict profiles,
the exact configured mount-plan, command, cwd, environment, and entry point,
then dispatches exactly once through Bubblewrap, PRoot, or explicitly weak
rewrite execution without launching an outer container runtime.

The closed native command hierarchy is `exec`, `shell`, `instance exec`,
`instance identity`, `instance inspect`, `instance profile inspect`, `mount detect`, `mount args`, `mount plan inspect`, `mount
plan compare`, `mount plan clear`, `mount plan location`, `host exec`, `host
doctor`, and `host projection clear`. `--help`, `--version`, and
`--version --json` are global. Version
output is compiled into the executable and reports the product version, source
commit, architecture, and supported mount-plan grammar. Compatibility scripts
authenticate their compiled sibling executable before dispatch; direct commands
do not inspect the prefix or unrelated aliases.

User-correctable failures use `container-tools: OPERATION: CATEGORY: ACTION` on
stderr. Diagnostics contain no caller-supplied paths, endpoints, credentials,
or private state. Machine stdout is unchanged: syntax failures exit 64,
pre-dispatch launcher failures exit 125, and an attempted backend or payload
keeps its status.

`container-tools host exec [--config PATH] [--profile NAME]
[--backend bubblewrap|proot|rewrite] [--allow-degraded=rewrite] [--verbose] -- COMMAND`
uses Bubblewrap, then PRoot, then rewrite. Forced backends never fall back.
Unknown, empty, missing, or duplicate backend selectors fail with usage status
before configuration, manifest, payload allocation, or backend access (an
attempt's private startup recorder may already be active). `--verbose`
writes a bounded backend-selection diagnostic to stderr before dispatch.
Rewrite is automatic only for `semantics = "rewrite"`; a full-root profile must
opt in with `--allow-degraded=rewrite`. It warns and intentionally does not
promise selected-root semantics for descendants. Its warning names the requested
semantics, Bubblewrap and PRoot selection outcomes, the entry-point-only rewrite,
and the resulting descendant limitations. `container-tools host doctor
[--config PATH] [--profile NAME] [--verbose] --json` emits one closed
`container-tools.host-doctor/v1` object. A valid diagnosis exits zero even when
no backend is usable; unusable manifests are reported without backend probing.
Invalid configuration or incomplete report construction exits 125 without
partial JSON. Doctor `--verbose` writes its bounded backend-order selection
diagnostic to stderr; JSON stdout remains machine-only.
The default host profile preserves an unmatched absolute caller cwd and lets
selected-root planning or backend setup report an unavailable path. Explicit
profiles may select `cwd_unmapped = "same-path"` or map unmatched cwd values to
`/` with `cwd_unmapped = "root"`.

Nested backend lookup uses the caller PATH and freezes the selected Bubblewrap
or PRoot executable to an absolute caller-namespace path before probing or
launching. Profile environment operations still apply to the payload, but
cannot hide or substitute the selected backend. Automatic fallback requires a
fully cleaned probe failure or timeout; supervisor setup or cleanup uncertainty
returns 125, and doctor emits no JSON.

Bubblewrap uses its supported default non-CLOEXEC descriptor inheritance rather
than an unsupported descriptor-count option. Its semantic probe verifies the
planned cwd, one parent-admitted projection identity, and a descendant
trampoline exec before it reports ready.

Install with CMake's normal prefix selection, for example:

```sh
cmake -S . -B /tmp/mkchad-v1/container-tools-c11/release -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/mkchad-v1/container-tools-c11/release
cmake --install /tmp/mkchad-v1/container-tools-c11/release --prefix /opt/container-tools
/opt/container-tools/bin/container-tools --version --json
```

The executable and scripts use their exact selected sibling path. CMake source
installation is the supported host installation interface; this runtime product
does not build, verify, or install archives.

## Private Startup Flight Recorder

Startup attempts write redacted structured events to
`${XDG_DATA_HOME:-$HOME/.local/share}/container_tools/startup_logs/<generation>/events.jsonl`.
This covers native and compatibility foreground launches, persistent execution
and identity preparation, and nested `host exec`/`host doctor`. Each invocation
gets a separate generation, including failures before an instance identity exists.
Help/version, inspection, cache maintenance, and `CT_DRY_RUN` do not start a
recorder. Set `CT_STARTUP_LOG=0` to disable it; set
`CT_STARTUP_LOG_DETAILS=1` explicitly to include exact filesystem path breadcrumbs.

Logs never contain payload arguments, environment values, credentials, probe
nonces, raw mount tables, or transcripts. Backend stdout/stderr is **not retained**.
Recording failures are nonfatal and attempt one fixed stderr warning per generation.
Existing log directory ownership/modes do not gate recording; ordinary writable
paths and symlinked directories work without permission repair.
These files are diagnostic evidence,
never recovery, cache, backend-selection, or process-signaling authority.
Writes are synchronous: a stalled shared data filesystem can still stall kernel
I/O; there is no asynchronous logger or hard filesystem-latency guarantee.
See [startup log schema and limits](docs/startup-logs.md).

## Persistent Instance Identity

`container-tools instance profile inspect [--json] [--ct-instance-root ROOT]
[--] [PATH|DIGEST]` validates and reports a bounded, hash-verifiable
`ct-instance-profile-v1` manifest. With no path it reads
`/.container-tools-instance-profile`. A bare nonempty lowercase hexadecimal
prefix up to the 64-hex digest width requires `--ct-instance-root` and resolves
only when exactly one managed `ROOT/profiles/DIGEST.manifest` matches. A full
digest retains exact selection; no match is an ordinary selection failure and
multiple matches report a redacted ambiguity diagnostic. Prefix it with `./` to
select an explicit same-named path. Inspection does not create the root. JSON uses the closed `container-tools.instance-profile-inspect/v1` schema
and the mount-plan report's lossless `backslash-escaped-bytes` path encoding.
Valid records exit 0, usage failures exit 64, and read, validation, or output
failures exit 125. See `protocols/ct-instance-profile-v1.md` for the canonical
record grammar and the identity inputs it records.

`container-tools instance inspect [--json] (--ct-instance-root ROOT |
--apptainer | --singularity) NAME_OR_HASH` reports the same manifest.
`NAME_OR_HASH` accepts `mkchad-` plus a nonempty lowercase hexadecimal prefix up
to the 32-hex managed-name width, or the bare prefix. A prefix selects only when
one managed instance name matches; multiple matches report a redacted ambiguity
diagnostic. Root mode resolves through managed `NAME.identity` indexes and then
reads the exact profile record without contacting a backend. Backend mode lists
managed runtime names only for shortened selectors, then contacts only the
unique resolved name and reads `/.container-tools-instance-profile`; exact
32-hex names retain direct no-list lookup. Usage failures exit 64; unavailable,
malformed, ambiguous, or mismatched records exit 125 without a report.
Output-destination failures also exit 125 but may leave bytes already accepted
by that destination.

`container-tools instance identity BACKEND --ct-instance-root ROOT [INSTANCE
OPTIONS] -- IMAGE COMMAND...` performs the same bounded profile preparation as
`instance exec` and writes exactly one lowercase 64-hex profile digest to
standard output. `--json` as the final option emits the closed
`container-tools.instance-identity/v1` object instead. Identity preparation may
select a host projection and publish a recognized mount plan, but never creates,
contacts, signals, or dispatches a persistent instance. A failure before
finalization prints no digest.

`instance exec` derives its name, liveness probe, pending-record comparison, and
`SINGULARITYENV_CONTAINER_TOOLS_PROFILE` environment value from that same
digest. Callers cannot supply that reserved environment variable (or the legacy
`CT_INSTANCE_PROFILE` spelling), and cannot bind either internal identity or
mount-plan selector. Pending creation journals remain the established
three-line `name`, `profile`, `nonce` records; malformed, legacy, or future
content fails closed without reuse or mutation.

`container-tools exec BACKEND [OPTIONS] [--] IMAGE COMMAND...` and
`container-tools shell BACKEND [OPTIONS] [--] IMAGE` accept `--docker`,
`--podman`, `--singularity`, or `--apptainer`, plus `--ct-bind`, `--ct-env`,
`--ct-bootstrap`, `--ct-container-shell`, `--ct-host-root`, and
`--ct-host-root-refresh`. They preserve payload argv and replace themselves
with the backend, so the caller observes its normal exit or signal termination
directly. `CT_DRY_RUN` prints the rendered argv and writes no selection or
manifest state. Explicit remote Docker/Podman endpoints launch without a local
manifest. Eligible local non-dry launches publish and read-only bind a validated
`ct-mount-plan-v1` record.
After preparation, a foreground launcher replaces itself with the selected
backend. The backend directly inherits standard descriptors, process-group and
terminal ownership, signals, and shell job control.
Foreground `--ct-bind` values use `HOST:CONTAINER` for writable binds and
`HOST:CONTAINER:ro` for read-only binds.

## Semantic Mount Plans

Every non-dry-run foreground launch on a local runtime endpoint and every
persistent instance start mounts one read-only, versioned semantic mount-plan
manifest at the stable in-container selector `/.container-tools-mount-plan`. A
selected-root `host exec` reads that bound file directly; it never scans host
state or infers a plan hash. Automatic launches through an explicit remote
Docker/Podman endpoint retain the existing remote launch without a local-only
manifest bind; required host projection already rejects those endpoints.

`container-tools mount plan inspect [--json] [--] [PATH|DIGEST]` validates and reports one
manifest, defaulting to `/.container-tools-mount-plan`. A bare nonempty lowercase
hexadecimal prefix up to the 64-hex digest width selects only when exactly one
managed `<resolved-cache-root>/<DIGEST>.manifest` matches. A full digest retains
exact selection; no match is an ordinary selection failure and multiple matches
report a redacted ambiguity diagnostic. Prefix it with `./` to select a
same-named path instead. `container-tools mount
plan compare [--json] [--] LEFT [RIGHT]` validates both and compares their canonical
validated content; `RIGHT` has the same default. Inspection reports the grammar,
digest, backend, strategy, completeness, group mode, entry count, and every
ordered entry. JSON uses the closed `container-tools.mount-plan-inspect/v1` and
`container-tools.mount-plan-compare/v1` schemas; comparison's `equal` field is
a JSON boolean. Equal comparisons exit 0, different valid comparisons exit 1,
usage errors exit 64, and read or report failures exit 125. Failed JSON reports
caused by plan validation or reading write no JSON to standard output. These
commands are read-only and redact caller-selected paths from diagnostics. The
optional `--` permits paths that begin with `-`. JSON has a required
`"path_encoding":"backslash-escaped-bytes"` field: path fields contain ASCII
bytes unchanged except that `\\`, `"`, and every byte outside printable ASCII
are encoded as `\\`, `\"`, and `\xHH` respectively (lowercase hexadecimal).
This is lossless for every valid Linux path byte sequence and keeps JSON valid
UTF-8. Human reports use that same safe escaping. A broken or buffered standard
output failure returns 125 rather than terminating on `SIGPIPE`.

```sh
container-tools mount plan inspect
container-tools mount plan inspect --json /mnt/plan.manifest
container-tools mount plan inspect --json 0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef
container-tools mount plan inspect --json ./0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef
container-tools mount plan inspect -- --option-like.manifest
container-tools mount plan compare --json /mnt/expected.manifest
container-tools mount plan compare /mnt/expected.manifest /mnt/actual.manifest
container-tools mount plan location
container-tools mount plan clear
```

The default host record path is
`${XDG_STATE_HOME:-$HOME/.local/state}/container-tools/mount-plans/v1/<64-hex-mount-plan-digest>.manifest`.
`CT_MOUNT_PLAN_STATE_ROOT` is a narrow test-state override. The state directory
must be absolute and cannot contain a colon, comma, or newline because every
supported backend must represent the resulting bind path without ambiguity.
Existing path components must be real directories, and records must be regular
files rather than symlinks. New directories and records request modes `0700`
and `0600`, but operation does not depend on filesystem-reported ownership or
permission bits. Records are published with a temporary file plus atomic rename.
A matching validated content-addressed record is reused. Malformed, mismatched,
symlinked, or conflicting records fail the launch rather than being replaced.
State creation, stale-temporary cleanup, locking, publication, and final
validation share one bounded process-group operation. Stale content-addressed
records may remain after an instance exits. A timed-out operation receives one
separate one-second bounded recovery attempt after its process group is dead;
later publishers also recover any protocol-named temporary that remains.

`container-tools mount plan location [--help]` prints the resolved absolute
cache root for that invocation without creating, inspecting, or modifying it.
It uses `CT_MOUNT_PLAN_STATE_ROOT`, then `XDG_STATE_HOME`, then `HOME`, matching
publishers and `mount plan clear`.

`container-tools mount plan clear [--help]` clears only that managed cache root;
it accepts no path argument. An absent cache is successful. Clear validates the
protocol layout before mutation, serializes against active publishers by
the cache-wide protocol lock, and deletes only `<64-lowercase-hex>.manifest`, matching
`.locks/<64-lowercase-hex>.lock`, and `.work/.tmp.<64-lowercase-hex>.*` files.
It also recognizes the persisted legacy `.work/.lock`, `.work/.body.*`,
`.work/.candidate.*`, and `.<64-lowercase-hex>.tmp.*` publisher layout. Clear
accepts historical per-digest and work lock files. It retains the root, `.work`,
`.work/.lock`, `.locks`, and
`.locks/.cache.lock` as synchronization metadata. Symlinks, unexpected entries
or types, entry-limit overflow, and bounded storage timeout failures leave
unrecognized entries in place and return 125; usage
returns 64. Diagnostics never include the state path.

The closed NUL-delimited `ct-mount-plan-v1` grammar is:

```text
version, digest, backend, strategy, completeness, group_mode, entry_count,
entry_count * (role, caller_path, target_path, access, recursion)
```

Every scalar, including the final recursion field, is followed by NUL. The
digest is lowercase SHA-256 over the same sequence with the digest field
omitted: `version`, then `backend` through the final entry field. `entry_count`
is canonical decimal and is limited to 4096; the complete record is limited to
1 MiB. Backends are `docker`, `podman`, `singularity`, and `apptainer`.
Strategies are `direct`, `fallback`, and `none`; completeness is `complete` or
`partial`. Group modes are `numeric-supplementary`, `keep-groups`,
`primary-only`, `native-inherited`, and `none`.

Each ordered entry records a role, normalized caller-visible container path,
resolved selected-root target path, access (`inherit` or `read-only`), and
recursion (`non-recursive` or `runtime-default`). Roles are
`generated-host-root`, `detected-automatic`, `explicit`,
`bootstrap-internal`, and `persistent-automatic-cwd`. Generated entries use the
surviving post-conflict projection plan, `inherit`, and backend-specific
recursion. Detected and persistent-CWD entries use the same canonical caller and
target path with `inherit` and `runtime-default`. Explicit entries use the same
paths with the requested `inherit` or `read-only` access. The bootstrap entry
uses `/.container-tools-bootstrap` for both paths, `read-only`, and
`runtime-default`. Entries retain launcher assembly order.

The manifest excludes rendered argv, raw mountinfo, credentials, stat
identities, unrelated host-source presentation, its own stable bind, and the
read-only masks that prevent writable mount aliases from reaching its backing
directory. Those masks cover generated, detected, explicit, persistent-CWD, and
native runtime implicit HOME/CWD aliases. A conflicting destination or a caller
source inside managed manifest state fails before backend dispatch.

The manifest bind is added only after the complete semantic plan is hashed and
published. Dry runs create no mount-plan state and add no manifest bind.
`/.container-tools-mount-plan` is reserved and cannot be a caller bind target,
including a lexical alias containing repeated separators, `.` or `..`.
Cross-backend caller bind paths cannot contain a colon, comma, or newline.
Persistent instance profiles include the resulting manifest path and bind, so a
plan or protocol change selects a new instance without circular hashing.

## Host-root projection

Foreground launchers default to `--ct-host-root auto`. They make a bounded cold
capability proof for an image/backend and cache only the selected strategy and,
for fallback, its selected path plan. A warm foreground launch consumes that
record without a runtime probe. Generated writable binds appear beneath `/host`
and are prepended without replacing image paths or caller-provided equivalent
`/host` mounts. Host kernel API filesystems are excluded.

Use `--ct-host-root required` to refuse the payload unless the current complete
projection is available. `--ct-host-root-refresh` ignores a warm record for one
launch and performs a new cold proof; a failed refresh does not consume the old
record. Foreground singleton options reject duplicates rather than selecting a
last value. Automatic launches warn and retain the existing launch behavior
when a projection is unavailable or partial. Explicit remote Docker/Podman
endpoint selectors are intentionally unavailable because their daemon host is
not local.
`container-tools host projection clear` removes all managed selection records
from the effective host-projection cache while retaining its synchronization
files. An absent cache succeeds. The command refuses unexpected names, symlinks,
or file types without deleting cache records and serializes with current cache
readers and publishers. The next local launcher invocation performs a cold
projection proof and publishes a fresh mount plan; already-running containers
retain the plan bound when they started.
`--ct-host-root disabled` deliberately emits no generated `/host` projection
while retaining the local semantic manifest for the remaining launcher mounts.
Top-level kernel API exclusions are complete by definition and do not produce
an incomplete-projection warning. When an ordinary tree such as `/run` contains
a nested kernel mount, fallback planning recursively splits only that mount's
ancestors and retains their safe file, socket, symlink, and directory siblings.
Branches the caller cannot list or traverse are omitted without warning because
they are already unavailable under caller authority. Cold entries that cannot
be resolved are treated the same way; losing a previously proven warm entry
still reports partial. Policy v7 invalidates older cached selections that
dropped these ordinary or caller-unavailable trees or reprojected a reserved
host mirror.
The reserved `/host` destination is never projected again as source data, so a
nested launcher does not create a recursive `/host/host` mirror.
Only Docker's explicit `default` context and local Unix `DOCKER_HOST` or
`CONTAINER_HOST` selectors are eligible; named Docker contexts, Podman
connections, machine selectors, SSH, and TCP endpoints are unavailable.
Persisted Docker and Podman selectors are read from their bounded client config
when the corresponding environment selector is unset. Cold Docker/Podman proof
also binds and verifies a private client nonce, so reaching a Unix socket alone
does not establish that its daemon sees this host filesystem.

Host-projection cache directories and files request modes `0700` and `0600`
when created. Existing cache objects are admitted by normalized path, real
directory or regular-file type, stable identity, bounded validated content, and
locking; reported ownership and permission bits are not admission criteria.
The default cache root uses `XDG_RUNTIME_DIR`, then `XDG_CACHE_HOME`, then
`$HOME/.cache`; `CT_HOST_PROJECTION_CACHE_ROOT` remains the explicit override.

Explicit absolute `--exclude-path` values in `CT_MOUNT_CFG` (default
`$HOME/.config/ct_mount.conf`) and `MOUNT_DETECTOR_ARGS` also apply to generated
host projection. For example, `--exclude-path /infinia` prevents discovery from
resolving, querying metadata for, or traversing that lexical subtree, even on a
cold launch after reboot. Matching uses path-component boundaries, not substring matching.
Ancestor trees are split rather than bound over excluded descendants; intentional
exclusions do not produce a partial-projection warning. Changing these options
selects a different projection-cache key, so previously cached plans cannot
silently restore an excluded tree. Detector default exclusions, `--exclude-fs`,
and `--add-path` retain their detector-only meanings. These are discovery
exclusions, not a sandbox: aliases, native runtime mounts, and explicit caller
binds are not access-controlled by them.

Docker and Podman use primary-only groups unless aggregate proof conclusively
reports a supported broader realization. SingularityCE and Apptainer retain
their native inherited caller groups. Selection policy is launcher state, not a
`ct_runtime.conf` or `ct_mount.conf` setting.

`tests/host_projection_runtime_test.sh` is the cumulative, opt-in host evidence
runner. It never pulls images or contacts a registry. Supply one already-local
image or absolute SIF path and a fresh work directory under
`/tmp/mkchad-v1/container-tools-c11/host-projection-runtime`. Run one available
backend at a time:

```sh
CT_HOST_PROJECTION_RUNTIME_TEST=1 \
  bash tests/host_projection_runtime_test.sh \
  --backend docker --image "$CT_HOST_TEST_DOCKER_IMAGE" \
  --work /tmp/mkchad-v1/container-tools-c11/host-projection-runtime/docker-RUN_ID

CT_HOST_PROJECTION_RUNTIME_TEST=1 \
  bash tests/host_projection_runtime_test.sh \
  --backend podman --image "$CT_HOST_TEST_PODMAN_IMAGE" \
  --work /tmp/mkchad-v1/container-tools-c11/host-projection-runtime/podman-RUN_ID

CT_HOST_PROJECTION_RUNTIME_TEST=1 \
  bash tests/host_projection_runtime_test.sh \
  --backend singularity --image "$CT_HOST_TEST_SINGULARITY_SIF" \
  --work /tmp/mkchad-v1/container-tools-c11/host-projection-runtime/singularity-RUN_ID

CT_HOST_PROJECTION_RUNTIME_TEST=1 \
  bash tests/host_projection_runtime_test.sh \
  --backend apptainer --image "$CT_HOST_TEST_APPTAINER_SIF" \
  --work /tmp/mkchad-v1/container-tools-c11/host-projection-runtime/apptainer-RUN_ID
```

Every syntactically valid non-help invocation that can create its work directory
emits the same redacted `container-tools.host-projection-runtime/v1` JSON object
to stdout and `$work/report.json`. It records one cold selection, 20 warm
samples, a required-mode check, a refresh, normalized launcher operation counts,
the resolved backend executable digest, and exact run-owned cleanup. Docker and
Podman use the immutable local image ID;
native backends stage the supplied SIF beneath `--work` and hash both source and
staged bytes before and after the run. `--force-fallback` is available only for
Docker and Podman evidence: its tracing adapter rejects the direct probe before
creation, delegates the fallback and payload unchanged, and labels the report
as `forced-fallback` rather than a natural rejection.

Validate a returned real-runtime report against the currently reviewed launcher,
library, and test source manifest before accepting it. Validation requires the
locally installed `jq` parser; it never installs tools or contacts a network:

```sh
bash tests/host_projection_runtime_test.sh \
  --validate-report /tmp/mkchad-v1/host-root-projection-host/docker-RUN_ID/report.json
```

The validator accepts exactly one closed JSON object with the current source
commit and manifest, one of each case ID, backend-specific cold/refresh counts,
20 operation-free warm samples, required and persistent operation semantics,
and a passed host-evidence result. It rejects fixture reports, unknown fields,
empty operation evidence, and incomplete cleanup. Deterministic fake runs are explicitly labeled
`"evidence_kind":"fixture"` and may be checked only with the test seam
`--validate-fixture-report`; they never substantiate a backend claim. Exit `0`
means every applicable real-runtime case passed, `1` means a valid failed or
unacceptable report, `2` means malformed or invalid report input, and `77`
means the report is unavailable or `jq` is unavailable and makes no runtime
support claim. Docker and Podman mark persistent `HP-HOST-006` as an explicit skip;
SingularityCE and Apptainer execute and clean up their run-owned persistent
instance. This development environment currently has none of Docker, Podman,
SingularityCE, or Apptainer available, so all four real-runtime claims remain
unclaimed; deterministic fake-runtime results are not backend evidence.

Use `--bash-baseline` before the C11 transition to retain an exact-source Bash
report for one available runtime and immutable local image. It emits the closed
`container-tools.host-projection-runtime/bash-baseline-v1` schema with
`"evidence_kind":"bash-baseline"`; its existing case results contain the
semantic outcomes, operation classes, and cleanup result. Validate it with
`--validate-bash-baseline-report`. Fixture runtimes are rejected in this mode,
and an unavailable runtime reports `unavailable` without making a parity claim.

`ct_instance_exec.sh` is the persistent SingularityCE/Apptainer variant for a
service that must retain its image mount after the launching command exits. It
requires a managed absolute `--ct-instance-root` without colon, comma, or
newline, serializes first use, and keys the instance name to the runtime, host,
active image and bootstrap identities, and fixed bind profile:

```sh
ct_instance_exec.sh --apptainer \
  --ct-instance-root "$HOME/.local/share/example/container-instances" \
  --ct-bind /host/data:/container/data \
  --ct-bootstrap /host/bin/container-env \
  -- image.sif command --argument
```

Later matching calls reuse the exact `instance://` profile. The helper does not
stop instances automatically: service shutdown and runtime-instance cleanup are
separate authority decisions. Stop an exact idle instance manually only after
accounting for every process and caller that uses it.

Persistent profiles are finalized only after automatic host-projection selection
and every generated, detected, explicit, bootstrap, and working-directory bind
has been assembled and the semantic mount-plan manifest has been published.
They include the semantic generated-bind tuple (not mount
or inode presentation), effective UID, primary GID, sorted supplementary GIDs,
the selected group mode, and the stable manifest bind. A warm matching call performs one profile-aware
liveness exec followed by its payload; it never reruns a capability probe or
adds a bind to an already-running instance. Profile mismatch refuses before the
payload and never stops an existing instance.

Instance creation records a pending name/profile/nonce journal, requesting mode
`0600`, and binds it read-only at a fixed internal identity path. After the
instance verifies the pinned record, the host path is unlinked while the
instance mount retains the original bytes. Recovery adopts only an instance
that exposes the exact pending nonce; ambiguous liveness or list results retain
that journal. A structured empty backend instance list permits only a retry
with the recorded nonce, and recovery never signals or stops a runtime
instance. `CT_DRY_RUN` prints a representative persistent exec command without
creating an instance root, projection cache, or pending journal.

`/.container-tools-instance-identity` and
`/.container-tools-instance-profile` are reserved for internal read-only
records and cannot be explicit bind destinations (including descendants). The
v4 profile grammar hashes the runtime argument only as `absent` or its SHA-256
digest and publishes an immutable managed profile manifest before instance
contact. Identity-transport version
changes select a new instance profile rather than attempting to adopt an
instance created under an older verification contract.

Managed instance roots and profile directories request mode `0700`; journals,
identity indexes, locks, and profile manifests request mode `0600`. Existing
managed state is admitted by normalized path, real directory or regular-file
type, protocol content, and locking rather than reported ownership or
permission bits.

The cumulative runtime runner includes `HP-HOST-006`. Docker and Podman report
that persistent case as an explicit backend-inapplicable skip. SingularityCE
and Apptainer run the persistent profile/reuse case against the supplied local
runtime and report its actual pass or fail result; fixture success is not a
backend claim.

MkChad uses `ct_exec.sh` for `mkchad-opencode-server status`. This foreground
path does not create a persistent instance or runtime state. Its host wrapper
passes bounded runtime, selected-image, and existing-instance scalar evidence
to the image; only the canonical managed `neovim.sif` selector is eligible for
selected-image identity. PPC64LE images intentionally do not ship OpenCode and
therefore do not provide this OpenCode baseline manifest contract.

## NVIDIA GPU passthrough

`exec`, `shell`, and `instance exec|identity` accept the singleton option
`--ct-gpu none|nvidia`. The generic default is `none`. `nvidia` is supported by
SingularityCE and Apptainer and adds `--nv` after `exec`, `shell`, or
`instance start`, before the image/instance URI. Other backends reject NVIDIA
mode rather than silently omitting GPU support. Missing, unknown, and duplicate
mode values fail before runtime dispatch. For example:

```sh
container-tools exec --apptainer --ct-gpu nvidia -- image.sif nvidia-smi
ct_instance_exec.sh --singularity --ct-instance-root /path/to/instances \
  --ct-gpu nvidia -- image.sif nvidia-smi
```

GPU profiles use `ct-instance-profile-v4-nvidia`; CPU profiles retain
`ct-instance-profile-v4`. The grammar is part of the finalized identity and the
inspectable manifest, so switching modes creates/selects a distinct instance
without stopping the other mode's instance. GPU mode does not use the global
`CT_SINGULARITY_ARGS` argument. Driver binding and device availability remain
native-runtime responsibilities; failures propagate without CPU fallback.
On CPU-only hosts the runtime may warn about missing NVIDIA libraries/devices;
select `none` to avoid GPU setup. No GPU allocation or CUDA application toolkit
is installed or requested by this flag. Respect scheduler allocations and device
restrictions on cluster hosts.

## Bootstrap hooks

Use `--ct-bootstrap HOST_PATH` when environment setup must run inside the
container after runtime-provided environment variables are available. The
bootstrap must be an absolute, readable executable. Container tools mounts it
read-only and invokes it with the requested command as positional arguments.
The bootstrap must finish with an equivalent of `exec "$@"`.

Bootstrap launches require `--` before the image so container-tools options
cannot be confused with image or command arguments:

```sh
ct_exec.sh --apptainer \
  --ct-bind /host/data:/container/data \
  --ct-env FEATURE=enabled \
  --ct-bootstrap /host/bin/container-env \
  -- image.sif command --argument
```

Interactive shells use the same hook. `/bin/sh` is the default container shell;
override it with `--ct-container-shell` when the image provides another shell:

```sh
ct_shell.sh --apptainer \
  --ct-bootstrap /host/bin/container-env \
  --ct-container-shell /bin/bash \
  -- image.sif
```

`--ct-env NAME=VALUE` provides backend-normalized environment injection. Values
accept shell-literal path and text characters; substitution and shell-control
characters are rejected rather than evaluated differently by native container
runtimes. All arguments after `--` are preserved as distinct arguments;
bootstrap execution does not use `eval` or reconstruct a command string.

## Runtime storage configuration

`container-tools mount args FILE [ARGUMENT...]` preserves the legacy
whitespace-tokenized grouping of mount arguments, and `container-tools mount
detect` emits the current filtered mount list with optional `--exclude-fs`,
`--exclude-path`, and `--add-path` values.
Persistent instance preparation reads mount options from `CT_MOUNT_CFG`, or
from `$HOME/.config/ct_mount.conf` when that variable is unset or empty, then
appends whitespace-tokenized `MOUNT_DETECTOR_ARGS`. Configuration diagnostics
identify which of those sources failed validation.
Persistent `--add-path` values are absolute same-path mounts. Legacy
`HOST:CONTAINER` remaps are rejected during profile preparation; callers that
need an explicit remap must pass `--ct-bind HOST:CONTAINER` to the container
launcher command instead. `--ct-bind` is not valid in `ct_mount.conf` or
`MOUNT_DETECTOR_ARGS`.

Container tools reads optional machine-local storage defaults from
`~/.config/ct_runtime.conf`. Override that path with `CT_RUNTIME_CFG`. The file
is data, not shell: use one `KEY=ABSOLUTE_PATH` assignment per line, with blank
lines and `#` comments allowed. It must be owned by the current user and not be
group- or world-writable. Unknown or duplicate keys fail closed.
A dotfile symlink is supported when the file opened through it satisfies the
same ownership, type, and mode checks.

```text
CT_SINGULARITY_CACHE_DIR=/data/container-cache/singularity
CT_SINGULARITY_TMP_DIR=/data/container-tmp/singularity
```

Configured directories are created on first use with requested mode `0700`.
Existing path components must be real accessible directories rather than
symlinks; ownership and permission-bit presentation are not admission criteria.
An explicit `SINGULARITY_CACHEDIR`,
`SINGULARITY_TMPDIR`, `APPTAINER_CACHEDIR`, or `APPTAINER_TMPDIR`
environment value takes precedence and is not created or permission-modified.
SingularityCE and Apptainer launchers receive their native cache and
temporary-directory variables. Image builders own their native cache and scratch
configuration directly; container-tools does not configure or clean build storage.
