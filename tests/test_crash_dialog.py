# SPDX-License-Identifier: LGPL-2.1-or-later
"""The crash dialog tells the user where to look next:

    python3 -I -B -m unittest discover -s tests

When a Windows program crashes, the dialog says why it can happen and
links to the page of the Raye website that lists what the layer does not
provide yet and what to try. The English dialog links to the English
page, the French one to the French page, and neither sends the user to
a site that is not Raye's.
"""
import pathlib
import re
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.dont_write_bytecode = True
PATCH = ROOT / "patches" / "base" / "0003-crash-dialog.patch"
NAMES = ROOT / "tools" / "names-fr.tsv"
FRENCH_PATCH = ROOT / "patches" / "base" / "0009-french-names.patch"

EN_HELP = "https://rayelinux.com/en/windows-programs/#missing"
FR_HELP = "https://rayelinux.com/programmes-windows/#missing"


def added_rc_lines():
    out, target = [], None
    for line in PATCH.read_text(encoding="utf-8").splitlines():
        m = re.match(r"^\+\+\+ b/(.*)", line)
        if m:
            target = m.group(1)
        elif target == "programs/winedbg/winedbg.rc" and line.startswith("+"):
            out.append(line[1:])
    return out


def crash_row():
    for line in NAMES.read_text(encoding="utf-8").splitlines():
        cols = line.split("\t")
        if len(cols) == 3 and cols[0].startswith("This can be caused by a problem in the program"):
            return cols
    return None


class CrashDialogHelp(unittest.TestCase):
    def test_the_english_dialog_links_to_the_help_page(self):
        text = "\n".join(added_rc_lines())
        self.assertIn('<a href=\\"%s\\">' % EN_HELP, text)

    def test_no_link_leaves_raye(self):
        for line in added_rc_lines():
            for url in re.findall(r'href=\\"([^"\\]+)', line):
                self.assertTrue(url.startswith("https://rayelinux.com/"), url)

    def test_the_french_dialog_links_to_the_french_page(self):
        row = crash_row()
        self.assertIsNotNone(row, "the crash text is not in tools/names-fr.tsv")
        self.assertIn(EN_HELP, row[1])
        self.assertIn(FR_HELP, row[2])
        self.assertNotIn("/en/", row[2])

    def test_the_french_catalog_was_regenerated(self):
        # po-rename.py writes the table into 0009; a row changed in the
        # table and not in the patch would leave the French dialog old.
        # po wraps long strings over several quoted lines: join them
        text = re.sub(r'"\n[+ ]"', "", FRENCH_PATCH.read_text(encoding="utf-8"))
        self.assertIn(FR_HELP, text)
        self.assertIn(EN_HELP, text)


if __name__ == "__main__":
    unittest.main()
