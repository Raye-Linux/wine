# SPDX-License-Identifier: GPL-3.0-or-later
"""The start-time bench, checked without running a program."""
import importlib.util
import pathlib
import sys
import time
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("start_bench", ROOT / "tests" / "bench" / "start-bench.py")
bench = importlib.util.module_from_spec(spec)
spec.loader.exec_module(bench)


class StartBench(unittest.TestCase):
    def test_it_refuses_the_build_machine(self):
        self.assertIn("test VM", bench.refuse_here(lambda p: p == "/srv/raye"))
        self.assertIsNone(bench.refuse_here(lambda p: False))

    def test_the_median_is_not_moved_by_one_slow_reading(self):
        self.assertEqual(bench.summary([1.0, 9.0, 1.1])["median"], 1.1)

    def test_only_result_lines_count_as_waits(self):
        self.assertEqual(bench.parse_sync("alone 120\nnoise\nany4 7\r\nx y\n"),
                         {"sync-alone": 120, "sync-any4": 7})

    def test_the_table_gives_the_change(self):
        a = {"label": "off", "results": {"asleep": bench.summary([2.0]), "sync-any4": bench.summary([100])}}
        b = {"label": "on", "results": {"asleep": bench.summary([1.0]), "sync-any4": bench.summary([300])}}
        table = bench.compare(a, b)
        self.assertIn("| asleep | 2.000 (2.000-2.000) | 1.000 (1.000-1.000) | -50 % |", table)
        self.assertIn("+200 %", table)

    def test_a_service_that_stays_is_not_timed(self):
        # a child that keeps the output open, as the space's services do
        b = bench.Bench("/none", "/none", "/none", ":0")
        start = time.monotonic()
        self.assertEqual(b.run("/bin/sh", "-c", "sleep 3 & echo ok").strip(), "ok")
        self.assertLess(time.monotonic() - start, 2)

    def test_a_reading_is_not_rounded_up(self):
        # wait(timeout=...) looks after about 64 and 114 ms: 85 ms would read as 114
        b = bench.Bench("/none", "/none", "/none", ":0")
        took = []
        for _ in range(8):
            start = time.monotonic()
            b.run("/bin/sleep", "0.085")
            took.append(time.monotonic() - start)
        self.assertLess(min(took), 0.1)

    def test_every_test_is_described(self):
        for name in bench.TESTS:
            self.assertRegex(bench.__doc__, r"(?m)^    (\w+, )*%s[\s,]" % name)

    def test_a_32_bit_test_differs_only_in_its_program(self):
        b = bench.Bench("/none", "/none", "/none", ":0")
        b.sleep_space = lambda: None
        b.probe = lambda *args, exe: (args, exe)
        for test, args in (("asleep", ("window",)), ("awake", ("window",)), ("console", ())):
            self.assertEqual(b.one(test), (args, "start-probe.exe"))
            self.assertEqual(b.one(test + "32"), (args, "start-probe32.exe"))
        self.assertEqual(b.one("awakecon"), ((), "start-probe.exe"))


if __name__ == "__main__":
    unittest.main()
