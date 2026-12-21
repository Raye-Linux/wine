# SPDX-License-Identifier: LGPL-2.1-or-later
"""The strings the patches rename exist in Spanish, German, Brazilian
Portuguese and Italian too, the crash dialog first of all:

    tools/names-<language>.tsv    old English, new English, translation
    0028-names-in-more-languages  what po-rename.py made of them in the
                                  release's po/<language>.po

A row left out of a table shows the new English (the long cmd help and
the licence text), never the old name.
"""
import importlib.machinery
import importlib.util
import os
import pathlib
import re
import sys
import unittest
from unittest import mock

sys.dont_write_bytecode = True

ROOT = pathlib.Path(__file__).resolve().parent.parent
LANGUAGES = ["es", "de", "pt_BR", "it"]
PATCH = ROOT / "patches" / "base" / "0028-names-in-more-languages.patch"
CRASH = ["A program on your system has crashed, but Raye could not collect the details.",
         "You can save these details to a file with the \\\"Save As\\\" button",
         "See what you can try</a>."]


def table(path):
    rows = []
    for line in path.read_text(encoding="utf-8").splitlines():
        if line and not line.startswith("#"):
            rows.append(line.split("\t"))
    return rows


def marks(text):
    return sorted(re.findall(r"%[sdu]|\\n|\\\"|\\t|<a [^>]*>|</a>|&(?=\w)", text))


class MoreLanguages(unittest.TestCase):
    def setUp(self):
        self.french = {old: new for old, new, _ in table(ROOT / "tools" / "names-fr.tsv")}

    def test_every_table_follows_the_french_one(self):
        for lang in LANGUAGES:
            rows = table(ROOT / "tools" / f"names-{lang}.tsv")
            self.assertGreaterEqual(len(rows), 40, lang)
            for old, new, tr in rows:
                with self.subTest(lang=lang, old=old[:40]):
                    self.assertEqual(self.french.get(old), new)
                    self.assertTrue(tr)
                    self.assertEqual(marks(tr), marks(new))
                    self.assertNotIn("Wine", tr)

    def test_the_crash_dialog_is_translated(self):
        for lang in LANGUAGES:
            news = [new for _, new, _ in table(ROOT / "tools" / f"names-{lang}.tsv")]
            for words in CRASH:
                self.assertTrue(any(words in n for n in news), (lang, words))

    def test_the_catalogues_were_regenerated(self):
        self.assertIn(PATCH.name, (ROOT / "patches" / "base" / "series").read_text().split())
        # the new side of the diff: added and unchanged lines, the po
        # wrapping of long strings joined again
        lines = PATCH.read_text(encoding="utf-8").splitlines()
        text = "\n".join(l[1:] for l in lines if l[:1] in "+ " and not l.startswith("+++"))
        text = re.sub(r'"\n"', "", text)
        for lang in LANGUAGES:
            self.assertIn(f"+++ b/po/{lang}.po", lines)
            for _, new, tr in table(ROOT / "tools" / f"names-{lang}.tsv"):
                # a new name the release already had ("Control Panel") keeps
                # that entry and its translation: po-rename.py merges them
                added = [l for l in lines if l.startswith(f'+msgid "{new}"')]
                if not added:
                    continue
                self.assertIn(f'"{tr}"', text, (lang, tr[:50]))


# the languages the scripts of release/windows speak, keyed as they key them
SPOKEN = ["fr", "es", "de", "pt", "it", "hu", "ru", "uk"]


def script(name):
    path = str(ROOT / "release" / "windows" / name)
    loader = importlib.machinery.SourceFileLoader(name.replace("-", "_"), path)
    module = importlib.util.module_from_spec(importlib.util.spec_from_loader(loader.name, loader))
    loader.exec_module(module)
    return module


class Scripts(unittest.TestCase):
    def every_language(self, table, language, environ_free):
        for key, words in table.items():
            for lang in SPOKEN:
                with self.subTest(key=key, lang=lang):
                    self.assertTrue(words.get(lang), "missing")
                    self.assertEqual(re.findall(r"\{\w+\}", words[lang]), re.findall(r"\{\w+\}", words["en"]))
        for lang in SPOKEN:
            with mock.patch.dict(os.environ, {"LANGUAGE": "", "LC_ALL": "", "LC_MESSAGES": "",
                                              "LANG": lang + "_XX.UTF-8"}):
                self.assertEqual(language(), lang)

    def test_the_file_dialog_titles(self):
        module = script("raye-file-dialog")
        self.every_language(module.TITLES, module.language, True)

    def test_the_app_package_questions(self):
        module = script("raye-windows-package")
        self.every_language(module.TEXT, module.lang, True)

    def test_a_title_nobody_wrote_down(self):
        module = script("raye-windows-titles")
        record = module.unknown("x")
        english = module.line(record, "en_US.UTF-8")
        for lang in SPOKEN:
            with self.subTest(lang=lang):
                self.assertNotEqual(module.line(record, lang + "_XX.UTF-8"), english)


if __name__ == "__main__":
    unittest.main()
