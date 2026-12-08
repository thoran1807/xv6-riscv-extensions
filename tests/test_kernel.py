"""Boots xv6 and runs the copy-on-write, alarm and symbolic link checks inside it."""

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

    def test_symbolic_links(self):
        self.check("symlinkcheck", ["follow", "relative_targets", "directory_links", "chains",
                                    "dangling", "nofollow", "bad_arguments", "removal",
                                    "exec_through_link", "contention", "full_disk"])

    def test_symbolic_link_programs(self):
        def shell(command):
            return self.machine.run(command, r"\$ $", timeout=60)

        shell("mkdir p")
        shell("echo inside > p/f")
        shell("ln -s f p/l")
        self.assertIn("inside\n", shell("cat p/l"))
        self.assertRegex(shell("readlink p/l"), r"(?m)^f$")
        self.assertIn("p/f is not a symbolic link", shell("readlink p/f"))
        self.assertRegex(shell("ls p"), r"(?m)^l +4 \d+ 1 -> f$")
        self.assertRegex(shell("ls p/l"), r"(?m)^l +4 \d+ 1 -> f$")
        shell("ln -s nowhere p/dangling")
        self.assertRegex(shell("ls p"), r"(?m)^dangling +4 \d+ 7 -> nowhere$")
        shell("ln -s p q")
        self.assertRegex(shell("ls q"), r"(?m)^f +2 ")
        self.assertIn("Usage: ln", shell("ln -s only-one"))
        for name in ("p/dangling", "p/l", "p/f", "p", "q"):
            self.assertNotIn("failed", shell(f"rm {name}"))


class RoundRobinThreeCpus(Checks, unittest.TestCase):
    policy = "RR"
    cpus = 3


class Mlfq(Checks, unittest.TestCase):
    policy = "MLFQ"


class FirstComeFirstServed(Checks, unittest.TestCase):
    policy = "FCFS"


if __name__ == "__main__":
    unittest.main()
