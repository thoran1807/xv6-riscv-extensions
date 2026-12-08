"""Builds xv6, boots it in QEMU and drives its console."""

import os
import re
import select
import signal
import subprocess
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


class Xv6:
    def __init__(self, policy="RR", cpus=1, trace=False):
        settings = [f"SCHEDULER={policy}", f"SCHEDTRACE={'1' if trace else ''}"]
        build = subprocess.run(
            ["make", "-s", "kernel/kernel", "fs.img", *settings],
            cwd=ROOT, capture_output=True, text=True,
        )
        if build.returncode:
            raise RuntimeError("build failed:\n" + build.stderr[-3000:])
        self.process = subprocess.Popen(
            ["make", "-s", "qemu", f"CPUS={cpus}", *settings],
            cwd=ROOT, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT, start_new_session=True,
        )
        self.output = ""
        # Wait for the first prompt: earlier input is lost, and a prompt left
        # unread would be taken for the end of the first command.
        self.expect(r"init: starting sh\n\$ ", timeout=60)

    def expect(self, pattern, timeout=60, since=0):
        """Waits for pattern and returns everything printed after `since`."""
        deadline = time.monotonic() + timeout
        stream = self.process.stdout.fileno()
        while not re.search(pattern, self.output[since:]):
            if time.monotonic() > deadline:
                raise TimeoutError(f"no {pattern!r} in:\n{self.output[since:][-2000:]}")
            if select.select([stream], [], [], 0.1)[0]:
                data = os.read(stream, 65536)
                if not data:
                    raise RuntimeError("QEMU exited:\n" + self.output[-2000:])
                self.output += data.decode(errors="replace").replace("\r", "")
        return self.output[since:]

    def send(self, text):
        self.process.stdin.write(text.encode())
        self.process.stdin.flush()

    def run(self, command, until, timeout=60):
        mark = len(self.output)
        self.send(command + "\n")
        return self.expect(until, timeout, mark)

    def close(self):
        try:
            os.killpg(self.process.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
        self.process.wait()
        self.process.stdin.close()
        self.process.stdout.close()


def parse_schedbench(output):
    """Returns (jobs by pid, run intervals, boost times). Times in output units."""
    jobs, runs, boosts = {}, [], []
    for line in output.splitlines():
        if match := re.fullmatch(r"job (\w+) (\d+) (\d+) (\d+) (\d+) (\d+)", line):
            name = match[1]
            pid, turnaround, running, waiting, response = map(int, match.groups()[1:])
            jobs[pid] = dict(name=name, turnaround=turnaround, running=running,
                             waiting=waiting, response=response)
        elif match := re.fullmatch(r"run (\d+) (\d+) (\d+) (\d+)", line):
            runs.append(tuple(map(int, match.groups())))  # pid, level, start, end
        elif match := re.fullmatch(r"boost (\d+)", line):
            boosts.append(int(match[1]))
    return jobs, runs, boosts


def run_schedbench(machine):
    return parse_schedbench(machine.run("schedbench trace", r"schedbench done\n", timeout=300))
