/* SPDX-License-Identifier: Apache-2.0 OR MIT */
#include "mount.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(void)
{
  const char *file_tokens[] = {"--exclude-path", "/vector", "path", "--add-path",
                               "/literal;delimiter"};
  const char *extra_tokens[] = {"--exclude-path", "/extra", "path", "--add-path",
                                "/with,comma"};
  char config[] = "/tmp/mkchad-v1/container-tools-c11/mount-config.XXXXXX";
  char paths[CT_MOUNT_MAX_PATHS][CT_MOUNT_PATH_MAX];
  char output[256];
  struct ct_mount_options options;
  size_t path_count = 1U;
  int descriptor;
  FILE *stream;

  if (ct_mount_format_args(file_tokens, 5U, extra_tokens, 5U, output, sizeof(output)) !=
          CT_MOUNT_OK ||
      strcmp(output, "--exclude-path /vector path /extra path --add-path /literal;delimiter /with,comma") != 0) {
    (void)fputs("mount argument formatting changed\n", stderr);
    return 1;
  }
  descriptor = mkstemp(config);
  stream = descriptor < 0 ? NULL : fdopen(descriptor, "w");
  if (stream == NULL || fputs("--add-path /host/path:/container/path\n", stream) == EOF ||
      fclose(stream) != 0 || setenv("CT_MOUNT_CFG", config, 1) != 0 ||
      ct_mount_collect_environment(paths, &path_count) !=
          CT_MOUNT_ENVIRONMENT_CONFIG_ADD_PATH || path_count != 0U ||
      ct_mount_load_environment(&options) != CT_MOUNT_ENVIRONMENT_CONFIG_ADD_PATH ||
      options.count != 0U) {
    (void)fputs("persistent mount configuration accepted a remapped --add-path\n", stderr);
    return 1;
  }
  stream = fopen(config, "w");
  if (stream == NULL || fputs("--exclude-path /infinia --exclude-fs redfs\n", stream) == EOF ||
      fclose(stream) != 0 ||
      setenv("MOUNT_DETECTOR_ARGS", "--exclude-path /other", 1) != 0 ||
      ct_mount_load_environment(&options) != CT_MOUNT_ENVIRONMENT_OK ||
      options.count != 5U || strcmp(options.tokens[0], "--exclude-path") != 0 ||
      strcmp(options.tokens[1], "/infinia") != 0 ||
      strcmp(options.tokens[2], "/other") != 0 ||
      strcmp(options.tokens[3], "--exclude-fs") != 0 ||
      strcmp(options.tokens[4], "redfs") != 0 ||
      setenv("MOUNT_DETECTOR_ARGS", "--unsupported value", 1) != 0 ||
      ct_mount_load_environment(&options) != CT_MOUNT_ENVIRONMENT_EXTRA_OPTIONS ||
      options.count != 0U ||
      unsetenv("MOUNT_DETECTOR_ARGS") != 0 || unlink(config) != 0 ||
      ct_mount_load_environment(&options) != CT_MOUNT_ENVIRONMENT_OK ||
      options.count != 0U) {
    (void)fputs("shared mount options lost grouping, validation, or missing-file behavior\n", stderr);
    return 1;
  }
  return 0;
}
