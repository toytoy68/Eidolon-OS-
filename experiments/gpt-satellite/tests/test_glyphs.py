"""Static coverage test; no dependency on Pillow or host font installs."""
import pathlib
import re
import unittest

UI = pathlib.Path(__file__).resolve().parents[1] / "ui"


class GlyphTest(unittest.TestCase):
    def setUp(self):
        points = (UI / "font_codepoints.h").read_text(encoding="utf-8")
        match = re.search(r"font_codepoints\[\]=\{([^}]+)\}", points)
        self.codes = [int(x) for x in match.group(1).split(",")]
        self.data = (UI / "font_data.h").read_text(encoding="utf-8")

    def atlas(self, name):
        match = re.search(rf"{name}_g\[\]=\{{(.*?)\}};", self.data)
        rows = [tuple(map(int, row.split(","))) for row in re.findall(r"\{([^{}]+)\}", match.group(1))]
        self.assertEqual(len(rows), len(self.codes), name)
        return dict(zip(self.codes, rows))

    def test_ui_strings_have_renderable_glyphs(self):
        self.assertEqual(self.codes[:95], list(range(32, 127)))
        self.assertEqual(len(set(self.codes)), len(self.codes))
        source = (UI / "panel.c").read_text(encoding="utf-8")
        # All C string literals, including formatting templates and array labels.
        literals = re.findall(r'"((?:[^"\\]|\\.)*)"', source)
        self.assertTrue(any("Relâcher" in literal for literal in literals))
        for name in ("small", "medium", "title"):
            atlas = self.atlas(name)
            missing = sorted({ch for literal in literals for ch in literal
                              if not atlas.get(ord(ch), (0, 0, 0, 0, 0, 0))[-1]})
            self.assertFalse(missing, f"{name}: glyphs absent: {missing}")
            for literal in literals:
                for ch in literal:
                    if ch != " ":
                        self.assertGreater(atlas[ord(ch)][1] * atlas[ord(ch)][2], 0, ch)

    def test_numeric_fonts_cover_actual_formats_and_fallback(self):
        for name, chars in (("large", "0123456789 W%.:-?"),
                            ("clock", "0123456789:-?")):
            atlas = self.atlas(name)
            for ch in chars:
                self.assertGreater(atlas[ord(ch)][-1], 0, f"{name}: {ch}")
