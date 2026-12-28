"""Pure Python tests. No models, audio devices or screen capture required."""
from pathlib import Path
import sys
from types import SimpleNamespace
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "app"))
from reader import paragraphs
from translate import split_text, translate, translate_blocks


def line(text, y, height, width):
    box = SimpleNamespace(x=10, y=y, height=height, width=width)
    return SimpleNamespace(text=text, words=[SimpleNamespace(bounding_rect=box)])


class TextTest(unittest.TestCase):
    def test_titles_and_wraps(self):
        lines = [
            line("Welcome to the library", 0, 28, 315),
            line("The new library opens next week.", 47, 21, 365),
            line("People can borrow books for free and", 78, 21, 390),
            line("take them home.", 109, 21, 165),
        ]
        self.assertEqual(paragraphs(lines).splitlines(), [
            "Welcome to the library", "The new library opens next week.",
            "People can borrow books for free and take them home.",
        ])

    def test_abbreviations(self):
        self.assertEqual(list(split_text("Dr. Lee is here. What time is it?")),
                         ["Dr. Lee is here.", "What time is it?"])

    def test_very_long_line(self):
        text = "word " * 155
        parts = list(split_text(text))
        self.assertTrue(all(len(x) <= 330 for x in parts))
        self.assertEqual(" ".join(parts), text.strip())

    def test_literal_data(self):
        self.assertEqual(translate("https://example.com/help"), "https://example.com/help")
        self.assertEqual(translate("Sign in"), "登录")
        self.assertEqual(translate("2026"), "2026")

    def test_cancellation(self):
        events = []
        translate_blocks("Home\nSearch\nSave", lambda: bool(events),
                         lambda items, done: events.append((items, done)))
        self.assertEqual(events, [([("Home", "首页"), ("Search", "搜索")], False)])


if __name__ == "__main__":
    unittest.main()
