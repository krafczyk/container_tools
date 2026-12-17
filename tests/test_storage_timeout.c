/* SPDX-License-Identifier: Apache-2.0 OR MIT */
#include "storage_timeout.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

static int timeout_compound(void *context)
{
  (void)context;
  return 42;
}

static int diagnostic_calls;
static int diagnostic_bad_mask;

static void diagnostic(void *context)
{
  sigset_t current;
  const sigset_t *expected = context;
  const struct timespec delay = {0, 150000000L};
  ++diagnostic_calls;
  if (sigprocmask(SIG_BLOCK, NULL, &current) != 0 ||
      sigismember(&current, SIGALRM) != sigismember(expected, SIGALRM) ||
      sigismember(&current, SIGUSR1) != sigismember(expected, SIGUSR1))
    diagnostic_bad_mask = 1;
  (void)nanosleep(&delay, NULL);
}

static int guarded_compound(void *context)
{
  const int mode = *(const int *)context;
  sigset_t mask, signal_set, pending;
  if (sigemptyset(&signal_set) != 0 || sigaddset(&signal_set, SIGUSR1) != 0 ||
      sigprocmask(SIG_BLOCK, &signal_set, NULL) != 0 || raise(SIGUSR1) != 0) return -2;
  if (mode == 1) {
    if (sigaddset(&signal_set, SIGALRM) != 0 ||
        sigprocmask(SIG_BLOCK, &signal_set, NULL) != 0 || raise(SIGALRM) != 0) return -2;
  } else if (mode == 2) {
    const struct timespec delay = {0, 150000000L};
    (void)nanosleep(&delay, NULL);
  }
  if (sigprocmask(SIG_BLOCK, NULL, &mask) != 0) return -2;
  errno = EIO;
  ct_storage_timeout_diagnostic_call(diagnostic, &mask);
  if (errno != EIO || sigpending(&pending) != 0 ||
      sigismember(&pending, SIGUSR1) != 1 ||
      (mode == 1 && sigismember(&pending, SIGALRM) != 1)) return -2;
  return 42;
}

static int test_diagnostic_guard(void)
{
  struct sigaction previous, action = {0}, after;
  sigset_t previous_mask, original_mask, mask, pending;
  struct itimerval timer;
  const struct timespec immediate = {0, 0};
  int mode;
  action.sa_handler = SIG_IGN;
  if (sigemptyset(&action.sa_mask) != 0 || sigaction(SIGALRM, &action, &previous) != 0 ||
      sigemptyset(&mask) != 0 || sigaddset(&mask, SIGUSR1) != 0 ||
      sigprocmask(SIG_BLOCK, &mask, &original_mask) != 0 ||
      sigprocmask(SIG_BLOCK, NULL, &previous_mask) != 0 ||
      setenv("CT_RUNTIME_STORAGE_TIMEOUT", "0.05", 1) != 0) return 1;
  for (mode = 0; mode < 4; ++mode) {
    int result;
    diagnostic_calls = 0;
    if (mode == 3 && setenv("CT_TEST_STORAGE_DIAGNOSTIC_GUARD_FAIL", "1", 1) != 0) return 1;
    result = ct_storage_timeout_call(guarded_compound, &mode);
    if (result != (mode == 1 || mode == 2 ? -1 : 42) ||
        (result == -1 && errno != ETIMEDOUT) || diagnostic_bad_mask ||
        diagnostic_calls != (mode == 3 ? 0 : 1) ||
        sigprocmask(SIG_BLOCK, NULL, &mask) != 0 ||
        sigismember(&mask, SIGALRM) != sigismember(&previous_mask, SIGALRM) ||
        sigismember(&mask, SIGUSR1) != sigismember(&previous_mask, SIGUSR1) ||
        sigaction(SIGALRM, NULL, &after) != 0 || after.sa_handler != SIG_IGN ||
        getitimer(ITIMER_REAL, &timer) != 0 || timer.it_value.tv_sec != 0 ||
        timer.it_value.tv_usec != 0) return 1;
    if (sigemptyset(&mask) != 0 || sigaddset(&mask, SIGUSR1) != 0 ||
        sigprocmask(SIG_BLOCK, &mask, NULL) != 0 || sigpending(&pending) != 0 ||
        sigismember(&pending, SIGUSR1) != 1 ||
        sigtimedwait(&mask, NULL, &immediate) != SIGUSR1 ||
        sigprocmask(SIG_SETMASK, &previous_mask, NULL) != 0) return 1;
  }
  return unsetenv("CT_TEST_STORAGE_DIAGNOSTIC_GUARD_FAIL") != 0 ||
         sigaction(SIGALRM, &previous, NULL) != 0 ||
         sigprocmask(SIG_SETMASK, &original_mask, NULL) != 0;
}

int main(void)
{
  struct stat status;
  int descriptors[2];
  char byte;

  if (setenv("CT_RUNTIME_STORAGE_TIMEOUT", "zero", 1) != 0 ||
      ct_storage_timeout_is_valid()) {
    (void)fputs("malformed storage timeout was accepted\n", stderr);
    return 1;
  }
  if (setenv("CT_RUNTIME_STORAGE_TIMEOUT", "0", 1) != 0 ||
      ct_storage_timeout_is_valid()) {
    (void)fputs("zero storage timeout was accepted\n", stderr);
    return 1;
  }
  if (setenv("CT_RUNTIME_STORAGE_TIMEOUT", "3600.000001", 1) != 0 ||
      ct_storage_timeout_is_valid()) {
    (void)fputs("storage timeout above the native cap was accepted\n", stderr);
    return 1;
  }
  if (setenv("CT_RUNTIME_STORAGE_TIMEOUT", "0.1", 1) != 0 ||
      !ct_storage_timeout_is_valid() || pipe(descriptors) != 0 ||
      ct_storage_timeout_read(descriptors[0], &byte, 1U) >= 0 || errno != ETIMEDOUT) {
    (void)fputs("storage deadline did not interrupt a blocked operation\n", stderr);
    return 1;
  }
  (void)close(descriptors[0]);
  (void)close(descriptors[1]);
  if (setenv("CT_TEST_STORAGE_TIMEOUT_FORCE", "1", 1) != 0 ||
      ct_storage_timeout_lstat("/", &status) == 0 || errno != ETIMEDOUT) {
    (void)fputs("forced storage timeout was not reported\n", stderr);
    return 1;
  }
  if (ct_storage_timeout_call(timeout_compound, NULL) >= 0 ||
      errno != ETIMEDOUT) return 1;
  (void)unsetenv("CT_TEST_STORAGE_TIMEOUT_FORCE");
  if (ct_storage_timeout_call(timeout_compound, NULL) != 42) return 1;
  if (test_diagnostic_guard() != 0) {
    (void)fputs("diagnostic guard changed timer, masks, pending signals, or errno\n", stderr);
    return 1;
  }
  return 0;
}
