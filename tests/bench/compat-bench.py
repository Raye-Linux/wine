#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Opens the Windows programs of programs.tsv with a build of the layer and
says, for each one, whether its window came up.

    compat-bench.py run --label before [--wine /opt/raye-wine] [--out DIR] [--only ID,ID]
    compat-bench.py pin                      # print the hash of "first" rows
    compat-bench.py compare A.json B.json    # Markdown table, A against B

It runs in the test VM, never on the build machine: the files are vendor
downloads, and a Windows program has no business running where the
sources and the signing keys live. It refuses when /srv/raye is there.

Each run gets a fresh space (WINEPREFIX) and its own X server (Xvfb), so
nothing on the desktop of the VM is touched and two runs never share
state. A program passes when a visible window whose title matches its
pattern shows up within its wait; it fails as "crash" when the layer's
crash dialog shows up or the log has an unhandled exception, as
"no-window" when it ran out its wait without one, as "exited" when it
quit first. A screenshot is kept for every program.
"""
import argparse
import hashlib
import json
import os
import pathlib
import re
import shutil
import signal
import socket
import subprocess
import sys
import time
import urllib.request
import zipfile

HERE = pathlib.Path(__file__).resolve().parent
LIST = HERE / "programs.tsv"
FIELDS = ("id", "arch", "kind", "url", "sha256", "hash", "args", "run", "window", "wait")
KINDS = {"exe", "zip", "installer", "msi"}
CRASH_TITLES = re.compile(r"^Program Error")
CRASH_LOG = re.compile(r"Unhandled (exception|page fault)|wine: Unhandled")
AGENT = "raye-compat-bench/1"


def read_list(path=LIST):
    rows = []
    for n, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        cols = line.split("\t")
        if len(cols) != len(FIELDS):
            raise ValueError("programs.tsv:%d: %d columns, want %d" % (n, len(cols), len(FIELDS)))
        row = dict(zip(FIELDS, cols))
        row["wait"] = int(row["wait"])
        row["args"] = [] if row["args"] == "-" else row["args"].split()
        rows.append(row)
    return rows


def refuse_here(hostname=None, exists=os.path.exists):
    """Why this machine must not run the bench, or None."""
    hostname = hostname or socket.gethostname()
    if hostname == "claude-code" or exists("/srv/raye"):
        return "this is the build machine: run the bench in the test VM"
    return None


def parse_windows(tree_text):
    """(id, title) of the named windows in `xwininfo -root -tree`."""
    out = []
    for m in re.finditer(r'^\s*(0x[0-9a-f]+) "((?:[^"\\]|\\.)*)":', tree_text, re.M):
        out.append((m.group(1), m.group(2)))
    return out


def judge(seen_titles, pattern, exited, log_text):
    """The verdict of one program from what was observed."""
    if any(CRASH_TITLES.search(t) for t in seen_titles) or CRASH_LOG.search(log_text or ""):
        return "crash"
    rx = re.compile(pattern)
    if any(rx.search(t) for t in seen_titles):
        return "ok"
    return "exited" if exited else "no-window"


def compare(a, b):
    """Markdown table of two result files (lists of dicts), keyed by id."""
    ia = {r["id"]: r for r in a}
    ib = {r["id"]: r for r in b}
    la = a[0]["label"] if a else "A"
    lb = b[0]["label"] if b else "B"
    lines = ["| Program | %s | %s |" % (la, lb), "|---|---|---|"]

    def cell(r):
        if not r:
            return "-"
        s = r["verdict"]
        if r.get("setup_rc") not in (None, 0):
            s += " (installer exit %d)" % r["setup_rc"]
        if r.get("seconds") is not None and r["verdict"] == "ok":
            s += " (%.1f s)" % r["seconds"]
        return s

    for pid in sorted(set(ia) | set(ib)):
        lines.append("| %s | %s | %s |" % (pid, cell(ia.get(pid)), cell(ib.get(pid))))
    oka = sum(1 for r in a if r["verdict"] == "ok")
    okb = sum(1 for r in b if r["verdict"] == "ok")
    lines.append("| **open** | **%d of %d** | **%d of %d** |" % (oka, len(a), okb, len(b)))
    return "\n".join(lines)


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def cache_name(row, cache):
    """Where a download is kept: two programs may share a file name
    (PuTTY's 32 and 64-bit builds are both putty.exe)."""
    return cache / ("%s-%s" % (row["id"], row["url"].rsplit("/", 1)[1]))


def fetch(row, cache):
    cache.mkdir(parents=True, exist_ok=True)
    dest = cache_name(row, cache)
    if not dest.exists():
        req = urllib.request.Request(row["url"], headers={"User-Agent": AGENT})
        with urllib.request.urlopen(req, timeout=120) as r, open(str(dest) + ".part", "wb") as f:
            shutil.copyfileobj(r, f)
        os.replace(str(dest) + ".part", dest)
    got = sha256(dest)
    if re.fullmatch(r"[0-9a-f]{64}", row["sha256"]) and got != row["sha256"]:
        dest.unlink()
        raise RuntimeError("%s: SHA-256 %s, programs.tsv says %s" % (row["id"], got, row["sha256"]))
    return dest, got


class Session:
    """A fresh space and X server for one run."""

    def __init__(self, wine_root, work, display=":97"):
        self.wine = str(pathlib.Path(wine_root) / "bin" / "wine")
        self.server = str(pathlib.Path(wine_root) / "bin" / "wineserver")
        self.prefix = work / "prefix"
        self.display = display
        if self.prefix.exists():
            shutil.rmtree(self.prefix)
        self.env = {k: v for k, v in os.environ.items() if k not in ("WAYLAND_DISPLAY", "WINEPREFIX")}
        self.env.update(WINEPREFIX=str(self.prefix), DISPLAY=display, WINEDEBUG="fixme-all",
                        WINEDLLOVERRIDES="winemenubuilder.exe=d", WINEARCH="win64")
        self.xvfb = subprocess.Popen(["Xvfb", display, "-screen", "0", "1600x900x24", "-nolisten", "tcp"],
                                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(2)
        subprocess.run([self.wine, "wineboot", "-u"], env=self.env, timeout=300,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.wait_server()

    def wait_server(self, timeout=180):
        try:
            subprocess.run([self.server, "-w"], env=self.env, timeout=timeout)
        except subprocess.TimeoutExpired:
            self.kill()

    def kill(self):
        subprocess.run([self.server, "-k"], env=self.env, timeout=60)

    def windows(self):
        tree = subprocess.run(["xwininfo", "-root", "-tree", "-display", self.display],
                              capture_output=True, text=True, timeout=20).stdout
        out = []
        for wid, title in parse_windows(tree):
            info = subprocess.run(["xwininfo", "-id", wid, "-display", self.display],
                                  capture_output=True, text=True, timeout=20).stdout
            if "IsViewable" in info:
                out.append(title)
        return out

    def shot(self, dest):
        # ImageMagick when the VM has it, else the X server's own dump
        for cmd in (["import", "-display", self.display, "-window", "root", str(dest)],
                    ["xwd", "-display", self.display, "-root", "-silent", "-out", str(dest.with_suffix(".xwd"))]):
            if shutil.which(cmd[0]):
                subprocess.run(cmd, timeout=60, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                return pathlib.Path(cmd[-1]).exists()
        return False

    def close(self):
        self.kill()
        self.xvfb.send_signal(signal.SIGTERM)
        self.xvfb.wait(timeout=30)


def open_one(sess, row, file, apps, shots, logs):
    where = apps / row["id"]
    if where.exists():
        shutil.rmtree(where)
    where.mkdir(parents=True)
    log = logs / (row["id"] + ".log")
    if row["kind"] == "exe":
        target = where / row["run"]
        shutil.copy(file, target)
    elif row["kind"] == "zip":
        with zipfile.ZipFile(file) as z:
            z.extractall(where)
        target = where / row["run"]
    else:
        cmd = [sess.wine, "msiexec", "/i", str(file)] if row["kind"] == "msi" else [sess.wine, str(file)]
        with open(log, "w") as lf:
            setup = subprocess.run(cmd + row["args"], env=sess.env, stdout=lf,
                                   stderr=subprocess.STDOUT, timeout=600)
        sess.wait_server(240)
        rel = row["run"].split(":", 1)[1].lstrip("\\").replace("\\", "/")
        target = sess.prefix / "drive_c" / rel
    if not target.exists():
        # the installer's own exit code says whether it gave up (NSIS 2: aborted)
        rc = None if row["kind"] in ("exe", "zip") else setup.returncode
        return {"verdict": "not-installed", "seconds": None, "titles": [], "setup_rc": rc}
    start = time.monotonic()
    with open(log, "a") as lf:
        # an installer's args were for the installer; a plain program gets them itself
        run_args = row["args"] if row["kind"] in ("exe", "zip") else []
        proc = subprocess.Popen([sess.wine, str(target)] + run_args, cwd=str(target.parent), env=sess.env,
                                stdout=lf, stderr=subprocess.STDOUT)
        seen, verdict, when = [], "no-window", None
        while time.monotonic() - start < row["wait"]:
            time.sleep(0.5)
            titles = sess.windows()
            seen = sorted(set(seen) | set(titles))
            text = log.read_text(errors="replace")
            exited = proc.poll() is not None
            verdict = judge(seen, row["window"], exited, text)
            if verdict in ("ok", "crash"):
                when = time.monotonic() - start
                break
            if exited:
                break
        time.sleep(2)
        sess.shot(shots / (row["id"] + ".png"))
        sess.kill()
        try:
            proc.wait(timeout=30)
        except subprocess.TimeoutExpired:
            proc.kill()
    return {"verdict": verdict, "seconds": when, "titles": seen}


def cmd_run(a):
    why = refuse_here()
    if why:
        sys.exit("compat-bench: " + why)
    out = pathlib.Path(a.out) / a.label
    out.mkdir(parents=True, exist_ok=True)
    for sub in ("apps", "shots", "logs"):
        (out / sub).mkdir(exist_ok=True)
    rows = read_list()
    if a.only:
        rows = [r for r in rows if r["id"] in a.only.split(",")]
    version = subprocess.run([str(pathlib.Path(a.wine) / "bin" / "wine"), "--version"],
                             capture_output=True, text=True).stdout.strip()
    sess = Session(a.wine, out)
    results = []
    try:
        for row in rows:
            rec = {"id": row["id"], "arch": row["arch"], "label": a.label, "wine": version}
            try:
                file, got = fetch(row, pathlib.Path(a.cache))
                rec.update(open_one(sess, row, file, out / "apps", out / "shots", out / "logs"))
            except Exception as e:  # one program failing must not stop the bench
                rec.update(verdict="bench-error", seconds=None, titles=[], error=str(e))
            results.append(rec)
            print("%-14s %-14s %s" % (row["id"], rec["verdict"],
                                      "" if rec.get("seconds") is None else "%.1f s" % rec["seconds"]), flush=True)
    finally:
        sess.close()
    (out / "results.json").write_text(json.dumps(results, indent=1) + "\n")


def cmd_pin(a):
    why = refuse_here()
    if why:
        sys.exit("compat-bench: " + why)
    for row in read_list():
        if row["hash"] == "first":
            _, got = fetch(row, pathlib.Path(a.cache))
            print(row["id"], got)


def main(argv=None):
    p = argparse.ArgumentParser(prog="compat-bench")
    sub = p.add_subparsers(dest="cmd", required=True)
    cache = os.path.expanduser("~/.cache/raye-compat-bench")
    r = sub.add_parser("run")
    r.add_argument("--label", required=True)
    r.add_argument("--wine", default="/opt/raye-wine")
    r.add_argument("--out", default=os.path.expanduser("~/raye-compat-bench"))
    r.add_argument("--cache", default=cache)
    r.add_argument("--only")
    s = sub.add_parser("pin")
    s.add_argument("--cache", default=cache)
    c = sub.add_parser("compare")
    c.add_argument("a")
    c.add_argument("b")
    a = p.parse_args(argv)
    if a.cmd == "run":
        cmd_run(a)
    elif a.cmd == "pin":
        cmd_pin(a)
    else:
        print(compare(json.loads(pathlib.Path(a.a).read_text()), json.loads(pathlib.Path(a.b).read_text())))


if __name__ == "__main__":
    main()
