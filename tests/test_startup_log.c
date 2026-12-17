/* SPDX-License-Identifier: Apache-2.0 OR MIT */
#include "startup_log.h"
#include "storage_timeout.h"
#include "process.h"
#include "yyjson.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define CHECK(expression) do { if (!(expression)) { \
  (void)fprintf(stderr, "line %d: %s\n", __LINE__, #expression); return 1; \
} } while (0)

static int generations(const char *root, char *last, size_t capacity)
{
  DIR *directory = opendir(root);
  struct dirent *entry;
  int count = 0;
  if (last != NULL) last[0] = '\0';
  if (directory == NULL) return 0;
  while ((entry = readdir(directory)) != NULL) {
    if (strncmp(entry->d_name, "ct-v1-", 6U) != 0) continue;
    ++count;
    if (last != NULL) {
      char candidate[8192];
      (void)snprintf(candidate, sizeof(candidate), "%s/%s/events.jsonl", root, entry->d_name);
      if (strcmp(candidate, last) > 0) (void)snprintf(last, capacity, "%s", candidate);
    }
  }
  (void)closedir(directory);
  return count;
}

static int validate(const char *file, int details, int truncated)
{
  FILE *stream = fopen(file, "r");
  char *line = NULL;
  size_t capacity = 0U;
  unsigned long sequence = 0U;
  uint64_t owner = 0U, elapsed = 0U;
  char generation[128] = "";
  int found_path = 0, found_truncation = 0;
  if (stream == NULL) return 1;
  while (getline(&line, &capacity, stream) >= 0) {
    yyjson_doc *document = yyjson_read(line, strlen(line), 0);
    yyjson_val *root;
    if (document == NULL) { free(line); (void)fclose(stream); return 1; }
    root = yyjson_doc_get_root(document);
    if (yyjson_get_uint(yyjson_obj_get(root, "schema")) != 1U ||
        yyjson_get_uint(yyjson_obj_get(root, "sequence")) != ++sequence) return 1;
    if (sequence == 1U) {
      owner = yyjson_get_uint(yyjson_obj_get(root, "pid"));
      (void)snprintf(generation, sizeof(generation), "%s",
                     yyjson_get_str(yyjson_obj_get(root, "generation")));
    }
    if (owner == 0U || yyjson_get_uint(yyjson_obj_get(root, "pid")) != owner ||
        strcmp(yyjson_get_str(yyjson_obj_get(root, "generation")), generation) != 0 ||
        !yyjson_is_str(yyjson_obj_get(root, "hostname")) ||
        strlen(yyjson_get_str(yyjson_obj_get(root, "build"))) != 40U ||
        yyjson_get_uint(yyjson_obj_get(root, "elapsed_ns")) < elapsed) return 1;
    elapsed = yyjson_get_uint(yyjson_obj_get(root, "elapsed_ns"));
    if (yyjson_obj_get(root, "path") != NULL) {
      const char *path = yyjson_get_str(yyjson_obj_get(root, "path"));
      if (path == NULL || strcmp(path, "/private/quote\"\\\n\303\277") != 0) return 1;
      found_path = 1;
    }
    if (strcmp(yyjson_get_str(yyjson_obj_get(root, "event")), "truncated") == 0) found_truncation = 1;
    yyjson_doc_free(document);
  }
  free(line);
  if (fclose(stream) != 0 || sequence < 2U) return 1;
  return found_path != details || found_truncation != truncated;
}

