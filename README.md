# CSC139P1 — Linux Process Lifecycle Lab

A C systems programming project that follows child processes from `fork()` through `exec`, zombie observation, and reaping with `waitpid()`. The parent deliberately leaves each exited worker unreaped long enough to confirm its state through Linux `/proc`.

## My implementation and provided scaffolding

This is an operating systems course project by Daniel Kirby. The course instructor provided the project specification and starter material; I do not claim the complete scaffold as my own code.

| Provided course material | My implementation and later improvements |
| --- | --- |
| Argument handling (`print_usage`, `parse_child_count`), constants, the child-record outline, and the lifecycle TODO outline in the starter parent. | The parent’s process lifecycle: child creation and worker execution, PID tracking, Linux `/proc` observation, exit-status checks, reporting, and cleanup. |
| Companion worker and original build scaffold. | Later README documentation, build/test integration, Python lifecycle checks, and interrupted-`waitpid` regression verification. |

The original parent labels its argument-handling code as provided. The worker and supporting build structure are retained so the project can be built and run; they are not presented as my original design. Later changes can be inspected in the repository history.

## Requirements

- **Linux with `/proc` mounted**, including Ubuntu on WSL2 or a Linux virtual machine.
- GCC (or a compatible C11 compiler) and Make.
- Python 3 for the integration tests; no third-party Python packages are needed.

Native Windows and macOS do not provide the Linux `/proc/<pid>/stat` interface used here. On Windows, run the following commands **inside your WSL Linux terminal**. On Ubuntu, install the tools if needed:

```sh
sudo apt update
sudo apt install build-essential python3
```

## Build and run

```sh
git clone https://github.com/danielgkirby/CSC139P1.git
cd CSC139P1
make
./proclab 2
```

Run from the repository directory: the parent executes `./proclab-worker` relative to the current working directory. The single argument is the number of children, from **0 through 20**. Each worker exits with status `10 + index`.

Example output (PIDs and the order of `ZOMBIE` lines will vary):

```text
SPAWN index=0 pid=2401 expected_exit=10
SPAWN index=1 pid=2402 expected_exit=11
ZOMBIE index=0 pid=2401 name=proclab-worker state=Z
ZOMBIE index=1 pid=2402 name=proclab-worker state=Z
REAP index=0 pid=2401 exit=10
REAP index=1 pid=2402 exit=11
DONE spawned=2 reaped=2
```

| Event | What it demonstrates |
| --- | --- |
| `SPAWN` | `fork()` created a child; the parent records its PID and expected exit status. |
| `ZOMBIE` | `/proc/<pid>/stat` reports the worker executable name and state `Z`: execution has finished, but the parent has not collected its status. |
| `REAP` | `waitpid()` collects the child's status and releases its remaining process-table entry. `WIFEXITED` and `WEXITSTATUS` decode normal termination. |
| `DONE` | Every requested child was observed and successfully reaped with its expected status. |

`fork()` creates the child process. The child calls `execl()` to replace its program with `proclab-worker`, which exits using `_exit()`. The parent polls `/proc` every 5 ms, allowing up to two seconds to observe all workers as zombies before reaping them in index order.

Both successful runs and error cleanup share one reaping routine. It retries `waitpid()` when interrupted by a signal (`EINTR`) and attempts to collect every child that was created. Invalid input and runtime failures return a nonzero status. A missing worker produces `execl` errors, then an observation timeout and cleanup; it does not print `DONE`. The observation timeout bounds polling, not a blocking wait for an arbitrary replacement worker that never exits.

For zero children:

```sh
./proclab 0
# DONE spawned=0 reaped=0
```

## Tests

```sh
make check
```

The Linux integration suite checks zero children, normal runs with 1/3/20 children, invalid arguments, worker exit codes, and a missing worker in an isolated temporary directory. It also injects interrupted `waitpid()` calls to check retries during both normal reaping and failure cleanup, and verifies spawned PIDs no longer exist after each lifecycle test. GitHub Actions runs the same build and tests on Ubuntu.

## Files

| File | Purpose |
| --- | --- |
| `proclab.c` | Parent process, worker launch, `/proc` observation, and child reaping. |
| `proclab-worker.c` | Small executable that validates and returns its requested exit code. |
| `tests/` | Python integration tests and an interruption-injection helper. |
| `Makefile` | Strict C11 build, `make check`, and `make clean`. |

Build artifacts are ignored; compile the executables locally with `make`. Use `make clean` to remove them.
