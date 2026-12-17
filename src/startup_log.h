/* SPDX-License-Identifier: Apache-2.0 OR MIT */
#ifndef CT_STARTUP_LOG_H
#define CT_STARTUP_LOG_H

/**
 * Private, best-effort startup evidence, independent of runtime/cache authority.
 * Inactive until begin; all calls preserve errno. Recording errors disable
 * further writes and attempt at most one fixed stderr warning per generation;
 * they never fail a launch or fall back to a different data directory.
 * Only the process that begins a generation may emit to it; fork children must
 * explicitly begin their own generation. The event descriptor stays above 2,
 * closes on exec, and never fills an inherited closed standard stream.
 * Calls are serialized by the command owner, not thread-safe. No call returns
 * an error or grants runtime authority. Interrupted writes can leave a partial
 * final line; readers must tolerate that. Recorder I/O (including warnings,
 * initialization, pruning, and close) is excluded from an active compound
 * storage deadline; if its timer guard cannot be acquired, the call is skipped.
 * Writes locally block and consume only newly generated SIGPIPE/SIGXFSZ,
 * preserving inherited limits, masks, dispositions, and pending signals.
 */
#define CT_STARTUP_LOG_MAX_BYTES (256U * 1024U)
#define CT_STARTUP_LOG_KEEP 16

/**
 * Begin an invocation's generation under XDG_DATA_HOME (HOME/.local/share when
 * unset or empty). operation is a fixed code, never user input. CT_STARTUP_LOG=0
 * and nonempty CT_DRY_RUN disable recording. Missing directories are requested
 * private, but existing paths are used as-is without ownership/mode admission
 * checks or permission repair. Call only for startup operations.
 * Closes any previously open process-local stream; may create private parent
 * directories and opportunistically prune inactive recognized generations.
 * Invalid or unwritable storage only disables logging with a best-effort
 * warning. Unavailable advisory locking disables pruning of that generation,
 * not recording. All filesystem I/O is synchronous.
 */
void ct_startup_log_begin(const char *operation);

/**
 * Append a schema-v1 JSONL event. stage/event/reason must be fixed non-sensitive
 * codes; result and error are numeric status/errno (zero when inapplicable).
 * path may contain arbitrary non-NUL bytes and is omitted unless the explicit
 * CT_STARTUP_LOG_DETAILS=1 opt-in is active. No argv, environment, raw output,
 * nonces, or credentials may be supplied. Size exhaustion emits truncation once.
 */
void ct_startup_log_event(const char *stage, const char *event, int result,
                          int error, const char *reason, const char *path);

/** Record normal command return status and close this process's generation. */
void ct_startup_log_end(int result);

#endif