static int boundary_closed(const char *root)
{
  char file[8192], buffer[8192];
  char *command[] = {"/proc/self/exe", "--sentinel", NULL};
  int results[2];
  unsigned int mask;
  size_t index;
  for (mask = 4U; mask < 8U; ++mask) {
    for (index = 0U; index < 2U; ++index) {
      const pid_t child = fork();
      int status;
      CHECK(child >= 0);
      if (child == 0) {
        int result, closed;
        int descriptor;
        if (setenv("CT_STARTUP_LOG", index == 0U ? "0" : "1", 1) != 0) _exit(1);
        for (descriptor = 0; descriptor <= STDERR_FILENO; ++descriptor)
          if ((mask & (1U << (unsigned int)descriptor)) != 0U && close(descriptor) != 0) _exit(1);
        ct_startup_log_begin("instance-exec");
        closed = 1;
        for (descriptor = 0; descriptor <= STDERR_FILENO; ++descriptor)
          if ((mask & (1U << (unsigned int)descriptor)) != 0U &&
              !(fcntl(descriptor, F_GETFD) < 0 && errno == EBADF)) closed = 0;
        result = ct_process_run_operation_stdout_to_stderr(command, "instance-start");
        ct_startup_log_end(result);
        if (!closed || fcntl(STDERR_FILENO, F_GETFD) >= 0 || errno != EBADF) _exit(1);
        _exit(result);
      }
      CHECK(waitpid(child, &status, 0) == child && WIFEXITED(status));
      results[index] = WEXITSTATUS(status);
    }
    CHECK(generations(root, file, sizeof(file)) == (int)(mask - 3U));
    {
      FILE *stream = fopen(file, "r");
      size_t length;
      CHECK(stream != NULL);
      length = fread(buffer, 1U, sizeof(buffer) - 1U, stream);
      buffer[length] = '\0';
      CHECK(fclose(stream) == 0 && strstr(buffer, "RAW-BACKEND-SENTINEL") == NULL);
    }
    CHECK(results[0] == results[1] && results[0] != 1);
    CHECK(validate(file, 0, 0) == 0);
  }
  {
    const pid_t child = fork();
    int status;
    CHECK(child >= 0);
    if (child == 0) {
      const struct rlimit limit = {3U, 3U};
      if (close(STDERR_FILENO) != 0 || setrlimit(RLIMIT_NOFILE, &limit) != 0) _exit(1);
      errno = EIO;
      ct_startup_log_begin("exec");
      ct_startup_log_end(23);
      if (errno != EIO || fcntl(STDERR_FILENO, F_GETFD) >= 0 || errno != EBADF) _exit(1);
      _exit(0);
    }
    CHECK(waitpid(child, &status, 0) == child && status == 0);
    CHECK(generations(root, NULL, 0U) == 4);
  }
  return 0;
}

static volatile sig_atomic_t size_signals;

static void size_signal(int signal_number)
{
  (void)signal_number;
  ++size_signals;
}

