"""Boots xv6 and runs the copy-on-write and alarm checks inside it."""

import re
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tools"))

from xv6 import Xv6  # noqa: E402


class Checks:
    policy = None
    cpus = 1

    @classmethod
    def setUpClass(cls):
        cls.machine = Xv6(cls.policy, cpus=cls.cpus)

    @classmethod
    def tearDownClass(cls):
        cls.machine.close()

    def check(self, program, expected):
        output = self.machine.run(
            program, rf"{program}: (all passed|FAILED.*)\n\$ |panic.*\n", timeout=300)
        self.assertRegex(output, rf"{program}: all passed", output)
        self.assertEqual(re.findall(r"\bok (\w+)$", output, re.M), expected, output)

    def test_copy_on_write(self):
        self.check("cowcheck", ["isolation", "large", "exhaustion", "system_calls",
                                "text_stays_read_only", "contention", "shrink"])

    def test_alarms(self):
        self.check("alarmcheck", ["periodic", "disable", "registers", "no_reentry",
                                  "cpu_time_only", "bad_arguments", "across_fork",
                                  "fork_inside_handler", "across_exec"])


class RoundRobinThreeCpus(Checks, unittest.TestCase):
    policy = "RR"
    cpus = 3


class Mlfq(Checks, unittest.TestCase):
    policy = "MLFQ"


class FirstComeFirstServed(Checks, unittest.TestCase):
    policy = "FCFS"


if __name__ == "__main__":
    unittest.main()
