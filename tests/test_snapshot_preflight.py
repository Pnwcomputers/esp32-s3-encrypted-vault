"""Synthetic encrypted-tree preflight checks; no real card or secrets."""
from pathlib import Path
import shutil
import tempfile
from tools.verify_vault_snapshot import compare, main, SnapshotError


def fixture(root):
    root.mkdir()
    (root / "files").mkdir()
    (root / "vault.meta").write_bytes(b"synthetic wrapper")
    (root / "index.enc").write_bytes(b"synthetic index")
    (root / "files" / "fixture.enc").write_bytes(b"opaque ciphertext fixture")
    (root / "usb-drive.hdr").write_bytes(b"synthetic root")
    (root / "usb-00000.enc").write_bytes(b"synthetic segment")
    (root / ".unknown").write_bytes(b"keep unknown records")


def test_identical_and_changed():
    with tempfile.TemporaryDirectory() as tmp:
        a, b = Path(tmp) / "source", Path(tmp) / "copy"
        fixture(a)
        shutil.copytree(a, b)
        result = compare(a, b)
        assert result["files"] == 6 and not result["changed"]
        assert main([str(a), str(b)]) == 0
        (b / "usb-00000.enc").write_bytes(b"synthetic segmenT")
        assert compare(a, b)["changed"] == 1
        assert main([str(a), str(b)]) == 2


def test_missing_extra_and_pending():
    with tempfile.TemporaryDirectory() as tmp:
        a, b = Path(tmp) / "source", Path(tmp) / "copy"
        fixture(a)
        (a / "usb-drive.txn").write_bytes(b"unreplayed synthetic journal")
        shutil.copytree(a, b)
        assert main([str(a), str(b)]) == 3
        (b / "usb-drive.txn").unlink()
        (b / "extra.tmp").write_bytes(b"unexpected record")
        result = compare(a, b)
        assert result["missing"] == 1 and result["extra"] == 1
        assert main([str(a), str(b)]) == 2


def test_missing_metadata_even_if_identical():
    with tempfile.TemporaryDirectory() as tmp:
        a, b = Path(tmp) / "source", Path(tmp) / "copy"
        fixture(a)
        (a / "vault.meta").unlink()
        shutil.copytree(a, b)
        assert compare(a, b)["required_missing"] == 1
        assert main([str(a), str(b)]) == 3


def test_reject_same_nested_and_symlinks():
    with tempfile.TemporaryDirectory() as tmp:
        a, b = Path(tmp) / "source", Path(tmp) / "copy"
        fixture(a)
        shutil.copytree(a, b)
        for x, y in ((a, a), (a, a / "files")):
            try:
                compare(x, y)
            except SnapshotError:
                pass
            else:
                raise AssertionError("unsafe tree pairing accepted")
        try:
            (b / "link").symlink_to(a / "vault.meta")
        except (OSError, NotImplementedError):
            # Some Windows accounts cannot create symlinks.
            return
        try:
            compare(a, b)
        except SnapshotError:
            pass
        else:
            raise AssertionError("symbolic link accepted")


if __name__ == "__main__":
    test_identical_and_changed()
    test_missing_extra_and_pending()
    test_missing_metadata_even_if_identical()
    test_reject_same_nested_and_symlinks()
    print("Snapshot preflight checks passed")
