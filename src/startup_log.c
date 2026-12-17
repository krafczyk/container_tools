/* SPDX-License-Identifier: Apache-2.0 OR MIT */
#include "startup_log.h"
#include "package_identity.h"
#include "storage_timeout.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define CT_LOG_PATH 4096U
#define CT_LOG_LINE (CT_LOG_PATH * 6U + 256U * 6U + 2048U)
#define CT_LOG_SCAN 256U
#define CT_LOG_TRUNCATION_RESERVE 4096U

static struct {
  int descriptor;
  pid_t owner;
  int details;
  int truncated;
  int warned;
  int retention_locked;
  size_t bytes;
  unsigned long sequence;
  struct timespec start;
  char generation[128];
  char hostname[256];
  char operation[64];
} ct_log = {.descriptor = -1};

static ssize_t ct_log_write(int descriptor, const void *buffer, size_t count);

#ifdef CT_STORAGE_TIMEOUT_TEST_SEAM
static void ct_log_test_delay(void)
{
  const char *delay = getenv("CT_TEST_STARTUP_LOG_DELAY_MS");
  if (delay != NULL) {
    const long milliseconds = strtol(delay, NULL, 10);
    struct timespec remaining = {milliseconds / 1000L, (milliseconds % 1000L) * 1000000L};
    while (nanosleep(&remaining, &remaining) != 0 && errno == EINTR) {}
  }
}
#endif

static ssize_t ct_log_safe_write(int descriptor, const void *buffer, size_t count,
                                 int event)
{
  sigset_t blocked, previous, pending;
  int pipe_pending, size_pending, error;
  ssize_t written;
  const struct timespec immediate = {0, 0};
  if (sigemptyset(&blocked) != 0 || sigaddset(&blocked, SIGPIPE) != 0 ||
      sigaddset(&blocked, SIGXFSZ) != 0 ||
      sigprocmask(SIG_BLOCK, &blocked, &previous) != 0) return -1;
  if (sigpending(&pending) != 0) {
    error = errno;
    (void)sigprocmask(SIG_SETMASK, &previous, NULL);
    errno = error;
    return -1;
  }
  pipe_pending = sigismember(&pending, SIGPIPE);
  size_pending = sigismember(&pending, SIGXFSZ);
#ifdef CT_STORAGE_TIMEOUT_TEST_SEAM
  ct_log_test_delay();
#endif
  written = event ? ct_log_write(descriptor, buffer, count) : write(descriptor, buffer, count);
  error = errno;
  /* Only consume a signal attributable to this write, never an inherited one. */
  if (written < 0 && ((error == EPIPE && pipe_pending == 0) ||
                     (error == EFBIG && size_pending == 0))) {
    (void)sigemptyset(&blocked);
    (void)sigaddset(&blocked, error == EPIPE ? SIGPIPE : SIGXFSZ);
    while (sigtimedwait(&blocked, NULL, &immediate) < 0 && errno == EINTR) {}
  }
  (void)sigprocmask(SIG_SETMASK, &previous, NULL);
  errno = error;
  return written;
}

static const char *ct_log_code(const char *value)
{
  const unsigned char *cursor = (const unsigned char *)value;
  size_t length = 0U;
  if (value == NULL || value[0] == '\0') return "none";
  while (*cursor != '\0') {
    if (!( (*cursor >= 'a' && *cursor <= 'z') ||
           (*cursor >= '0' && *cursor <= '9') || *cursor == '-' ||
           *cursor == '_') || ++length > 63U) return "invalid-code";
    ++cursor;
  }
  return value;
}

/* Byte escapes make invalid UTF-8 and control bytes safe without data loss. */
static size_t ct_log_escape(char *output, const char *input, size_t limit)
{
  static const char hex[] = "0123456789abcdef";
  size_t used = 0U, index;
  if (input == NULL) input = "";
  for (index = 0U; index < limit && input[index] != '\0'; ++index) {
    const unsigned char byte = (unsigned char)input[index];
    if (byte < 32U || byte >= 127U) {
      output[used++] = '\\'; output[used++] = 'u';
      output[used++] = '0'; output[used++] = '0';
      output[used++] = hex[byte >> 4U]; output[used++] = hex[byte & 15U];
    } else {
      if (byte == '"' || byte == '\\') output[used++] = '\\';
      output[used++] = (char)byte;
    }
  }
  output[used] = '\0';
  return used;
}

static void ct_log_warning(void)
{
  static const char warning[] =
      "container-tools: startup logging unavailable; continuing without startup logs\n";
  if (ct_log.warned) return;
  ct_log.warned = 1;
  (void)ct_log_safe_write(STDERR_FILENO, warning, sizeof(warning) - 1U, 0);
}

