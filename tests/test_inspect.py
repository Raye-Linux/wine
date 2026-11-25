# SPDX-License-Identifier: GPL-3.0-or-later
"""raye-windows-inspect reads a Windows file without running it:

    python3 -I -B -m unittest discover -s tests

The files here are made by the test, byte by byte, so every field the
reader trusts is one the test chose.
"""
import importlib.machinery
import importlib.util
import json
import pathlib
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
TOOL = ROOT / "release" / "windows" / "raye-windows-inspect"
sys.dont_write_bytecode = True
loader = importlib.machinery.SourceFileLoader("raye_windows_inspect", str(TOOL))
spec = importlib.util.spec_from_loader("raye_windows_inspect", loader)
ins = importlib.util.module_from_spec(spec)
loader.exec_module(ins)


def make_pe(machine=0x8664, pe64=True, subsystem=2, dll=False, clr=False,
            sections=((b".text", b"\x90" * 512),), overlay=b""):
    """A PE file with the given header fields, sections and appended data."""
    opt_size = 240 if pe64 else 224
    pe_at = 0x80
    headers = pe_at + 24 + opt_size + 40 * len(sections)
    raw_at = (headers + 0x1FF) & ~0x1FF
    table, body, at = b"", b"", raw_at
    for name, data in sections:
        data = data + b"\0" * (-len(data) % 0x200)
        table += struct.pack("<8sIIIIIIHHI", name.ljust(8, b"\0"), len(data), 0x1000,
                             len(data), at, 0, 0, 0, 0, 0x60000020)
        body += data
        at += len(data)
    opt = bytearray(opt_size)
    struct.pack_into("<H", opt, 0, 0x20B if pe64 else 0x10B)
    struct.pack_into("<H", opt, 68, subsystem)
    dirs_at, n_at = (112, 108) if pe64 else (96, 92)
    struct.pack_into("<I", opt, n_at, 16)
    if clr:
        struct.pack_into("<II", opt, dirs_at + 14 * 8, 0x2000, 72)
    chars = 0x0102 | (0x2000 if dll else 0)
    dos = bytearray(pe_at)
    dos[:2] = b"MZ"
    struct.pack_into("<I", dos, 0x3C, pe_at)
    head = b"PE\0\0" + struct.pack("<HHIIIHH", machine, len(sections), 0, 0, 0, opt_size, chars)
    out = bytes(dos) + head + bytes(opt) + table
    return out + b"\0" * (raw_at - len(out)) + body + overlay


class Inspect(unittest.TestCase):
    def run_on(self, data, name="setup.exe"):
        with tempfile.TemporaryDirectory() as d:
            p = pathlib.Path(d) / name
            p.write_bytes(data)
            return ins.inspect(str(p))

    def test_64_and_32_bit_programs(self):
        a = self.run_on(make_pe())
        self.assertEqual((a["machine"], a["bits"], a["subsystem"], a["runs"]), ("x64", 64, "window", True))
        b = self.run_on(make_pe(machine=0x14C, pe64=False, subsystem=3))
        self.assertEqual((b["machine"], b["bits"], b["subsystem"]), ("x86", 32, "console"))

    def test_arm_only_is_refused_before_it_runs(self):
        a = self.run_on(make_pe(machine=0xAA64))
        self.assertFalse(a["runs"])
        self.assertIn("ARM64", a["why"])
        self.assertIn("can't run on Raye", ins.sentence(a))

    def test_dotnet_and_dll(self):
        self.assertTrue(self.run_on(make_pe(clr=True))["dotnet"])
        self.assertFalse(self.run_on(make_pe())["dotnet"])
        d = self.run_on(make_pe(dll=True), "x.dll")
        self.assertEqual(d["type"], "dll")
        self.assertFalse(d["runs"])

    def test_installers_and_their_quiet_switches(self):
        nsis = self.run_on(make_pe(machine=0x14C, pe64=False,
                                   overlay=b"\xef\xbe\xad\xdeNullsoftInst" + b"\0" * 64))
        self.assertEqual((nsis["installer"], nsis["quiet"]), ("nsis", ["/S"]))
        inno = self.run_on(make_pe(sections=((b".rsrc", b"<assemblyIdentity name=\"JR.Inno.Setup\"/>"),)))
        self.assertEqual(inno["installer"], "inno")
        self.assertIn("/VERYSILENT", inno["quiet"])
        burn = self.run_on(make_pe(sections=((b".text", b"\x90" * 16), (b".wixburn", b"\0" * 56))))
        self.assertEqual((burn["installer"], burn["quiet"]), ("wix-burn", ["/quiet", "/norestart"]))
        self.assertIsNone(self.run_on(make_pe())["installer"])

    def test_an_installer_is_not_given_the_program_architecture(self):
        nsis = self.run_on(make_pe(machine=0x14C, pe64=False, overlay=b"NullsoftInst"))
        s = ins.sentence(nsis)
        self.assertIn("NSIS installer", s)
        self.assertNotIn("32-bit", s)

    def test_msi(self):
        m = self.run_on(ins.OLE + b"\0" * 504, "package.msi")
        self.assertEqual(m["installer"], "msi")
        self.assertEqual(m["quiet"][:2], ["msiexec", "/i"])

    def test_not_windows(self):
        for data in (b"#!/bin/sh\n", b"MZ" + b"\0" * 62, ins.OLE + b"\0" * 504):
            with self.assertRaises(ins.NotWindows):
                self.run_on(data, "a.doc" if data.startswith(ins.OLE) else "a.exe")

    def test_the_command_line(self):
        with tempfile.TemporaryDirectory() as d:
            p = pathlib.Path(d) / "a.exe"
            p.write_bytes(make_pe())
            r = subprocess.run([sys.executable, "-I", str(TOOL), str(p)], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0)
            self.assertEqual(json.loads(r.stdout)["machine"], "x64")
            t = pathlib.Path(d) / "t.txt"
            t.write_text("hello")
            r = subprocess.run([sys.executable, "-I", str(TOOL), "--text", str(t)], capture_output=True, text=True)
            self.assertEqual(r.returncode, 1)
            self.assertIn("not a Windows program", r.stdout)

    def test_it_is_installed(self):
        rules = (ROOT / "debian" / "rules").read_text()
        self.assertIn("release/windows/raye-windows-inspect", rules)


if __name__ == "__main__":
    unittest.main()
