import sys
from pathlib import Path
import struct
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from extract_sm3_corpus import CTAB, programs


class Sm3Corpus(unittest.TestCase):
    def test_framed_unaligned_program(self):
        program = struct.pack("<5I", 0xFFFE0300, 0x0002FFFE, CTAB, 0, 0xFFFF)
        framed = struct.pack("<I", len(program)) + program
        self.assertEqual(list(programs(b"x" + framed + b"tail")), [program])
        self.assertEqual(list(programs(framed[:-4])), [])
        self.assertEqual(list(programs(program)), [])

    def test_comment_without_ctab_and_premature_end(self):
        for words in ((0xFFFE0300, 0x0002FFFE, 0, 0, 0xFFFF),
                      (0xFFFF0300, 0x0001FFFE, CTAB, 0xFFFF, 0xFFFF)):
            data = struct.pack("<5I", *words)
            self.assertEqual(list(programs(struct.pack("<I", len(data)) + data)), [])


if __name__ == "__main__":
    unittest.main()