static int boundary_fsize(const char *work)
{
  size_t limit_index, mode;
  for (limit_index = 0U; limit_index < 2U; ++limit_index) {
    for (mode = 0U; mode < 5U; ++mode) {
      const pid_t child = fork();
      int status;
      CHECK(child >= 0);
      if (child == 0) {
        const struct rlimit limit = {limit_index == 0U ? 0U : 32U, RLIM_INFINITY};
        struct rlimit after_limit;
        sigset_t blocked, before, after, pending;
        struct sigaction action = {0}, current;
        char *command[] = {"/proc/self/exe", "--payload-status", NULL};
        char warning_file[8192];
        int warning_fd;
        int result;
        action.sa_handler = mode == 3U ? size_signal : mode == 4U ? SIG_IGN : SIG_DFL;
        (void)snprintf(warning_file, sizeof(warning_file), "%s/warning-%zu-%zu", work, limit_index, mode);
        warning_fd = open(warning_file, O_WRONLY | O_CREAT | O_EXCL, 0600);
        if (warning_fd < 0 || ftruncate(warning_fd, 32) != 0 ||
            lseek(warning_fd, 32, SEEK_SET) != 32 ||
            dup2(warning_fd, STDERR_FILENO) < 0 || close(warning_fd) != 0) _exit(1);
        if (sigemptyset(&action.sa_mask) != 0 || sigaction(SIGXFSZ, &action, NULL) != 0 ||
            sigemptyset(&blocked) != 0 || sigaddset(&blocked, SIGXFSZ) != 0 ||
            sigprocmask(mode == 1U || mode == 2U ? SIG_BLOCK : SIG_UNBLOCK, &blocked, NULL) != 0 ||
            (mode == 2U && raise(SIGXFSZ) != 0) ||
            sigprocmask(SIG_BLOCK, NULL, &before) != 0 ||
            setrlimit(RLIMIT_FSIZE, &limit) != 0) _exit(1);
        errno = EBUSY;
        ct_startup_log_begin("exec");
        if (errno != EBUSY) _exit(1);
        ct_startup_log_event("dispatch", "about-to-exec", 0, 0, NULL, NULL);
        ct_startup_log_end(23);
        if (errno != EBUSY || sigpending(&pending) != 0 ||
            sigismember(&pending, SIGXFSZ) != (mode == 2U) ||
            sigprocmask(SIG_BLOCK, NULL, &after) != 0 ||
            sigismember(&before, SIGXFSZ) != sigismember(&after, SIGXFSZ) ||
            sigaction(SIGXFSZ, NULL, &current) != 0 || current.sa_handler != action.sa_handler ||
            getrlimit(RLIMIT_FSIZE, &after_limit) != 0 ||
            after_limit.rlim_cur != limit.rlim_cur || after_limit.rlim_max != limit.rlim_max ||
            size_signals != 0) _exit(1);
        result = ct_process_run_operation(command, "probe");
        _exit(result);
      }
      CHECK(waitpid(child, &status, 0) == child);
      CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 23);
    }
  }
  return 0;
}

static int delayed_diagnostic(void *context)
{
  struct stat status;
  (void)context;
  ct_startup_log_event("layout", "begin", 0, 0, NULL, NULL);
  return stat("/", &status);
}

static int slow_layout(void *context)
{
  const int descriptor = *(const int *)context;
  char byte;
  ct_startup_log_event("layout", "begin", 0, 0, NULL, NULL);
  return (int)read(descriptor, &byte, 1U);
}

static int compound_budget(void *context)
{
  struct timespec before = {0, 70000000L}, after = {0, 70000000L};
  (void)context;
  (void)nanosleep(&before, NULL);
  ct_startup_log_event("layout", "begin", 0, 0, NULL, NULL);
  (void)nanosleep(&after, NULL);
  return 0;
}

static int diagnostic_lifecycle(void *context)
{
  (void)context;
  ct_startup_log_begin("host-exec");
  ct_startup_log_end(0);
  return 0;
}

static int boundary_timer(void)
{
  int descriptors[2];
  CHECK(setenv("CT_RUNTIME_STORAGE_TIMEOUT", "0.05", 1) == 0);
  ct_startup_log_begin("host-exec");
  CHECK(setenv("CT_TEST_STARTUP_LOG_DELAY_MS", "150", 1) == 0);
  CHECK(ct_storage_timeout_call(delayed_diagnostic, NULL) == 0);
  CHECK(pipe(descriptors) == 0);
  CHECK(ct_storage_timeout_call(slow_layout, &descriptors[0]) == -1 && errno == ETIMEDOUT);
  CHECK(close(descriptors[0]) == 0 && close(descriptors[1]) == 0);
  CHECK(setenv("CT_RUNTIME_STORAGE_TIMEOUT", "0.1", 1) == 0);
  CHECK(ct_storage_timeout_call(compound_budget, NULL) == -1 && errno == ETIMEDOUT);
  CHECK(ct_storage_timeout_call(diagnostic_lifecycle, NULL) == 0);
  CHECK(setenv("XDG_DATA_HOME", "/dev/null/no-directory", 1) == 0);
  CHECK(ct_storage_timeout_call(diagnostic_lifecycle, NULL) == 0);
  CHECK(unsetenv("CT_TEST_STARTUP_LOG_DELAY_MS") == 0);
  ct_startup_log_end(0);
  return 0;
}

