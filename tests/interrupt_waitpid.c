#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <sys/types.h>
#include <sys/wait.h>

pid_t __real_waitpid(pid_t pid, int *status, int options);
pid_t __wrap_waitpid(pid_t pid, int *status, int options);

pid_t __wrap_waitpid(pid_t pid, int *status, int options) {
  static pid_t interrupted_pid = -1;
  if (interrupted_pid != pid) {
    interrupted_pid = pid;
    errno = EINTR;
    return -1;
  }
  return __real_waitpid(pid, status, options);
}
