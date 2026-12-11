from pathlib import Path
import stat
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch


sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "loader"))

from steam import APP_ID, WorkshopInstall, discover_workshop_installations


class WorkshopInstallTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()
        self.steamapps = self.root / "selected/steamapps"
        self.game = self.steamapps / "common/Dirt Town"
        self.game.mkdir(parents=True)
        self.workshop = self.steamapps / "workshop"
        self.cache = self.workshop / "content" / APP_ID
        self.cache.mkdir(parents=True)
        self.receipt = self.workshop / f"appworkshop_{APP_ID}.acf"

    def write_receipt(self, installed: str, *, appid: str = APP_ID) -> None:
        self.receipt.write_text(
            f'"AppWorkshop" {{ "AppID" "{appid}" '
            f'"WorkshopItemsInstalled" {{ {installed} }} '
            '"WorkshopItemDetails" { "611" {} } }',
            encoding="utf-8",
        )

    def make_link(self, link: Path, target: Path, *, directory: bool = False) -> None:
        try:
            link.symlink_to(target, target_is_directory=directory)
        except (NotImplementedError, OSError) as error:
            self.skipTest(f"Cannot create a filesystem link: {error}")

    def test_combines_recorded_and_unrecorded_items_in_selected_library(self):
        self.write_receipt('"10" { "manifest" "510" } "30" {} "11" "bad receipt entry"')
        (self.cache / "10").mkdir()
        (self.cache / "2").mkdir()
        (self.cache / "11").mkdir()
        (self.workshop / "content" / "123" / "9").mkdir(parents=True)
        (self.root / "other/steamapps/workshop/content" / APP_ID / "7").mkdir(parents=True)
        receipt_before = self.receipt.read_bytes()

        self.assertEqual(
            discover_workshop_installations(self.game),
            [
                WorkshopInstall("2", self.cache / "2", False),
                WorkshopInstall("10", self.cache / "10", True),
                WorkshopInstall("11", self.cache / "11", False),
                WorkshopInstall("30", self.cache / "30", True),
            ],
        )
        self.assertFalse((self.cache / "30").exists())
        self.assertEqual(list((self.cache / "10").iterdir()), [])
        self.assertEqual(self.receipt.read_bytes(), receipt_before)

    def test_missing_invalid_and_oversized_receipts_leave_cache_unrecorded(self):
        (self.cache / "23").mkdir()
        expected = [WorkshopInstall("23", self.cache / "23", False)]
        self.assertEqual(discover_workshop_installations(self.game), expected)

        self.write_receipt('"23" {}', appid="111")
        self.assertEqual(discover_workshop_installations(self.game), expected)
        for data in (b'"AppWorkshop" {', b'\xff', b" " * ((2 << 20) + 1)):
            with self.subTest(data_size=len(data)):
                self.receipt.write_bytes(data)
                self.assertEqual(discover_workshop_installations(self.game), expected)

    def test_records_can_exist_before_the_cache_directories(self):
        self.cache.rmdir()
        self.cache.parent.rmdir()
        self.write_receipt('"15" {}')
        self.assertEqual(
            discover_workshop_installations(self.game),
            [WorkshopInstall("15", self.cache / "15", True)],
        )
        self.assertFalse(self.cache.parent.exists())

    def test_ids_must_be_canonical_positive_unsigned_64_bit_values(self):
        valid = "18446744073709551615"
        invalid_ids = ("0", "001", "-1", "١", "18446744073709551616", "123456789012345678901")
        for item_id in (*invalid_ids, valid):
            (self.cache / item_id).mkdir()
        (self.cache / "9").write_text("plain file")
        self.write_receipt(" ".join(f'"{item_id}" {{}}' for item_id in (*invalid_ids, valid, "9")))

        self.assertEqual(discover_workshop_installations(self.game), [WorkshopInstall(valid, self.cache / valid, True)])

    def test_linked_receipt_and_item_paths_are_not_used(self):
        foreign = self.root / "foreign"
        foreign.mkdir()
        self.write_receipt('"5" {} "18" {}')
        self.make_link(self.cache / "5", foreign, directory=True)
        self.make_link(self.cache / "18", foreign / "missing", directory=True)
        self.assertEqual(discover_workshop_installations(self.game), [])

        other_receipt = foreign / self.receipt.name
        self.receipt.rename(other_receipt)
        self.make_link(self.receipt, other_receipt)
        (self.cache / "88").mkdir()
        self.assertEqual(discover_workshop_installations(self.game), [WorkshopInstall("88", self.cache / "88", False)])

    def test_linked_cache_ancestors_are_not_used(self):
        self.write_receipt('"45" {}')
        self.cache.rmdir()
        relocated = self.root / "external-cache"
        (relocated / "45").mkdir(parents=True)
        self.make_link(self.cache, relocated, directory=True)
        self.assertEqual(discover_workshop_installations(self.game), [])
        self.cache.unlink()

        moved_workshop = self.root / "external-workshop"
        self.workshop.rename(moved_workshop)
        self.make_link(self.workshop, moved_workshop, directory=True)
        self.assertEqual(discover_workshop_installations(self.game), [])

    def test_reparse_directories_are_rejected_without_following_them(self):
        self.write_receipt('"45" {}')
        (self.cache / "45").mkdir()
        real_lstat = Path.lstat

        def lstat(path):
            if path == self.cache:
                return SimpleNamespace(st_mode=stat.S_IFDIR, st_file_attributes=stat.FILE_ATTRIBUTE_REPARSE_POINT)
            return real_lstat(path)

        with patch.object(Path, "lstat", lstat):
            self.assertEqual(discover_workshop_installations(self.game), [])

    def test_nonsteam_and_linked_selected_paths_are_outside_discovery_scope(self):
        self.write_receipt('"12" {}')
        other = self.root / "other/common/Dirt Town"
        other.mkdir(parents=True)
        self.assertEqual(discover_workshop_installations(other), [])
        self.assertEqual(discover_workshop_installations(self.game / "missing"), [])

        linked_library = self.root / "linked"
        self.make_link(linked_library, self.steamapps.parent, directory=True)
        self.assertEqual(discover_workshop_installations(linked_library / self.game.relative_to(self.steamapps.parent)), [])


if __name__ == "__main__":
    unittest.main()
