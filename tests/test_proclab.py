"""Linux integration tests using only the Python standard library."""

import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


class ProclabTests(unittest.TestCase):
    def run_lab(self, *args, cwd=ROOT):
        return subprocess.run(
            [str(ROOT / "proclab"), *map(str, args)],
            cwd=cwd, text=True, capture_output=True, timeout=10,
        )

    def assert_children_gone(self, output):
        for pid in re.findall(r"^SPAWN index=\d+ pid=(\d+) ", output, re.MULTILINE):
            self.assertFalse(Path(f"/proc/{pid}").exists(), f"Child {pid} not reaped")

    def test_zero_children(self):
        result = self.run_lab(0)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, "DONE spawned=0 reaped=0\n")
        self.assertEqual(result.stderr, "")

    def test_normal_operation(self):
        for count in (1, 3, 20):
            with self.subTest(count=count):
                result = self.run_lab(count)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(result.stderr, "")
                lines = result.stdout.splitlines()
                self.assertEqual(len(lines), count * 3 + 1)
                self.assertEqual(lines[-1], f"DONE spawned={count} reaped={count}")
                pids = {}
                for index in range(count):
                    match = re.fullmatch(
                        rf"SPAWN index={index} pid=(\d+) expected_exit={10 + index}",
                        lines[index],
                    )
                    self.assertIsNotNone(match, lines[index])
                    pids[index] = match[1]
                    self.assertEqual(
                        lines[2 * count + index],
                        f"REAP index={index} pid={pids[index]} exit={10 + index}",
                    )
                # Scheduling can change the order in which zombies are observed.
                self.assertEqual(
                    set(lines[count:2 * count]),
                    {f"ZOMBIE index={i} pid={pids[i]} name=proclab-worker state=Z"
                     for i in range(count)},
                )
                self.assert_children_gone(result.stdout)

    def test_invalid_arguments(self):
        for args in ((), ("-1",), ("21",), ("abc",), ("1x",), ("",),
                     ("999999999999999999999999999999",), ("1", "2")):
            with self.subTest(args=args):
                result = self.run_lab(*args)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("Usage:", result.stderr)
                self.assertEqual(result.stdout, "")

    def test_missing_worker_is_reaped(self):
        # The worker path is relative to cwd. Never rename the real executable.
        with tempfile.TemporaryDirectory(prefix="proclab-missing-worker-") as cwd:
            result = self.run_lab(3, cwd=cwd)
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(result.stderr.count("execl:"), 3)
        self.assertIn("Timed out", result.stderr)
        self.assertNotIn("DONE", result.stdout)
        self.assert_children_gone(result.stdout)

    def test_worker_exit_codes(self):
        for code in (0, 10, 255):
            with self.subTest(code=code):
                result = subprocess.run([str(ROOT / "proclab-worker"), str(code)],
                                        capture_output=True, timeout=5)
                self.assertEqual(result.returncode, code)

    def test_interrupted_wait_is_retried(self):
        # Inject one EINTR per PID at the system-call boundary. Exercise both
        # normal reaping and the missing-worker cleanup path with real children.
        with tempfile.TemporaryDirectory(prefix="proclab-eintr-") as directory:
            temporary = Path(directory)
            executable = temporary / "proclab"
            subprocess.run(
                [os.environ.get("CC", "gcc"), "-std=c11", "-Wall", "-Wextra",
                 "-Wpedantic", "-Werror", str(ROOT / "proclab.c"),
                 str(ROOT / "tests" / "interrupt_waitpid.c"),
                 "-Wl,--wrap=waitpid", "-o", str(executable)],
                check=True, capture_output=True, text=True,
            )
            for worker_present in (True, False):
                with self.subTest(worker_present=worker_present):
                    worker = temporary / "proclab-worker"
                    if worker_present:
                        shutil.copy2(ROOT / "proclab-worker", worker)
                    else:
                        worker.unlink()
                    result = subprocess.run([str(executable), "3"], cwd=temporary,
                                            capture_output=True, text=True, timeout=10)
                    self.assertEqual(result.returncode, 0 if worker_present else 1,
                                     result.stderr)
                    self.assertNotIn("waitpid:", result.stderr)
                    self.assert_children_gone(result.stdout)


if __name__ == "__main__":
    unittest.main()
