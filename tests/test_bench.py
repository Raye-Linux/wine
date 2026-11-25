# SPDX-License-Identifier: GPL-3.0-or-later
"""The compatibility bench, checked without running a program:

    python3 -I -B -m unittest discover -s tests

The bench itself (tests/bench/compat-bench.py run) needs the test VM; this
checks its list, its verdicts and its refusal to run on the build machine.
"""
import importlib.util
import pathlib
import re
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("compat_bench", ROOT / "tests" / "bench" / "compat-bench.py")
bench = importlib.util.module_from_spec(spec)
spec.loader.exec_module(bench)


class List(unittest.TestCase):
    rows = bench.read_list()

    def test_every_file_is_pinned(self):
        # no row may run an unchecked download
        for r in self.rows:
            self.assertRegex(r["sha256"], r"^[0-9a-f]{64}$", r["id"])
            self.assertIn(r["hash"], ("vendor", "first"), r["id"])

    def test_downloads_come_from_the_vendor_over_https(self):
        hosts = {"the.earth.li", "github.com", "www.sumatrapdfreader.org", "get.videolan.org",
                 "live.sysinternals.com"}
        for r in self.rows:
            self.assertTrue(r["url"].startswith("https://"), r["id"])
            self.assertIn(r["url"].split("/")[2], hosts, r["id"])

    def test_both_architectures_and_every_kind_are_covered(self):
        self.assertEqual({r["arch"] for r in self.rows}, {"x64", "x86"})
        self.assertEqual({r["kind"] for r in self.rows}, bench.KINDS)

    def test_ids_are_unique_and_waits_bounded(self):
        ids = [r["id"] for r in self.rows]
        self.assertEqual(len(ids), len(set(ids)))
        for r in self.rows:
            self.assertTrue(5 <= r["wait"] <= 120, r["id"])
            re.compile(r["window"])

    def test_an_installer_runs_quietly_and_names_where_it_installs(self):
        for r in self.rows:
            if r["kind"] in ("installer", "msi"):
                self.assertTrue(r["args"], r["id"])
                self.assertRegex(r["run"], r"^C:\\", r["id"])


    def test_two_programs_never_share_a_cached_download(self):
        # PuTTY 32 and 64 are both putty.exe: one cache file made the
        # second fail its SHA-256 (measured in the first run, 2026-11-25)
        import pathlib as p
        names = [bench.cache_name(r, p.Path("/c")) for r in self.rows]
        self.assertEqual(len(names), len(set(names)))


class Verdicts(unittest.TestCase):
    def test_window_found(self):
        self.assertEqual(bench.judge(["PuTTY Configuration"], "PuTTY Configuration", False, ""), "ok")

    def test_crash_dialog_wins_over_a_window(self):
        self.assertEqual(bench.judge(["Notepad++", "Program Error"], "Notepad\\+\\+", False, ""), "crash")

    def test_unhandled_exception_in_the_log_is_a_crash(self):
        log = "wine: Unhandled page fault on read access to 00000000 at address 0000000140001000"
        self.assertEqual(bench.judge([], "x", True, log), "crash")

    def test_quit_without_window(self):
        self.assertEqual(bench.judge([], "VLC", True, ""), "exited")
        self.assertEqual(bench.judge([], "VLC", False, ""), "no-window")

    def test_parse_xwininfo_tree(self):
        tree = '''
xwininfo: Window id: 0x3d1 (the root window) (has no name)
  Root window id: 0x3d1 (the root window) (has no name)
     0x200001 "Default IME": ("explorer.exe" "explorer.exe")  1x1+0+0  +0+0
     0x400007 "PuTTY Configuration": ("putty.exe" "putty.exe")  460x420+0+0  +0+0
     0x400010 (has no name): ()  1x1+0+0  +0+0
'''
        self.assertEqual(bench.parse_windows(tree),
                         [("0x200001", "Default IME"), ("0x400007", "PuTTY Configuration")])


class Guard(unittest.TestCase):
    def test_refuses_the_build_machine(self):
        self.assertIsNotNone(bench.refuse_here("claude-code", lambda p: False))
        self.assertIsNotNone(bench.refuse_here("raye-test", lambda p: p == "/srv/raye"))

    def test_runs_in_the_test_vm(self):
        self.assertIsNone(bench.refuse_here("raye-test", lambda p: False))


class Compare(unittest.TestCase):
    def test_table(self):
        a = [{"id": "putty64", "label": "11.21", "verdict": "ok", "seconds": 2.0},
             {"id": "vlc", "label": "11.21", "verdict": "no-window", "seconds": None}]
        b = [{"id": "putty64", "label": "11.22", "verdict": "ok", "seconds": 1.5},
             {"id": "vlc", "label": "11.22", "verdict": "ok", "seconds": 9.0}]
        t = bench.compare(a, b)
        self.assertIn("| putty64 | ok (2.0 s) | ok (1.5 s) |", t)
        self.assertIn("| vlc | no-window | ok (9.0 s) |", t)
        self.assertIn("**1 of 2** | **2 of 2**", t)

    def test_an_installer_that_gave_up_is_named(self):
        a = [{"id": "obsidian", "label": "11.21", "verdict": "not-installed", "seconds": None, "setup_rc": 2}]
        self.assertIn("| obsidian | not-installed (installer exit 2) | - |", bench.compare(a, []))


if __name__ == "__main__":
    unittest.main()
