"""Host tests for tools/flasher.py against a simulated player in recovery mode.

    ..\\toolchains\\.venv\\Scripts\\python.exe tests\\test_flasher.py
"""
import struct
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))

import flasher


class FakePlayer:
    def __init__(self, fail_write_at=None, corrupt_sector=None, bad_status=False):
        self.disk = {}
        self.pending = None
        self.replies = []
        self.commands = []
        self.fail_write_at = fail_write_at
        self.corrupt_sector = corrupt_sector
        self.bad_status = bad_status
        self.reset_seen = False
        self.identified = set()

    def _status(self, tag, result=0):
        return struct.pack("<IIIB", 0x53425355, tag, 0, 1 if self.bad_status else result)

    def send(self, data):
        if self.pending is not None:
            lba, tag = self.pending
            self.pending = None
            for index in range(len(data) // 512):
                self.disk[lba + index] = data[index * 512:(index + 1) * 512]
            failed = self.fail_write_at is not None and lba <= self.fail_write_at < lba + 16
            failed = failed or self.identified != {0x1A, 0x1B}
            self.replies.append(self._status(tag, 1 if failed else 0))
            return
        signature, tag, length, flags, _, size = struct.unpack("<IIIBBB", data[:15])
        block = data[15:]
        assert signature == 0x43425355 and len(data) == 31
        opcode = block[0]
        lba = struct.unpack(">I", block[2:6])[0]
        sectors = struct.unpack(">H", block[7:9])[0]
        self.commands.append((opcode, flags, size, length, lba, sectors))
        if opcode == 0x15:
            self.pending = (lba, tag)
        elif opcode == 0x14:
            chunk = b"".join(self.disk.get(lba + index, bytes(512)) for index in range(sectors))
            if self.corrupt_sector is not None and lba <= self.corrupt_sector < lba + sectors:
                offset = (self.corrupt_sector - lba) * 512
                chunk = chunk[:offset] + bytes([chunk[offset] ^ 1]) + chunk[offset + 1:]
            self.replies += [chunk, self._status(tag)]
        elif opcode in (0x1A, 0x1B):
            self.identified.add(opcode)
            self.replies += [bytes(512 if opcode == 0x1A else 16), self._status(tag)]
        elif opcode == 0xFF:
            self.reset_seen = True
            self.replies.append(self._status(tag))

    def receive(self, length):
        return self.replies.pop(0)[:length]


def image(seed=7):
    data = bytearray((index * seed + index // 512) & 0xFF for index in range(flasher.IMAGE_BYTES))
    data[0x10:0x18] = b"Rockchip"
    data[0x1F8:0x200] = b"RKnanoFW"
    return bytes(data)


class FlasherTest(unittest.TestCase):
    def run_flash(self, player, data=None):
        steps = []
        flasher.flash(flasher.Rockusb(player), data or image(),
                      lambda fraction, text: steps.append((fraction, text)))
        return steps

    def test_both_slots_hold_the_image_and_the_player_is_restarted(self):
        player = FakePlayer()
        data = image()
        steps = self.run_flash(player, data)
        sectors = len(data) // 512
        for base in flasher.SLOTS:
            written = b"".join(player.disk[base + index] for index in range(sectors))
            self.assertEqual(written, data[:sectors * 512])
        self.assertEqual(len(player.disk), 2 * sectors)
        self.assertTrue(player.reset_seen)
        fractions = [fraction for fraction, _ in steps]
        self.assertEqual(fractions, sorted(fractions))
        self.assertEqual(steps[-1], (1.0, "Done"))

    def test_command_blocks_follow_the_rockusb_layout(self):
        player = FakePlayer()
        self.run_flash(player)
        writes = [command for command in player.commands if command[0] == 0x15]
        reads = [command for command in player.commands if command[0] == 0x14]
        self.assertTrue(all(flags == 0 and size == 10 and length == sectors * 512
                            for _, flags, size, length, _, sectors in writes))
        self.assertTrue(all(flags == 0x80 and size == 10 and length == sectors * 512
                            for _, flags, size, length, _, sectors in reads))
        self.assertEqual(player.commands[-1][:3], (0xFF, 0, 6))
        self.assertTrue(all(sectors <= flasher.CHUNK_SECTORS for *_, sectors in writes))
        self.assertEqual([command[:3] for command in player.commands[:2]],
                         [(0x1B, 0x80, 6), (0x1A, 0x80, 6)])

    def test_a_mismatch_on_read_back_stops_before_the_restart(self):
        player = FakePlayer(corrupt_sector=flasher.SLOTS[1] + 700)
        with self.assertRaisesRegex(flasher.FlashError, "slot 2 differs"):
            self.run_flash(player)
        self.assertFalse(player.reset_seen)

    def test_a_refused_write_stops_with_its_sector(self):
        player = FakePlayer(fail_write_at=48)
        with self.assertRaisesRegex(flasher.FlashError, "write at sector 48"):
            self.run_flash(player)
        self.assertFalse(player.reset_seen)

    def test_wrong_files_are_refused_before_anything_is_written(self):
        player = FakePlayer()
        bad_size = image()[:-4]
        no_magic = bytearray(image())
        no_magic[0x1F8:0x200] = bytes(8)
        for data in (bad_size, bytes(no_magic), bytes(flasher.IMAGE_BYTES)):
            with self.assertRaises(flasher.FlashError):
                self.run_flash(player, data)
        self.assertEqual(player.commands, [])

    def test_a_real_built_image_passes_the_check(self):
        built = sorted((ROOT / "out").glob("DP3_V*_standalone.IMG"))
        if not built:
            self.skipTest("no built image in out/")
        self.assertEqual(len(flasher.check_image(built[-1].read_bytes())) % 512, 0)


class CardFilesTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.source = Path(temp.name) / "sdcard"
        self.card = Path(temp.name) / "card"
        self.source.mkdir()
        self.card.mkdir()
        for name in flasher.CARD_FILES:
            (self.source / name).write_bytes(b"new " + name.encode())

    def test_a_fresh_card_gets_every_file_in_its_root(self):
        actions = flasher.copy_card_files(self.source, self.card)
        self.assertEqual(actions, [(name, True) for name in flasher.CARD_FILES])
        for name in flasher.CARD_FILES:
            self.assertEqual((self.card / name).read_bytes(), b"new " + name.encode())

    def test_settings_and_library_on_the_card_survive_an_update(self):
        for name in flasher.CARD_FILES:
            (self.card / name).write_bytes(b"old " + name.encode())
        actions = dict(flasher.copy_card_files(self.source, self.card))
        self.assertEqual((self.card / "kanofw.sav").read_bytes(), b"old kanofw.sav")
        self.assertEqual((self.card / "kanofw.lib").read_bytes(), b"old kanofw.lib")
        self.assertEqual((self.card / "kanofw.c1").read_bytes(), b"new kanofw.c1")
        self.assertEqual((self.card / "extra.fnt").read_bytes(), b"new extra.fnt")
        self.assertEqual(actions, {"kanofw.sav": False, "kanofw.lib": False,
                                   "kanofw.c1": True, "extra.fnt": True})

    def test_unchanged_files_are_not_rewritten(self):
        flasher.copy_card_files(self.source, self.card)
        actions = flasher.copy_card_files(self.source, self.card)
        self.assertEqual(actions, [(name, False) for name in flasher.CARD_FILES])

    def test_files_kept_in_the_kanofw_folder_are_updated_there(self):
        (self.card / "kanofw").mkdir()
        (self.card / "kanofw" / "kanofw.c1").write_bytes(b"old")
        actions = dict(flasher.copy_card_files(self.source, self.card))
        self.assertEqual((self.card / "kanofw" / "kanofw.c1").read_bytes(), b"new kanofw.c1")
        self.assertFalse((self.card / "kanofw.c1").exists())
        self.assertTrue(actions[str(Path("kanofw") / "kanofw.c1")])

    def test_a_missing_source_file_stops_before_anything_is_copied(self):
        (self.source / "extra.fnt").unlink()
        with self.assertRaisesRegex(flasher.FlashError, "extra.fnt"):
            flasher.copy_card_files(self.source, self.card)
        self.assertEqual(list(self.card.iterdir()), [])


if __name__ == "__main__":
    unittest.main()