static int boundary_fault(const char *root)
{
  static const char warning[] =
      "container-tools: startup logging unavailable; continuing without startup logs\n";
  const char *faults[] = {"partial-eio", "partial-enospc", "zero", "eintr"};
  size_t index;
  for (index = 0U; index < sizeof(faults) / sizeof(faults[0]); ++index) {
    char file[8192], buffer[1024];
    struct stat before, after;
    int descriptors[2], saved_stderr, result;
    char *command[] = {"/proc/self/exe", "--payload-status", NULL};
    ssize_t length;
    CHECK(pipe(descriptors) == 0 && (saved_stderr = dup(STDERR_FILENO)) >= 0);
    CHECK(dup2(descriptors[1], STDERR_FILENO) >= 0 && close(descriptors[1]) == 0);
    ct_startup_log_begin("exec");
    CHECK(generations(root, file, sizeof(file)) > 0 && stat(file, &before) == 0);
    CHECK(setenv("CT_TEST_STARTUP_LOG_WRITE", faults[index], 1) == 0);
    errno = EBUSY;
    ct_startup_log_event("fault", "injected", 0, 0, NULL, NULL);
    CHECK(errno == EBUSY && stat(file, &after) == 0);
    if (index < 3U) CHECK(after.st_size == before.st_size + (index < 2U ? 7 : 0));
    else CHECK(after.st_size > before.st_size);
    CHECK(unsetenv("CT_TEST_STARTUP_LOG_WRITE") == 0);
    errno = EIO;
    ct_startup_log_event("fault", "subsequent", 0, 0, NULL, NULL);
    ct_startup_log_end(23);
    ct_startup_log_end(23);
    CHECK(errno == EIO);
    if (index != 3U) CHECK(stat(file, &before) == 0 && before.st_size == after.st_size);
    else CHECK(validate(file, 0, 0) == 0);
    result = ct_process_run_operation(command, "probe");
    CHECK(result == 23);
    CHECK(dup2(saved_stderr, STDERR_FILENO) >= 0 && close(saved_stderr) == 0);
    length = read(descriptors[0], buffer, sizeof(buffer) - 1U);
    CHECK(length >= 0 && close(descriptors[0]) == 0);
    buffer[length] = '\0';
    CHECK(strcmp(buffer, index == 3U ? "" : warning) == 0);
  }
  return 0;
}

