# SPDX-License-Identifier: LGPL-2.1-or-later
"""Wine's powershell.exe is a stub; Raye's answers the questions it
cannot evaluate with their else branch:

    python3 -I -B -m unittest discover -s tests

An electron-builder installer (Obsidian, measured in VM 130 on
2026-11-25) asks PowerShell whether its program is already running with
`if (<test>) { exit 0 } else { exit 1 }`. The stub returned 0 to
everything, so the installer thought the program was running and quit
with code 2, nothing installed. The function the patch adds is compiled
here with the host compiler and given the installer's own commands.
"""
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.dont_write_bytecode = True
PATCH = ROOT / "patches" / "base" / "0027-powershell-else-branch.patch"

# The commands the Obsidian 1.15.1 installer started (WINEDEBUG=+process)
INSTALLDIR = "C:\\users\\testr\\AppData\\Local\\Programs\\Obsidian"
ASKED = {
    "if (Get-Command Get-CimInstance -ErrorAction SilentlyContinue) { exit 0 } else { exit 1 }": 1,
    "if ((Get-ExecutionPolicy -Scope Process) -eq 'Restricted') { exit 1 } else { exit 0 }": 0,
    ("if ((Get-CimInstance -ClassName Win32_Process | ? {$_.Path -and $_.Path.StartsWith('%s', "
     "'CurrentCultureIgnoreCase')}).Count -gt 0) { exit 0 } else { exit 1 }" % INSTALLDIR): 1,
    "IF (1) { EXIT 0 } ELSE { EXIT 3 }": 3,
    # not a question: the stub keeps its old answer (-1 here, 0 to the caller)
    "Write-Host hello": -1,
    "Get-Something -else { exit 1 }": -1,
    "if (x) { exit 0 } else { Write-Host no }": -1,
    "": -1,
}

HARNESS = r"""
#include <stdio.h>
#include <string.h>
typedef unsigned short WCHAR;
%s
int main(int argc, char **argv)
{
    char line[4096];
    WCHAR w[4096];
    while (fgets(line, sizeof line, stdin)) {
        size_t i, n = strcspn(line, "\n");
        for (i = 0; i < n; i++) w[i] = (unsigned char)line[i];
        w[n] = 0;
        printf("%%d\n", raye_else_exit_code(w));
    }
    return 0;
}
"""


def added_function():
    text = PATCH.read_text(encoding="utf-8")
    added = "\n".join(l[1:] for l in text.splitlines() if l.startswith("+") and not l.startswith("+++"))
    m = re.search(r"/\* raye: begin else-branch \*/(.*)/\* raye: end else-branch \*/", added, re.S)
    return m.group(1) if m else None


class PowershellStub(unittest.TestCase):
    def test_the_patch_is_in_the_series(self):
        series = (ROOT / "patches" / "base" / "series").read_text()
        self.assertIn(PATCH.name, series.split())

    @unittest.skipUnless(shutil.which("cc"), "no C compiler")
    def test_the_installer_questions_get_their_else_branch(self):
        code = added_function()
        self.assertIsNotNone(code, "the else-branch function is not in the patch")
        with tempfile.TemporaryDirectory() as d:
            src = pathlib.Path(d) / "t.c"
            src.write_text(HARNESS % code)
            exe = pathlib.Path(d) / "t"
            subprocess.run(["cc", "-std=c99", "-Wall", "-Werror", "-o", str(exe), str(src)], check=True)
            questions = list(ASKED)
            out = subprocess.run([str(exe)], input="\n".join(questions) + "\n", capture_output=True,
                                 text=True, check=True).stdout.split()
        self.assertEqual(dict(zip(questions, map(int, out))), ASKED)


if __name__ == "__main__":
    unittest.main()
