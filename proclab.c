#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define MAX_CHILDREN 20
#define ZOMBIE_TIMEOUT_MS 2000
#define POLL_INTERVAL_MS 5
#define WORKER_PATH "./proclab-worker"
#define WORKER_NAME "proclab-worker"

typedef struct {
  pid_t pid;
  int expected_exit;
  int zombie_observed;
} Child;

static void print_usage(FILE *out, const char *program) {
  fprintf(out, "Usage: %s <N>\n", program);
}

static int parse_child_count(const char *text, int *count_out) {
  errno = 0;
  char *end = NULL;
  long value = strtol(text, &end, 10);

  if (errno != 0 || end == text || *end != '\0' || value < 0 ||
      value > MAX_CHILDREN) {
    return 0;
  }

  *count_out = (int)value;
  return 1;
}

// Read the executable name and state without reaping the child.
static int read_process_status(pid_t pid, char *name_out, size_t name_size,
                               char *state_out) {
  char path[64];
  int written = snprintf(path, sizeof(path), "/proc/%ld/stat", (long)pid);
  if (written < 0 || (size_t)written >= sizeof(path)) {
    return 0;
  }

  FILE *file = fopen(path, "r");
  if (file == NULL) {
    return 0;
  }

  char line[1024];
  if (fgets(line, sizeof(line), file) == NULL) {
    fclose(file);
    return 0;
  }
  fclose(file);

  // The comm field is parenthesized and may itself contain spaces or ')'.
  char *open_paren = strchr(line, '(');
  char *close_paren = strrchr(line, ')');
  if (open_paren == NULL || close_paren == NULL || close_paren <= open_paren) {
    return 0;
  }

  size_t name_length = (size_t)(close_paren - open_paren - 1);
  if (name_length >= name_size) {
    return 0;
  }

  memcpy(name_out, open_paren + 1, name_length);
  name_out[name_length] = '\0';
  return sscanf(close_paren + 1, " %c", state_out) == 1;
}

// Both success and failure paths use the same EINTR-safe reaping loop.
// Failure cleanup waits quietly; successful observation also reports statuses.
static int reap_children(const Child *children, int count, int report_status,
                         int *reaped_out) {
  int failure = 0;
  *reaped_out = 0;

  for (int i = 0; i < count; i++) {
    int status;
    pid_t waited_pid;
    do {
      waited_pid = waitpid(children[i].pid, &status, 0);
    } while (waited_pid == -1 && errno == EINTR);

    if (waited_pid == -1) {
      perror("waitpid");
      failure = 1;
      continue;
    }
    (*reaped_out)++;

    if (!report_status) {
      continue;
    }

    if (WIFEXITED(status)) {
      int actual_exit = WEXITSTATUS(status);
      printf("REAP index=%d pid=%ld exit=%d\n", i, (long)waited_pid, actual_exit);
      if (actual_exit != children[i].expected_exit) {
        fprintf(stderr,
                "Unexpected exit status for pid %ld: expected %d, got %d\n",
                (long)waited_pid, children[i].expected_exit, actual_exit);
        failure = 1;
      }
    } else if (WIFSIGNALED(status)) {
      fprintf(stderr, "Child pid %ld terminated by signal %d\n",
              (long)waited_pid, WTERMSIG(status));
      failure = 1;
    } else {
      fprintf(stderr, "Child pid %ld terminated unexpectedly\n", (long)waited_pid);
      failure = 1;
    }
  }

  return failure;
}

int main(int argc, char **argv) {
  setvbuf(stdout, NULL, _IONBF, 0);

  int child_count;
  if (argc != 2 || !parse_child_count(argv[1], &child_count)) {
    print_usage(stderr, argv[0]);
    return 1;
  }
  if (child_count == 0) {
    printf("DONE spawned=0 reaped=0\n");
    return 0;
  }

  Child *children = calloc((size_t)child_count, sizeof(*children));
  if (children == NULL) {
    perror("calloc");
    return 1;
  }

  int spawned_children = 0;
  int observation_complete = 0;
  int reaped_children = 0;
  int reap_failed;
  for (int i = 0; i < child_count; i++) {
    int expected_exit = 10 + i;
    pid_t pid = fork();
    if (pid < 0) {
      perror("fork");
      goto cleanup;
    }
    if (pid == 0) {
      char exit_text[16];
      snprintf(exit_text, sizeof(exit_text), "%d", expected_exit);
      execl(WORKER_PATH, WORKER_NAME, exit_text, (char *)NULL);
      // execl only returns on failure. Avoid flushing inherited stdio buffers.
      perror("execl");
      _exit(127);
    }

    children[i].pid = pid;
    children[i].expected_exit = expected_exit;
    spawned_children++;
    printf("SPAWN index=%d pid=%ld expected_exit=%d\n",
           i, (long)pid, expected_exit);
  }

  // Deliberately postpone waitpid until every worker has been observed as Z.
  int zombie_count = 0;
  struct timespec start_time;
  if (clock_gettime(CLOCK_MONOTONIC, &start_time) == -1) {
    perror("clock_gettime");
    goto cleanup;
  }

  while (zombie_count < spawned_children) {
    for (int i = 0; i < spawned_children; i++) {
      if (children[i].zombie_observed) {
        continue;
      }
      char process_name[64];
      char process_state;
      if (read_process_status(children[i].pid, process_name,
                              sizeof(process_name), &process_state) &&
          strcmp(process_name, WORKER_NAME) == 0 && process_state == 'Z') {
        children[i].zombie_observed = 1;
        zombie_count++;
        printf("ZOMBIE index=%d pid=%ld name=%s state=%c\n",
               i, (long)children[i].pid, process_name, process_state);
      }
    }
    if (zombie_count == spawned_children) {
      break;
    }

    struct timespec current_time;
    if (clock_gettime(CLOCK_MONOTONIC, &current_time) == -1) {
      perror("clock_gettime");
      goto cleanup;
    }
    long elapsed_ms =
        (current_time.tv_sec - start_time.tv_sec) * 1000L +
        (current_time.tv_nsec - start_time.tv_nsec) / 1000000L;
    if (elapsed_ms >= ZOMBIE_TIMEOUT_MS) {
      fprintf(stderr, "Timed out waiting for children to become zombies\n");
      goto cleanup;
    }

    struct timespec delay = {0, POLL_INTERVAL_MS * 1000000L};
    nanosleep(&delay, NULL);
  }
  observation_complete = 1;

cleanup:
  reap_failed = reap_children(children, spawned_children,
                              observation_complete, &reaped_children);
  free(children);
  if (!observation_complete || reap_failed) {
    return 1;
  }

  printf("DONE spawned=%d reaped=%d\n", spawned_children, reaped_children);
  return 0;
}
