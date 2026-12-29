import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from comdat_any import drop, source_key


class ComdatTest(unittest.TestCase):
    def test_repeated_drop_preserves_section_after_string_table(self):
        with tempfile.TemporaryDirectory() as directory:
            obj = Path(directory) / "copy.obj"
            header = struct.pack("<HHIIIHH", 0x8664, 1, 0, 74, 1, 0, 0)
            section = struct.pack("<8sIIIIIIHHI", b".text", 0, 0, 4, 60, 64, 0, 1, 0, 0)
            relocation = struct.pack("<IIH", 0, 0, 4)
            symbol = struct.pack("<8sIhHBB", b"copy", 0, 1, 0x20, 2, 0)
            obj.write_bytes(header + section + bytes(4) + relocation + symbol + struct.pack("<I", 4))
            self.assertEqual(drop(obj, {"copy"}), 1)
            linked = obj.read_bytes() + b"d2exp.mpq\0"
            self.assertEqual(struct.unpack_from("<I", linked, 68)[0], 1)
            obj.write_bytes(linked)
            self.assertEqual(drop(obj, {"copy"}), 0)
            self.assertEqual(obj.read_bytes(), linked)

    def test_main_sources_match_in_both_programs(self):
        for program in ("Game", "replay_engine"):
            self.assertEqual(source_key("build/%s.dir/Release/Main.obj" % program), source_key("Source/Main/Main.cpp"))


if __name__ == "__main__":
    unittest.main()
