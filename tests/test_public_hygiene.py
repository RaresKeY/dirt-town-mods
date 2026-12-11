"""Ensure repository hygiene, clean-room boundaries, and committed spec integrity."""

from __future__ import annotations

import importlib.util
from pathlib import Path
import re
import subprocess
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[1]
LOCAL_AUDIT = ROOT / ".local" / "audit_public_tree.py"

GENERIC_FORBIDDEN_EXTENSIONS = {
    ".exe", ".dll", ".dxil", ".dxilpatch", ".dtmat", ".pack", ".patch", ".zip", ".7z", ".rar",
    ".so", ".lib", ".o", ".obj", ".elf", ".bin", ".pyc", ".pyo", ".png", ".jpg", ".mp4", ".bend",
}
FORBIDDEN_LOCAL_ONLY_PATHS = ("laws/", "AGENTS.md", "CLAUDE.md")
DOCUMENTATION_PNGS = {
    "docs/download-bundle-guide.png",
    "mods/core-optimizations/core-optimizations-benchmarks.png",
    "mods/multiplayer-optimizations/multiplayer-optimizations-benchmarks.png",
    "mods/outlines/outlines-benchmarks.png",
    "mods/qh400-helicopter/qh400-showcase.png",
    "mods/core-optimizations/tow-chain-benchmarks.png",
    "mods/core-optimizations/tow-chain-benchmarks-v2.png",
    "mods/core-optimizations/tow-chain-benchmarks-v3.png",
}
LOADER_MEDIA_PNG_RE = re.compile(
    r"^(?:loader/media|mods/[a-z0-9][a-z0-9_-]{0,47}/media)/[a-z0-9][a-z0-9._-]{0,63}\.png$"
)


def _generic_audit_tree(repo: Path) -> list[str]:
    res = subprocess.run(
        ["git", "-C", str(repo), "ls-files", "--cached", "--others", "--exclude-standard", "-z"],
        check=True,
        capture_output=True,
    )
    findings: list[str] = []
    for rel in (p for p in res.stdout.decode("utf-8").split("\0") if p):
        path = repo / rel
        if not path.is_file():
            continue
        if any(rel == p or rel.startswith(p) for p in FORBIDDEN_LOCAL_ONLY_PATHS):
            findings.append(f"{rel}: local-only file must not be tracked in public repo")
            continue
        if path.suffix.lower() in GENERIC_FORBIDDEN_EXTENSIONS:
            if (rel in DOCUMENTATION_PNGS or LOADER_MEDIA_PNG_RE.fullmatch(rel)) and path.read_bytes().startswith(b"\x89PNG\r\n\x1a\n"):
                continue
            findings.append(f"{rel}: forbidden tracked binary/media extension {path.suffix}")
            continue
        raw = path.read_bytes()
        if raw[:2] == b"MZ" or raw[:4] == b"\x7fELF" or raw[:4] == b"DXBC":
            findings.append(f"{rel}: forbidden binary header {raw[:4]!r}")
    return findings


class TestPublicHygiene(unittest.TestCase):
    def test_source_tree_clean(self):
        if LOCAL_AUDIT.is_file():
            spec = importlib.util.spec_from_file_location("audit_public_tree", LOCAL_AUDIT)
            assert spec and spec.loader
            mod = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(mod)
            findings = mod.audit_tree(ROOT)
        else:
            findings = _generic_audit_tree(ROOT)
        self.assertEqual(findings, [], "Hygiene audit failed:\n" + "\n".join(findings))

    def test_specs_index_valid_and_not_ignored(self):
        index = ROOT / "specs/_readme.md"
        self.assertTrue(index.is_file())
        text = index.read_text(encoding="utf-8")
        links = re.findall(r"\]\(([^)]+\.md)\)", text)
        self.assertGreaterEqual(len(links), 3)
        for rel in links:
            self.assertTrue((index.parent / rel).is_file(), f"Broken spec link: {rel}")
        chk = subprocess.run(["git", "-C", str(ROOT), "check-ignore", "specs/_readme.md"], capture_output=True, text=True)
        self.assertNotEqual(chk.returncode, 0, "specs/_readme.md must not be git-ignored")

    def test_local_dist_audit_enforces_bundle_at_top(self):
        if not LOCAL_AUDIT.is_file():
            return
        spec = importlib.util.spec_from_file_location("audit_public_tree_dist", LOCAL_AUDIT)
        assert spec and spec.loader
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)

        def make_dist(d: Path, names: list[str]) -> None:
            d.mkdir(parents=True, exist_ok=True)
            sums = []
            for name in sorted(names):
                zp = d / name
                with zipfile.ZipFile(zp, "w") as zf:
                    zf.writestr("README.md", f"clean {name}\n")
                sums.append(f"{'0' * 64}  {name}\n")
            (d / "SHA256SUMS").write_text("".join(sums), encoding="utf-8")

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            ok = root / "ok"
            make_dist(ok, [
                "dirt-town-all-mods-bundle-0.5.1-rc2-b27184849-windows-x64.zip",
                "dirt-town-all-mods-bundle-0.5.1-rc2-b27184849.zip",
                "dirt-town-asset-overlay-0.2.0-b27184849.zip",
            ])
            self.assertEqual(mod.audit_dist(ok), [])

            missing = root / "missing"
            make_dist(missing, [
                "dirt-town-asset-overlay-0.2.0-b27184849.zip",
                "dirt-town-native-mod-loader-0.5.1-b27184849-windows-x64.zip",
            ])
            self.assertTrue(any("All-in-One Bundle" in f for f in mod.audit_dist(missing)))
            self.assertEqual(mod.audit_dist(missing, allow_partial_dev=True), [])

            bad_order = root / "bad_order"
            make_dist(bad_order, [
                "00-top-stealer.zip",
                "dirt-town-all-mods-bundle-0.5.1-rc2-b27184849-windows-x64.zip",
                "dirt-town-all-mods-bundle-0.5.1-rc2-b27184849.zip",
            ])
            self.assertTrue(any("top of GitHub Releases" in f for f in mod.audit_dist(bad_order)))


if __name__ == "__main__":
    unittest.main(verbosity=2)