static int ct_log_mkdirs(const char *path)
{
  char copy[CT_LOG_PATH];
  char *cursor;
  if (path == NULL || path[0] != '/' || strlen(path) >= sizeof(copy) ||
      strcmp(path, "/") == 0) return 1;
  (void)snprintf(copy, sizeof(copy), "%s", path);
  for (cursor = copy + 1; ; ++cursor) {
    if (*cursor == '/' || *cursor == '\0') {
      const char saved = *cursor;
      *cursor = '\0';
      if (mkdir(copy, 0700) != 0 && errno != EEXIST) return 1;
      *cursor = saved;
      if (saved == '\0') break;
    }
  }
  return 0;
}

static int ct_log_generation_name(const char *name)
{
  size_t index;
  /* Exact mkdtemp template: ct-v1-<20 decimal seconds>-<10 ns>-<pid>-<6 random>. */
  if (strlen(name) < 46U || strncmp(name, "ct-v1-", 6U) != 0) return 0;
  name += 6;
  for (index = 0U; index < 20U; ++index) if (name[index] < '0' || name[index] > '9') return 0;
  name += 20;
  if (*name++ != '-') return 0;
  for (index = 0U; index < 10U; ++index) if (name[index] < '0' || name[index] > '9') return 0;
  name += 10;
  if (*name++ != '-') return 0;
  index = 0U;
  while (*name >= '0' && *name <= '9') { ++name; if (++index > 20U) return 0; }
  if (index == 0U || *name++ != '-' || strlen(name) != 6U) return 0;
  for (index = 0U; index < 6U; ++index)
    if (!((name[index] >= 'a' && name[index] <= 'z') ||
          (name[index] >= 'A' && name[index] <= 'Z') ||
          (name[index] >= '0' && name[index] <= '9'))) return 0;
  return 1;
}

static int ct_log_only_events(int directory)
{
  const int duplicate = fcntl(directory, F_DUPFD_CLOEXEC, 3);
  DIR *stream = duplicate < 0 ? NULL : fdopendir(duplicate);
  struct dirent *entry;
  int found = 0;
  if (stream == NULL) { if (duplicate >= 0) (void)close(duplicate); return 0; }
  errno = 0;
  while ((entry = readdir(stream)) != NULL) {
    if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
    if (strcmp(entry->d_name, "events.jsonl") != 0) { found = 0; break; }
    found = 1;
  }
  if (errno != 0) found = 0;
  (void)closedir(stream);
  return found;
}

static int ct_log_name_compare(const void *left, const void *right)
{
  return strcmp((const char *)left, (const char *)right);
}

