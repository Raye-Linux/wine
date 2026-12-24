#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Times how long the layer takes to start a Windows program.

    start-bench.py run --label NAME [--wine /opt/raye-wine] [--rounds 7]
                       [--only create,cold,...] [--samples DIR] [--out DIR]
    start-bench.py compare A.json B.json     # Markdown table, B against A

It runs in the test VM, as an ordinary user, on its own X server and its
own space; nothing is downloaded. What is timed (wall clock, seconds):

    create     a new space, from nothing until its last process ended
    cold       a window's first drawing, nothing in memory (needs
               RAYE_BENCH_DROP, a command that empties the page cache)
    asleep     the same, files in memory, the space not running
    console    a program that ends at once, the space not running
    console32  the same, 32-bit
    awake      a window's first drawing while the space already runs
    awakecon   a program that ends at once while the space already runs
    cold32, asleep32, awake32  the window tests with a 32-bit program
    sync       waits a second (more is better), see samples/sync-bench.c

ntsync is whatever /dev/ntsync allows this user; the result says which.
"""
import argparse
import json
import os
import pathlib
import shlex
import shutil
import statistics
import subprocess
import sys
import tempfile
import threading
import time

HERE = pathlib.Path(__file__).resolve().parent
TESTS = ("create", "cold", "asleep", "console", "console32", "awake", "awakecon", "cold32", "asleep32",
         "awake32", "sync")
LIMIT = 300


def refuse_here(exists=os.path.exists):
    if exists("/srv/raye"):
        return "this is the build machine: run the bench in the test VM"
    return None


def summary(values):
    """median, lowest and highest of a list of readings."""
    return {"median": statistics.median(values), "min": min(values), "max": max(values), "n": len(values)}


def parse_sync(text):
    out = {}
    for line in text.splitlines():
        cols = line.split()
        if len(cols) == 2 and cols[1].isdigit():
            out["sync-" + cols[0]] = int(cols[1])
    return out


def compare(a, b):
    """Markdown: B against A. For sync-* more is better, else less."""
    rows = ["| Test | %s | %s | change |" % (a["label"], b["label"]), "|---|---|---|---|"]
    for name in [n for n in a["results"] if n in b["results"]]:
        x, y = a["results"][name], b["results"][name]
        fmt = "%.0f" if name.startswith("sync-") else "%.3f"
        cell = lambda r: (fmt + " (" + fmt + "-" + fmt + ")") % (r["median"], r["min"], r["max"])
        rows.append("| %s | %s | %s | %+.0f %% |" % (
            name, cell(x), cell(y), 100.0 * (y["median"] / x["median"] - 1)))
    return "\n".join(rows)


def ntsync_open(path="/dev/ntsync"):
    try:
        os.close(os.open(path, os.O_RDONLY | os.O_CLOEXEC))
        return True
    except OSError:
        return False


class Bench:
    def __init__(self, wine_root, samples, work, display):
        root = pathlib.Path(wine_root)
        self.wine, self.server = str(root / "bin" / "wine"), str(root / "bin" / "wineserver")
        self.samples, self.work = pathlib.Path(samples), pathlib.Path(work)
        self.prefix = self.work / "space"
        self.env = {k: v for k, v in os.environ.items() if k not in ("WAYLAND_DISPLAY", "WINEPREFIX")}
        self.env.update(WINEPREFIX=str(self.prefix), WINESERVER=self.server, DISPLAY=display,
                        WINEDEBUG="-all", WINEDLLOVERRIDES="winemenubuilder.exe=d")

    def run(self, *args, env=None, check=True):
        # into a file, not a pipe: the space's services keep a pipe open for
        # seconds after the program ended, and that wait would be timed too
        with tempfile.TemporaryFile("w+") as out:
            p = subprocess.Popen(args, env=env or self.env, stdin=subprocess.DEVNULL, stdout=out,
                                 stderr=subprocess.DEVNULL)
            # not wait(timeout=...): that looks only every 50 ms, and rounds the reading up
            guard = threading.Timer(LIMIT, p.kill)
            guard.start()
            try:
                code = p.wait()
            finally:
                guard.cancel()
            out.seek(0)
            text = out.read()
        if check and code:
            raise RuntimeError("%s ended %d: %s" % (" ".join(args[:3]), code, text[-300:]))
        return text

    def probe(self, *args, exe="start-probe.exe"):
        start = time.monotonic()
        out = self.run(self.wine, str(self.samples / exe), *args)
        took = time.monotonic() - start
        if "ok" not in out.split():
            raise RuntimeError("the probe did not finish: %r" % out)
        return took

    def settle(self):
        self.run(self.server, "-w", check=False)

    def sleep_space(self):
        self.run(self.server, "-k", check=False)
        self.settle()

    def create(self):
        if self.prefix.exists():
            self.sleep_space()
            shutil.rmtree(self.prefix)
        hidden = {k: v for k, v in self.env.items() if k != "DISPLAY"}
        hidden["WINEDLLOVERRIDES"] = "winemenubuilder.exe=d;winex11.drv,winewayland.drv=d"
        start = time.monotonic()
        self.run(self.wine, "wineboot", "--init", env=hidden)
        self.settle()
        return time.monotonic() - start

    def one(self, test):
        if test == "create":
            return self.create()
        exe = "start-probe32.exe" if test.endswith("32") else "start-probe.exe"
        kind = test.removesuffix("32")
        if kind in ("cold", "asleep", "console"):
            self.sleep_space()
        if kind == "cold":
            os.sync()
            subprocess.run(shlex.split(os.environ["RAYE_BENCH_DROP"]), check=True)
        if kind in ("cold", "asleep", "awake"):
            return self.probe("window", exe=exe)
        return self.probe(exe=exe)

    def hold(self):
        p = subprocess.Popen([self.wine, str(self.samples / "start-probe.exe"), "hold"], env=self.env,
                             stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        p.stdout.readline()
        time.sleep(5)       # the space's own services have started by then
        return p


def cmd_run(a):
    why = refuse_here()
    if why:
        sys.exit("start-bench: " + why)
    tests = a.only.split(",") if a.only else list(TESTS)
    unknown = [t for t in tests if t not in TESTS]
    if unknown:
        sys.exit("start-bench: no such test: " + ", ".join(unknown))
    if not os.environ.get("RAYE_BENCH_DROP") and any(t.startswith("cold") for t in tests):
        print("cold: left out, RAYE_BENCH_DROP is not set", flush=True)
        tests = [t for t in tests if not t.startswith("cold")]
    work = tempfile.mkdtemp(prefix="raye-start-", dir=a.work)
    xvfb = subprocess.Popen(["Xvfb", a.display, "-screen", "0", "1280x800x24", "-nolisten", "tcp"],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    results, raw = {}, {}
    try:
        time.sleep(1)
        b = Bench(a.wine, a.samples, work, a.display)
        version = b.run(b.wine, "--version").strip()
        if "create" not in tests:
            b.create()
        for test in [t for t in tests if t not in ("awake", "awake32", "awakecon", "sync")]:
            raw[test] = [b.one(test) for _ in range(a.create_rounds if test == "create" else a.rounds)]
        awake = [t for t in tests if t in ("awake", "awake32", "awakecon", "sync")]
        if awake:
            holder = b.hold()
            for test in awake:
                if test == "sync":
                    for _ in range(3):
                        for k, v in parse_sync(b.run(b.wine, str(b.samples / "sync-bench.exe"))).items():
                            raw.setdefault(k, []).append(v)
                else:
                    b.one(test)     # the first one loads what the space lacks
                    raw[test] = [b.one(test) for _ in range(a.rounds)]
            b.sleep_space()
            holder.wait(timeout=30)
        results = {k: summary(v) for k, v in raw.items()}
    finally:
        xvfb.terminate()
        xvfb.wait(timeout=30)
        shutil.rmtree(work, ignore_errors=True)
    rec = {"label": a.label, "wine": version, "ntsync": ntsync_open(), "load": os.getloadavg()[0],
           "results": results, "raw": raw}
    out = pathlib.Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    (out / (a.label + ".json")).write_text(json.dumps(rec, indent=1) + "\n")
    print("%s  %s  ntsync %s" % (a.label, version, "on" if rec["ntsync"] else "off"))
    for name, r in results.items():
        print("%-14s %s" % (name, ("%(median).0f (%(min).0f-%(max).0f)" if name.startswith("sync-")
                                   else "%(median).3f (%(min).3f-%(max).3f)") % r))


def main(argv=None):
    p = argparse.ArgumentParser(prog="start-bench")
    sub = p.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("run")
    r.add_argument("--label", required=True)
    r.add_argument("--wine", default="/opt/raye-wine")
    r.add_argument("--rounds", type=int, default=7)
    r.add_argument("--create-rounds", type=int, default=3)
    r.add_argument("--only")
    r.add_argument("--samples", default=str(HERE.parent / "samples"))
    r.add_argument("--work", default=os.path.expanduser("~"))
    r.add_argument("--display", default=":96")
    r.add_argument("--out", default=os.path.expanduser("~/raye-start-bench"))
    c = sub.add_parser("compare")
    c.add_argument("a")
    c.add_argument("b")
    a = p.parse_args(argv)
    if a.cmd == "run":
        cmd_run(a)
    else:
        print(compare(json.loads(pathlib.Path(a.a).read_text()), json.loads(pathlib.Path(a.b).read_text())))


if __name__ == "__main__":
    main()
