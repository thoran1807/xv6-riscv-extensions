"""Boots each policy once, runs schedbench and checks how it was scheduled."""

import subprocess
import sys
import unittest
from pathlib import Path
from statistics import mean

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tools"))

from xv6 import ROOT, Xv6, run_schedbench  # noqa: E402

_measurements = {}


def measure(policy):
    if policy not in _measurements:
        machine = Xv6(policy, cpus=1, trace=True)
        try:
            jobs, runs, boosts = run_schedbench(machine)
            mark = len(machine.output)
            machine.send("\x10")  # Ctrl-P prints the process table
            dump = machine.expect(r"\d+ \w+ +sh run=.*\n", since=mark)
        finally:
            machine.close()
        _measurements[policy] = (jobs, [r for r in runs if r[0] in jobs], boosts, dump)
    return _measurements[policy]


class Common:
    policy = None

    @classmethod
    def setUpClass(cls):
        cls.jobs, cls.runs, cls.boosts, cls.dump = measure(cls.policy)

    def pids(self, name):
        return [pid for pid, job in self.jobs.items() if job["name"] == name]

    def runs_of(self, pid):
        return [r for r in self.runs if r[0] == pid]

    def test_every_job_was_measured(self):
        self.assertEqual(sorted(job["name"] for job in self.jobs.values()),
                         ["cpu", "cpu"] + ["interactive"] * 3 + ["mixed"])

    def test_accounting_is_consistent(self):
        for pid, job in self.jobs.items():
            with self.subTest(job=job):
                self.assertGreaterEqual(job["turnaround"], job["running"] + job["waiting"])
                self.assertGreaterEqual(job["turnaround"], job["response"])
                # The trace and the counters are two views of the same intervals.
                traced = sum(end - start for _, _, start, end in self.runs_of(pid)) / 1000
                self.assertAlmostEqual(traced, job["running"], delta=20)

    def test_cpu_bound_jobs_use_far_more_cpu(self):
        cpu = mean(self.jobs[p]["running"] for p in self.pids("cpu"))
        interactive = mean(self.jobs[p]["running"] for p in self.pids("interactive"))
        self.assertGreater(cpu, 5 * interactive)
        self.assertGreater(interactive, 0, "short bursts must still be charged")


class RoundRobin(Common, unittest.TestCase):
    policy = "RR"

    def test_cpu_bound_jobs_are_time_sliced(self):
        for pid in self.pids("cpu"):
            self.assertGreater(len(self.runs_of(pid)), 10)


class FirstComeFirstServed(Common, unittest.TestCase):
    policy = "FCFS"

    def test_a_cpu_bound_job_is_not_preempted(self):
        for pid in self.pids("cpu"):
            longest = max(end - start for _, _, start, end in self.runs_of(pid)) / 1000
            self.assertGreater(longest, 0.9 * self.jobs[pid]["running"])

    def test_jobs_run_in_creation_order(self):
        first, second = sorted(self.pids("cpu"))
        self.assertGreaterEqual(self.runs_of(second)[0][2], self.runs_of(first)[0][3])


class Mlfq(Common, unittest.TestCase):
    policy = "MLFQ"

    def test_processes_start_at_the_top(self):
        for pid in self.jobs:
            self.assertEqual(self.runs_of(pid)[0][1], 0)

    def test_cpu_bound_jobs_sink_to_the_bottom(self):
        for pid in self.pids("cpu"):
            self.assertEqual(max(level for _, level, _, _ in self.runs_of(pid)), 3)

    def test_demotion_is_one_level_at_a_time(self):
        for pid in self.jobs:
            levels = [level for _, level, _, _ in self.runs_of(pid)]
            for before, after in zip(levels, levels[1:]):
                self.assertLessEqual(after - before, 1, levels)

    def test_interactive_jobs_stay_above_cpu_bound_ones(self):
        def time_weighted_level(name):
            spans = [(level, end - start) for pid in self.pids(name)
                     for _, level, start, end in self.runs_of(pid)]
            return sum(level * t for level, t in spans) / sum(t for _, t in spans)

        self.assertLess(time_weighted_level("interactive"), time_weighted_level("cpu") - 1)

    def test_boost_returns_everyone_to_the_top(self):
        self.assertGreater(len(self.boosts), 1)
        checked = 0
        for boost in self.boosts:
            for pid in self.jobs:
                later = sorted((r for r in self.runs_of(pid) if r[2] >= boost),
                               key=lambda r: r[2])
                if later and later[0][2] - boost < 3_000_000:
                    self.assertEqual(later[0][1], 0, (pid, boost, later[0]))
                    checked += 1
        self.assertGreater(checked, 0)

    def test_interactive_jobs_wait_less_than_under_fcfs(self):
        fcfs_jobs = measure("FCFS")[0]

        def waiting(jobs):
            return mean(j["waiting"] for j in jobs.values() if j["name"] == "interactive")

        self.assertLess(waiting(self.jobs), waiting(fcfs_jobs) / 2)

    def test_process_table_shows_queue_levels(self):
        self.assertRegex(self.dump, r"sh run=\d+ms wait=\d+ms level=\d")


class Build(unittest.TestCase):
    def test_unknown_policy_is_rejected(self):
        result = subprocess.run(["make", "-n", "SCHEDULER=LOTTERY"], cwd=ROOT,
                                capture_output=True, text=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("SCHEDULER must be", result.stderr)


if __name__ == "__main__":
    unittest.main()