static void ct_log_prune(const char *root)
{
  char names[CT_LOG_SCAN][128];
  size_t count = 0U, scanned = 0U, index;
  int root_fd = open(root, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  int lock;
  DIR *directory;
  int duplicate;
  struct dirent *entry;
  if (root_fd < 0) return;
  lock = openat(root_fd, ".prune.lock", O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
  if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB) != 0) {
    if (lock >= 0) (void)close(lock);
    (void)close(root_fd);
    return;
  }
  duplicate = fcntl(root_fd, F_DUPFD_CLOEXEC, 3);
  directory = duplicate < 0 ? NULL : fdopendir(duplicate);
  if (directory == NULL) {
    if (duplicate >= 0) (void)close(duplicate);
    goto complete;
  }
  errno = 0;
  while ((entry = readdir(directory)) != NULL) {
    if (++scanned > 4096U) break;
    if (!ct_log_generation_name(entry->d_name)) continue;
    if (count == CT_LOG_SCAN) break;
    if (strlen(entry->d_name) >= sizeof(names[0])) continue;
    memcpy(names[count++], entry->d_name, strlen(entry->d_name) + 1U);
  }
  if (errno != 0) count = 0U;
  (void)closedir(directory);
  qsort(names, count, sizeof(names[0]), ct_log_name_compare);
  /* Retain the newest 16 names, including the just-opened generation.
   * Locked active writers and any unknown contents are always preserved. */
  for (index = 0U; index + (size_t)CT_STARTUP_LOG_KEEP < count; ++index) {
    struct stat status;
    char magic[256], expected[256];
    int expected_length;
    int directory_fd = openat(root_fd, names[index], O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    int file;
    if (directory_fd < 0) continue;
    expected_length = snprintf(expected, sizeof(expected),
                               "{\"schema\":1,\"generation\":\"%s\",\"retention_locked\":true,",
                               names[index]);
    file = openat(directory_fd, "events.jsonl", O_RDWR | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    if (file >= 0 && flock(file, LOCK_EX | LOCK_NB) == 0 &&
        fstat(file, &status) == 0 && S_ISREG(status.st_mode) &&
        expected_length > 0 && (size_t)expected_length < sizeof(expected) &&
        read(file, magic, (size_t)expected_length) == expected_length &&
        memcmp(magic, expected, (size_t)expected_length) == 0 &&
        ct_log_only_events(directory_fd)) {
      if (unlinkat(directory_fd, "events.jsonl", 0) == 0)
        (void)unlinkat(root_fd, names[index], AT_REMOVEDIR);
    }
    if (file >= 0) (void)close(file);
    (void)close(directory_fd);
  }
complete:
  (void)close(lock);
  (void)close(root_fd);
}

static void ct_log_close(void)
{
  if (ct_log.descriptor >= 0) (void)close(ct_log.descriptor);
  ct_log.descriptor = -1;
}

static ssize_t ct_log_write(int descriptor, const void *buffer, size_t count)
{
#ifdef CT_STORAGE_TIMEOUT_TEST_SEAM
  static unsigned int calls;
  const char *fault = getenv("CT_TEST_STARTUP_LOG_WRITE");
  if (fault == NULL) calls = 0U;
  else {
    ++calls;
    if (strcmp(fault, "eintr") == 0 && calls == 1U) { errno = EINTR; return -1; }
    if (strncmp(fault, "partial-", 8U) == 0) {
      if (calls == 1U) return write(descriptor, buffer, count > 7U ? 7U : count);
      errno = strcmp(fault, "partial-enospc") == 0 ? ENOSPC : EIO;
      return -1;
    }
    if (strcmp(fault, "zero") == 0) return 0;
  }
#endif
  return write(descriptor, buffer, count);
}

static void ct_log_begin(void *context)
{
  const char *operation = context;
  const int saved_errno = errno;
  const char *data = getenv("XDG_DATA_HOME");
  const char *home = getenv("HOME");
  const char *enabled = getenv("CT_STARTUP_LOG");
  const char *dry = getenv("CT_DRY_RUN");
  const char *details = getenv("CT_STARTUP_LOG_DETAILS");
  char base[CT_LOG_PATH], root[CT_LOG_PATH], generation[CT_LOG_PATH], file[CT_LOG_PATH];
  struct timespec now;
  int attempted = 0;
  int generation_created = 0;
  ct_log_close();
  memset(&ct_log, 0, sizeof(ct_log));
  ct_log.descriptor = -1;
  if ((enabled != NULL && strcmp(enabled, "0") == 0) ||
      (dry != NULL && dry[0] != '\0')) goto complete;
  attempted = 1;
  if (data != NULL && data[0] != '\0') {
    if (data[0] != '/' || snprintf(base, sizeof(base), "%s", data) >= (int)sizeof(base)) goto complete;
  } else {
    if (home == NULL || home[0] != '/' ||
        snprintf(base, sizeof(base), "%s/.local/share", home) >= (int)sizeof(base)) goto complete;
  }
  if (snprintf(root, sizeof(root), "%s/container_tools", base) >= (int)sizeof(root) ||
      ct_log_mkdirs(root) != 0) goto complete;
  if (snprintf(root, sizeof(root), "%s/container_tools/startup_logs", base) >= (int)sizeof(root) ||
      (mkdir(root, 0700) != 0 && errno != EEXIST) ||
      clock_gettime(CLOCK_REALTIME, &now) != 0 ||
      clock_gettime(CLOCK_MONOTONIC, &ct_log.start) != 0) goto complete;
  if (snprintf(generation, sizeof(generation), "%s/ct-v1-%020lld-%010ld-%lu-XXXXXX",
               root, (long long)now.tv_sec, now.tv_nsec, (unsigned long)getpid()) >= (int)sizeof(generation) ||
      mkdtemp(generation) == NULL) goto complete;
  generation_created = 1;
  if (snprintf(file, sizeof(file), "%s/events.jsonl", generation) >= (int)sizeof(file)) goto complete;
  ct_log.descriptor = open(file, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
  if (ct_log.descriptor < 0) goto complete;
  if (ct_log.descriptor <= STDERR_FILENO) {
    const int duplicate = fcntl(ct_log.descriptor, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
    (void)close(ct_log.descriptor);
    ct_log.descriptor = duplicate;
    if (duplicate < 0) {
      (void)unlink(file);
      goto complete;
    }
  }
  /* Locks protect retention only; unsupported locking must not disable writes. */
#ifdef CT_STORAGE_TIMEOUT_TEST_SEAM
  if (getenv("CT_TEST_STARTUP_LOG_NO_LOCK") == NULL)
#endif
    ct_log.retention_locked = flock(ct_log.descriptor, LOCK_EX | LOCK_NB) == 0;
  ct_log.owner = getpid();
  ct_log.details = details != NULL && strcmp(details, "1") == 0;
  (void)snprintf(ct_log.generation, sizeof(ct_log.generation), "%s", strrchr(generation, '/') + 1);
  (void)snprintf(ct_log.operation, sizeof(ct_log.operation), "%s", ct_log_code(operation));
  if (gethostname(ct_log.hostname, sizeof(ct_log.hostname) - 1U) != 0)
    (void)snprintf(ct_log.hostname, sizeof(ct_log.hostname), "unknown");
  ct_startup_log_event("startup", "begin", 0, 0, NULL, NULL);
  ct_log_prune(root);
complete:
  if (generation_created && ct_log.descriptor < 0) (void)rmdir(generation);
  if (attempted && ct_log.descriptor < 0) ct_log_warning();
  errno = saved_errno;
}

struct ct_log_event {
  const char *stage, *event, *reason, *path;
  int result, error;
};

static void ct_log_event(void *context)
{
  const struct ct_log_event *arguments = context;
  const char *stage = arguments->stage, *event = arguments->event;
  const char *reason = arguments->reason, *path = arguments->path;
  int result = arguments->result, error = arguments->error;
  const int saved_errno = errno;
  char escaped[CT_LOG_PATH * 6U + 1U], host[256U * 6U + 1U], line[CT_LOG_LINE];
  struct timespec wall, monotonic;
  long long elapsed;
  int length;
  size_t used = 0U;
  int truncation = 0;
  int include_path;
  if (ct_log.descriptor < 0 || ct_log.owner != getpid() || ct_log.truncated) goto complete;
  if (clock_gettime(CLOCK_REALTIME, &wall) != 0 ||
      clock_gettime(CLOCK_MONOTONIC, &monotonic) != 0) goto complete;
  if (ct_log.bytes + CT_LOG_LINE + CT_LOG_TRUNCATION_RESERVE > CT_STARTUP_LOG_MAX_BYTES) {
    event = "truncated"; stage = "startup"; reason = "size-limit";
    result = 0; error = 0; path = NULL; truncation = 1;
  }
  include_path = ct_log.details && path != NULL;
  (void)ct_log_escape(host, ct_log.hostname, 255U);
  elapsed = ((long long)monotonic.tv_sec - (long long)ct_log.start.tv_sec) * 1000000000LL +
            monotonic.tv_nsec - ct_log.start.tv_nsec;
  (void)ct_log_escape(escaped, include_path ? path : "", CT_LOG_PATH);
  length = snprintf(line, sizeof(line),
      "{\"schema\":1,\"generation\":\"%s\",\"retention_locked\":%s,\"hostname\":\"%s\",\"pid\":%lu,"
      "\"build\":\"%s\",\"sequence\":%lu,\"wall_seconds\":%lld,\"wall_nanoseconds\":%ld,"
      "\"elapsed_ns\":%lld,\"operation\":\"%s\",\"stage\":\"%s\",\"event\":\"%s\","
      "\"result\":%d,\"errno\":%d,\"reason\":\"%s\"%s%s%s%s}\n",
       ct_log.generation, ct_log.retention_locked ? "true" : "false",
       host, (unsigned long)ct_log.owner, CT_BUILD_IDENTITY,
      ++ct_log.sequence, (long long)wall.tv_sec, wall.tv_nsec, elapsed,
      ct_log.operation, ct_log_code(stage), ct_log_code(event), result, error,
       ct_log_code(reason), include_path ? ",\"path\":\"" : "",
       include_path ? escaped : "", include_path ? "\"" : "",
       include_path && strnlen(path, CT_LOG_PATH + 1U) > CT_LOG_PATH ? ",\"path_truncated\":true" : "");
  if (length < 0 || (size_t)length >= sizeof(line)) {
    ct_log_close(); ct_log_warning(); goto complete;
  }
  while (used < (size_t)length) {
    const ssize_t written = ct_log_safe_write(ct_log.descriptor, line + used, (size_t)length - used, 1);
    if (written < 0 && errno == EINTR) continue;
    if (written <= 0) { ct_log_close(); ct_log_warning(); goto complete; }
    used += (size_t)written;
  }
  ct_log.bytes += used;
  ct_log.truncated = truncation;
complete:
  errno = saved_errno;
}

static void ct_log_end(void *context)
{
  const int result = *(const int *)context;
  const int saved_errno = errno;
  if (ct_log.owner == getpid()) {
    ct_startup_log_event("startup", "end", result, 0, "returned", NULL);
    ct_log_close();
  }
  errno = saved_errno;
}

void ct_startup_log_begin(const char *operation)
{
  ct_storage_timeout_diagnostic_call(ct_log_begin, (void *)operation);
}

void ct_startup_log_event(const char *stage, const char *event, int result,
                          int error, const char *reason, const char *path)
{
  struct ct_log_event arguments = {stage, event, reason, path, result, error};
  if (ct_log.descriptor < 0 || ct_log.owner != getpid() || ct_log.truncated) return;
  ct_storage_timeout_diagnostic_call(ct_log_event, &arguments);
}

void ct_startup_log_end(int result)
{
  ct_storage_timeout_diagnostic_call(ct_log_end, &result);
}