int main(int argument_count, char **arguments)
{
  char work[] = "/tmp/mkchad-v1/container-tools-c11/startup-log.XXXXXX";
  char root[4096], file[8192], active[8192], unknown[16384], data[4096];
  struct stat status;
  size_t index;
  pid_t child;
  int child_status;
  if (argument_count == 3 && strcmp(arguments[1], "--check-closed") == 0)
    return fcntl(atoi(arguments[2]), F_GETFD) == -1 && errno == EBADF ? 0 : 1;
  if (argument_count == 2 && strcmp(arguments[1], "--sentinel") == 0) {
    (void)write(STDOUT_FILENO, "RAW-BACKEND-SENTINEL\n", 21U);
    return 23;
  }
  if (argument_count == 2 && strcmp(arguments[1], "--payload-status") == 0) return 23;
  if (argument_count >= 5 && strcmp(arguments[1], "--expect-signal") == 0) {
    child = fork();
    CHECK(child >= 0);
    if (child == 0) {
      execv(arguments[3], arguments + 3);
      _exit(125);
    }
    CHECK(waitpid(child, &child_status, 0) == child);
    CHECK(WIFSIGNALED(child_status) && WTERMSIG(child_status) == atoi(arguments[2]));
    return 0;
  }
  CHECK(mkdtemp(work) != NULL);
  CHECK(unsetenv("CT_DRY_RUN") == 0);
  CHECK(setenv("HOME", work, 1) == 0);
  CHECK(snprintf(root, sizeof(root), "%s/container_tools/startup_logs", work) < (int)sizeof(root));
  CHECK(setenv("XDG_DATA_HOME", work, 1) == 0);
  if (argument_count == 3 && strcmp(arguments[1], "--boundary") == 0) {
    CHECK(setenv("CT_STARTUP_LOG", "1", 1) == 0);
    if (strcmp(arguments[2], "closed") == 0) return boundary_closed(root);
    if (strcmp(arguments[2], "fsize") == 0) return boundary_fsize(work);
    if (strcmp(arguments[2], "timer") == 0) return boundary_timer();
    if (strcmp(arguments[2], "fault") == 0) return boundary_fault(root);
    return 1;
  }
  CHECK(setenv("CT_STARTUP_LOG", "0", 1) == 0);
  errno = EBUSY;
  ct_startup_log_begin("exec");
  CHECK(errno == EBUSY && generations(root, NULL, 0U) == 0);
  CHECK(unsetenv("CT_STARTUP_LOG") == 0);
  errno = EBUSY;
  ct_startup_log_begin("exec");
  CHECK(errno == EBUSY && generations(root, file, sizeof(file)) == 1);
  CHECK(stat(file, &status) == 0 && (status.st_mode & 0777) == 0600);
  CHECK(stat(root, &status) == 0 && (status.st_mode & 0777) == 0700);
  errno = EIO;
  ct_startup_log_event("projection", "begin", 0, 0, "scan", "/private/quote\"\\\n\377");
  CHECK(errno == EIO);
  ct_startup_log_event("projection", "end", 7, EINVAL, "credential=value\n", NULL);
  child = fork();
  CHECK(child >= 0);
  if (child == 0) {
    ct_startup_log_event("child", "forbidden", 0, 0, NULL, NULL);
    ct_startup_log_end(99);
    _exit(0);
  }
  CHECK(waitpid(child, &child_status, 0) == child && child_status == 0);
  errno = EIO;
  ct_startup_log_end(17);
  CHECK(errno == EIO);
  CHECK(validate(file, 0, 0) == 0);
  CHECK(snprintf(unknown, sizeof(unknown), "%s.note", file) < (int)sizeof(unknown));
  {
    const int descriptor = open(unknown, O_CREAT | O_EXCL | O_WRONLY, 0600);
    CHECK(descriptor >= 0 && close(descriptor) == 0);
  }
  {
    FILE *stream = fopen(file, "r");
    char buffer[8192];
    size_t bytes;
    CHECK(stream != NULL);
    bytes = fread(buffer, 1U, sizeof(buffer) - 1U, stream);
    buffer[bytes] = '\0';
    CHECK(fclose(stream) == 0 && strstr(buffer, "private") == NULL &&
          strstr(buffer, "forbidden") == NULL && strstr(buffer, "credential") == NULL &&
          strstr(buffer, "invalid-code") != NULL && strstr(buffer, "\"result\":17") != NULL);
  }
  CHECK(setenv("CT_STARTUP_LOG_DETAILS", "1", 1) == 0);
  ct_startup_log_begin("shell");
  CHECK(generations(root, file, sizeof(file)) == 2);
  /* Every recorder descriptor is private and close-on-exec. */
  {
    DIR *directory = opendir("/proc/self/fd");
    struct dirent *entry;
    CHECK(directory != NULL);
    while ((entry = readdir(directory)) != NULL) {
      char candidate[8192], target[8192];
      ssize_t length;
      (void)snprintf(candidate, sizeof(candidate), "/proc/self/fd/%s", entry->d_name);
      length = readlink(candidate, target, sizeof(target) - 1U);
      if (length < 0) continue;
      target[length] = '\0';
      if (strstr(target, "/events.jsonl") != NULL) {
        char descriptor[32];
        CHECK((fcntl(atoi(entry->d_name), F_GETFD) & FD_CLOEXEC) != 0);
        (void)snprintf(descriptor, sizeof(descriptor), "%d", atoi(entry->d_name));
        child = fork();
        CHECK(child >= 0);
        if (child == 0) {
          execl("/proc/self/exe", "test_startup_log", "--check-closed", descriptor, (char *)NULL);
          _exit(1);
        }
        CHECK(waitpid(child, &child_status, 0) == child && child_status == 0);
      }
    }
    CHECK(closedir(directory) == 0);
  }
  for (index = 0U; index < 3000U; ++index)
    ct_startup_log_event("projection", "begin", 0, 0, "scan", "/private/quote\"\\\n\377");
  ct_startup_log_end(0);
  CHECK(stat(file, &status) == 0 && status.st_size <= (off_t)CT_STARTUP_LOG_MAX_BYTES);
  CHECK(validate(file, 1, 1) == 0);
  ct_startup_log_begin("exec");
  /* Keep this stream active while other processes prune. */
  CHECK(generations(root, active, sizeof(active)) == 3);
  for (index = 0U; index < 24U; ++index) {
    child = fork();
    CHECK(child >= 0);
    if (child == 0) {
      ct_startup_log_begin("host-doctor");
      ct_startup_log_end(0);
      _exit(0);
    }
    CHECK(waitpid(child, &child_status, 0) == child && child_status == 0);
  }
  ct_startup_log_event("startup", "active-survived", 0, 0, NULL, NULL);
  ct_startup_log_end(0);
  CHECK(stat(active, &status) == 0 && validate(active, 0, 0) == 0);
  CHECK(stat(unknown, &status) == 0);
  CHECK(generations(root, NULL, 0U) <= CT_STARTUP_LOG_KEEP + 2);
  {
    pid_t writers[6];
    int ready[2], release[2];
    char byte;
    CHECK(pipe(ready) == 0 && pipe(release) == 0);
    for (index = 0U; index < 6U; ++index) {
      writers[index] = fork();
      CHECK(writers[index] >= 0);
      if (writers[index] == 0) {
        ct_startup_log_begin("host-doctor");
        if (write(ready[1], "R", 1U) != 1 || read(release[0], &byte, 1U) != 1) _exit(1);
        ct_startup_log_event("concurrency", "end", 0, 0, NULL, NULL);
        ct_startup_log_end(0);
        _exit(0);
      }
    }
    for (index = 0U; index < 6U; ++index) CHECK(read(ready[0], &byte, 1U) == 1);
    for (index = 0U; index < 20U; ++index) {
      ct_startup_log_begin("exec");
      ct_startup_log_end(0);
    }
    CHECK(write(release[1], "RRRRRR", 6U) == 6);
    for (index = 0U; index < 6U; ++index) {
      CHECK(waitpid(writers[index], &child_status, 0) == writers[index] && child_status == 0);
    }
    CHECK(close(ready[0]) == 0 && close(ready[1]) == 0 &&
          close(release[0]) == 0 && close(release[1]) == 0);
    {
      DIR *directory = opendir(root);
      struct dirent *entry;
      int concurrent = 0;
      CHECK(directory != NULL);
      while ((entry = readdir(directory)) != NULL) {
        FILE *stream;
        char buffer[4096];
        size_t length;
        if (strncmp(entry->d_name, "ct-v1-", 6U) != 0) continue;
        (void)snprintf(file, sizeof(file), "%s/%s/events.jsonl", root, entry->d_name);
        stream = fopen(file, "r");
        CHECK(stream != NULL);
        length = fread(buffer, 1U, sizeof(buffer) - 1U, stream);
        buffer[length] = '\0';
        CHECK(fclose(stream) == 0);
        if (strstr(buffer, "\"stage\":\"concurrency\"") != NULL) {
          ++concurrent;
          CHECK(validate(file, 0, 0) == 0);
        }
      }
      CHECK(closedir(directory) == 0 && concurrent == 6);
    }
  }
  {
    char path[5000];
    FILE *stream;
    char *line = NULL;
    size_t capacity = 0U;
    int truncated = 0, long_path = 0;
    memset(path, 255, sizeof(path) - 1U);
    path[sizeof(path) - 1U] = '\0';
    ct_startup_log_begin("exec");
    CHECK(generations(root, file, sizeof(file)) > 0);
    for (index = 0U; index < 100U; ++index)
      ct_startup_log_event("projection", "begin", 0, 0, "scan", path);
    ct_startup_log_end(0);
    CHECK(stat(file, &status) == 0 && status.st_size <= (off_t)CT_STARTUP_LOG_MAX_BYTES);
    stream = fopen(file, "r");
    CHECK(stream != NULL);
    while (getline(&line, &capacity, stream) >= 0) {
      yyjson_doc *document = yyjson_read(line, strlen(line), 0);
      CHECK(document != NULL);
      if (yyjson_get_bool(yyjson_obj_get(yyjson_doc_get_root(document), "path_truncated"))) long_path = 1;
      if (strstr(line, "\"event\":\"truncated\"") != NULL) ++truncated;
      yyjson_doc_free(document);
    }
    free(line);
    CHECK(fclose(stream) == 0 && long_path && truncated == 1);
  }
  {
    char many[4096], many_root[8192];
    CHECK(snprintf(many, sizeof(many), "%s/backlog", work) < (int)sizeof(many));
    CHECK(setenv("XDG_DATA_HOME", many, 1) == 0);
    ct_startup_log_begin("exec");
    ct_startup_log_end(0);
    CHECK(snprintf(many_root, sizeof(many_root), "%s/container_tools/startup_logs", many) < (int)sizeof(many_root));
    for (index = 0U; index < 270U; ++index) {
      char name[128], directory[16384], candidate[32768];
      FILE *stream;
      (void)snprintf(name, sizeof(name), "ct-v1-%020u-%010u-%lu-ABC123", 1U, 0U, (unsigned long)index + 1U);
      (void)snprintf(directory, sizeof(directory), "%s/%s", many_root, name);
      CHECK(mkdir(directory, 0700) == 0);
      (void)snprintf(candidate, sizeof(candidate), "%s/events.jsonl", directory);
      {
        const int descriptor = open(candidate, O_WRONLY | O_CREAT | O_EXCL, 0600);
        CHECK(descriptor >= 0);
        stream = fdopen(descriptor, "w");
      }
      CHECK(stream != NULL && fprintf(stream, "{\"schema\":1,\"generation\":\"%s\",\"retention_locked\":true,\"event\":\"fixture\"}\n", name) > 0 &&
            fclose(stream) == 0);
    }
    for (index = 0U; index < 3U; ++index) {
      ct_startup_log_begin("exec");
      ct_startup_log_end(0);
    }
    CHECK(generations(many_root, NULL, 0U) <= CT_STARTUP_LOG_KEEP);
    CHECK(setenv("XDG_DATA_HOME", work, 1) == 0);
  }
  (void)snprintf(active, sizeof(active), "%s", file);
  CHECK(setenv("XDG_DATA_HOME", "relative", 1) == 0);
  ct_startup_log_begin("exec");
  ct_startup_log_end(0);
  CHECK(generations(root, file, sizeof(file)) > 0 && strcmp(file, active) == 0);
  CHECK(setenv("XDG_DATA_HOME", "/dev/null/no-directory", 1) == 0);
  ct_startup_log_begin("exec");
  ct_startup_log_end(0);
  CHECK(snprintf(data, sizeof(data), "%s/readonly", work) < (int)sizeof(data) && mkdir(data, 0500) == 0);
  CHECK(setenv("XDG_DATA_HOME", data, 1) == 0);
  errno = EIO;
  ct_startup_log_begin("exec");
  CHECK(errno == EIO);
  ct_startup_log_end(0);
  if (geteuid() != 0U) {
    CHECK(snprintf(unknown, sizeof(unknown), "%s/container_tools", data) < (int)sizeof(unknown));
    CHECK(lstat(unknown, &status) != 0 && errno == ENOENT);
  }
  CHECK(chmod(data, 0700) == 0);
  CHECK(snprintf(data, sizeof(data), "%s/symlink", work) < (int)sizeof(data) &&
        mkdir(data, 0700) == 0 &&
        snprintf(unknown, sizeof(unknown), "%s/container_tools", data) < (int)sizeof(unknown) &&
        symlink(work, unknown) == 0 && setenv("XDG_DATA_HOME", data, 1) == 0);
  ct_startup_log_begin("exec");
  ct_startup_log_end(0);
  CHECK(snprintf(unknown, sizeof(unknown), "%s/startup_logs", work) < (int)sizeof(unknown));
  CHECK(generations(unknown, NULL, 0U) == 1);
  CHECK(generations(root, active, sizeof(active)) > 0);
  CHECK(setenv("XDG_DATA_HOME", work, 1) == 0 && chmod(root, 0755) == 0);
  ct_startup_log_begin("exec");
  ct_startup_log_end(0);
  CHECK(generations(root, file, sizeof(file)) > 0 && strcmp(file, active) != 0);
  CHECK(stat(root, &status) == 0 && (status.st_mode & 0777) == 0755);
  CHECK(chmod(root, 0700) == 0);
  CHECK(setenv("XDG_DATA_HOME", "", 1) == 0);
  ct_startup_log_begin("exec");
  ct_startup_log_end(0);
  CHECK(unsetenv("XDG_DATA_HOME") == 0 && setenv("HOME", work, 1) == 0);
  ct_startup_log_begin("instance-identity");
  ct_startup_log_end(0);
  CHECK(snprintf(data, sizeof(data), "%s/.local/share/container_tools/startup_logs", work) < (int)sizeof(data));
  CHECK(generations(data, NULL, 0U) == 2);
  {
    char unlocked[8192];
    CHECK(setenv("XDG_DATA_HOME", work, 1) == 0 &&
          setenv("CT_TEST_STARTUP_LOG_NO_LOCK", "1", 1) == 0);
    ct_startup_log_begin("exec");
    CHECK(generations(root, unlocked, sizeof(unlocked)) > 0);
    ct_startup_log_end(0);
    CHECK(unsetenv("CT_TEST_STARTUP_LOG_NO_LOCK") == 0);
    for (index = 0U; index < 20U; ++index) {
      ct_startup_log_begin("exec");
      ct_startup_log_end(0);
    }
    CHECK(stat(unlocked, &status) == 0 && validate(unlocked, 0, 0) == 0);
  }
  child = fork();
  CHECK(child >= 0);
  if (child == 0) {
    int descriptors[2];
    if (pipe(descriptors) != 0 || close(descriptors[0]) != 0 ||
        dup2(descriptors[1], STDERR_FILENO) < 0 ||
        close(descriptors[1]) != 0 ||
        setenv("XDG_DATA_HOME", "/dev/null/no-directory", 1) != 0) _exit(1);
    errno = EBUSY;
    ct_startup_log_begin("exec");
    if (errno != EBUSY) _exit(1);
    ct_startup_log_end(23);
    _exit(0);
  }
  CHECK(waitpid(child, &child_status, 0) == child && child_status == 0);
  CHECK(snprintf(data, sizeof(data), "%s/open-failure", work) < (int)sizeof(data));
  child = fork();
  CHECK(child >= 0);
  if (child == 0) {
    const struct rlimit limit = {3U, 3U};
    if (setenv("XDG_DATA_HOME", data, 1) != 0 ||
        setrlimit(RLIMIT_NOFILE, &limit) != 0) _exit(1);
    ct_startup_log_begin("exec");
    ct_startup_log_end(0);
    _exit(0);
  }
  CHECK(waitpid(child, &child_status, 0) == child && child_status == 0);
  CHECK(snprintf(unknown, sizeof(unknown), "%s/container_tools/startup_logs", data) < (int)sizeof(unknown));
  CHECK(stat(unknown, &status) == 0 && generations(unknown, NULL, 0U) == 0);
  return 0;
}
