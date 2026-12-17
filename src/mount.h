/* SPDX-License-Identifier: Apache-2.0 OR MIT */
/**
 * Environment configuration loading may emit redacted read/validation status
 * to an explicitly active startup_log.h recorder, without logging option
 * values. It never begins diagnostic storage or changes configuration results.
 */
#ifndef CONTAINER_TOOLS_MOUNT_H
#define CONTAINER_TOOLS_MOUNT_H

#include <stddef.h>

#define CT_MOUNT_MAX_PATHS 1024U
#define CT_MOUNT_PATH_MAX 4096U
#define CT_MOUNT_FILE_MAX 65536U

/**
 * Validated detector options with token pointers borrowed from owned contents.
 *
 * `contents` owns the merged whitespace-tokenized options; `tokens` contains
 * `count` pointers into that storage. Loading reads configuration but does not
 * inspect named mount sources. Failed loads leave count zero.
 * Do not copy this structure after loading it: pointers refer to its contents.
 */
struct ct_mount_options {
  char contents[CT_MOUNT_FILE_MAX + 1U];
  const char *tokens[CT_MOUNT_MAX_PATHS];
  size_t count;
};

/** Result codes returned by bounded mount argument and detector operations. */
enum ct_mount_status {
  CT_MOUNT_OK = 0,
  CT_MOUNT_INVALID = 1,
  CT_MOUNT_IO = 2,
  CT_MOUNT_NOT_FOUND = 3
};

/** Detailed result of collecting persistent mount options from the environment. */
enum ct_mount_environment_status {
  CT_MOUNT_ENVIRONMENT_OK = 0,
  CT_MOUNT_ENVIRONMENT_CONFIG_IO = 1,
  CT_MOUNT_ENVIRONMENT_CONFIG_OPTIONS = 2,
  CT_MOUNT_ENVIRONMENT_CONFIG_ADD_PATH = 3,
  CT_MOUNT_ENVIRONMENT_EXTRA_OPTIONS = 4,
  CT_MOUNT_ENVIRONMENT_EXTRA_ADD_PATH = 5,
  CT_MOUNT_ENVIRONMENT_COMBINED_OPTIONS = 6,
  CT_MOUNT_ENVIRONMENT_DISCOVERY = 7,
  CT_MOUNT_ENVIRONMENT_DETECTED_PATH = 8,
  CT_MOUNT_ENVIRONMENT_INTERNAL = 9,
  CT_MOUNT_ENVIRONMENT_CONFIG_CT_BIND = 10,
  CT_MOUNT_ENVIRONMENT_EXTRA_CT_BIND = 11
};

/**
 * Format legacy whitespace-tokenized mount arguments while preserving flag groups.
 *
 * @param file_tokens Tokens read from the configuration file.
 * @param file_count Number of file tokens.
 * @param extra_tokens Caller argv tokens.
 * @param extra_count Number of caller tokens.
 * @param output Destination presentation string.
 * @param output_size Destination capacity.
 * @return CT_MOUNT_OK or a bounded failure status.
 */
enum ct_mount_status ct_mount_format_args(const char *const *file_tokens,
                                          size_t file_count,
                                          const char *const *extra_tokens,
                                          size_t extra_count, char *output,
                                          size_t output_size);

/**
 * Execute the public `mount args` operation.
 *
 * @param argument_count Number of arguments beginning with the configuration path.
 * @param arguments Mutable argument vector beginning with the configuration path.
 * @return Zero on success, 64 for invalid syntax, or nonzero for configuration failure.
 * @sideeffect Writes formatted arguments to stdout on success or a redacted diagnostic to stderr on failure.
 */
int ct_mount_args_command(int argument_count, char *const arguments[]);

/**
 * Execute the public `mount detect` operation.
 *
 * @param argument_count Number of detector arguments.
 * @param arguments Mutable detector argument vector.
 * @return Zero on success, 64 for invalid syntax, or the discovery failure status.
 * @sideeffect Writes detected paths to stdout on success or a redacted diagnostic to stderr on failure.
 */
int ct_mount_detect_command(int argument_count, char *const arguments[]);

/**
 * Collect the mount paths selected by the process mount configuration.
 *
 * Reads `CT_MOUNT_CFG` or `$HOME/.config/ct_mount.conf`, merges the optional
 * whitespace-tokenized `MOUNT_DETECTOR_ARGS`, and applies the same detector
 * ordering and filtering as `mount detect`. A missing configuration file is
 * equivalent to an empty one. Persistent paths must be absolute same-path
 * mounts without backend descriptor delimiters. Returns nonzero without
 * partial results on malformed options, unavailable configuration, invalid
 * persistent paths, or detector overflow.
 *
 * @param paths Caller-owned output array receiving selected mount paths.
 * @param path_count Receives the number of complete entries in `paths`.
 * @return A detailed environment status after clearing `path_count` on failure.
 */
enum ct_mount_environment_status ct_mount_collect_environment(
    char paths[CT_MOUNT_MAX_PATHS][CT_MOUNT_PATH_MAX], size_t *path_count);

/**
 * Read and validate effective mount options without discovering or probing mounts.
 *
 * Reads `CT_MOUNT_CFG` or `$HOME/.config/ct_mount.conf` and merges optional
 * whitespace-tokenized `MOUNT_DETECTOR_ARGS`. A missing file is empty.
 * @param options Caller-owned storage receiving contents and borrowed tokens.
 * @return A detailed environment status; count is zero on failure.
 * @sideeffect Reads the selected configuration file only; does not access paths
 *             named by options or create runtime state.
 */
enum ct_mount_environment_status ct_mount_load_environment(
    struct ct_mount_options *options);

#endif
