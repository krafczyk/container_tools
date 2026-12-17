/* SPDX-License-Identifier: Apache-2.0 OR MIT */
/**
 * Foreground preparation emits best-effort redacted startup evidence only when
 * its caller has begun a recorder (startup_log.h); it never initializes storage
 * itself or changes dispatch/status policy because recording failed.
 */
#ifndef CONTAINER_TOOLS_RUNTIME_H
#define CONTAINER_TOOLS_RUNTIME_H

/**
 * Parse and run a native nonpersistent exec or shell launch.
 *
 * Singleton launcher options reject duplicate occurrences before runtime or
 * state access. Explicit binds accept writable `HOST:CONTAINER` and read-only
 * `HOST:CONTAINER:ro` values.
 * `--ct-gpu none|nvidia` defaults to none; nvidia adds --nv to SingularityCE
 * or Apptainer exec/shell options and is rejected for other backends. Device
 * availability and driver binding failures are reported by the native runtime.
 *
 * @param argument_count Number of launcher arguments in `arguments`.
 * @param arguments Mutable launcher argument vector beginning with a backend.
 * @param shell_mode Nonzero to launch the configured interactive shell.
 * @return 64 for invalid arguments, the payload or backend status for an
 * attempted launch, or the established nonzero internal failure status.
 * @sideeffect Writes one redacted actionable diagnostic to stderr on failure;
 * stdout is reserved for successful dry-run output.
 */
int ct_runtime_foreground_command(int argument_count, char *const arguments[], int shell_mode);

#endif
