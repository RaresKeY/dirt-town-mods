"""Unit tests for scripts/check_release_readiness.py using clean synthetic fixtures."""

from __future__ import annotations

import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import check_release_readiness as checker  # noqa: E402


def _make_synthetic_repo(root: Path, *, supported_shas_cap: int = 256, release_tag: str = "v1.0.0") -> tuple[Path, str, str]:
    sha_a = "a" * 64
    sha_b = "b" * 64
    (root / "sdk").mkdir(parents=True)
    (root / "sdk/dt_stock_builds.h").write_text(checker.render_header({
        sha_a: ("100001", "stock-a.sha256"), sha_b: ("100002", "stock-b.sha256")
    }), encoding="ascii")
    (root / "loader").mkdir(parents=True)
    (root / "scripts").mkdir(parents=True)
    (root / "host").mkdir(parents=True)
    (root / "mods" / "alpha").mkdir(parents=True)
    (root / "specs").mkdir(parents=True)

    (root / "loader" / "verify.py").write_text(
        f'KNOWN_STOCK_BUILDS = {{{sha_a!r}: ("100001", "stock-a.sha256"), {sha_b!r}: ("100002", "stock-b.sha256")}}\n'
        'KNOWN_BUILD_LABELS = {"100001": "Public 100001", "100002": "Staging 100002"}\n',
        encoding="utf-8",
    )
    (root / "loader" / "core.py").write_text(f'LOADER_VERSION = "{release_tag.lstrip("v")}"\n', encoding="utf-8")
    (root / "loader" / "stock-a.sha256").write_text(f"{sha_a}  dirttown.exe\n", encoding="utf-8")
    (root / "loader" / "stock-b.sha256").write_text(f"{sha_b}  dirttown.exe\n", encoding="utf-8")
    (root / "scripts" / "release_policy.py").write_text(
        "HELD_RELEASE_MOD_IDS = frozenset()\nPARTIAL_SUPPORT_BUILDS = {}\n",
        encoding="utf-8",
    )
    (root / "scripts" / "verify_plugin_offsets.py").write_text(
        f'BUILD_SHAS = {{"100001": {sha_a!r}, "100002": {sha_b!r}}}\nAUDITED_MODS = ("alpha",)\n',
        encoding="utf-8",
    )
    (root / "host" / "host_core.h").write_text(
        f"struct D {{ char supported_shas[{supported_shas_cap}]; }};\n",
        encoding="utf-8",
    )
    (root / "mods" / "alpha" / "mod.json").write_text(
        json.dumps(
            {
                "schema": 2,
                "id": "alpha",
                "steam_build_id": "100001",
                "stock_exe_sha256": sha_a,
                "supported_steam_builds": ["100001", "100002"],
                "supported_exe_sha256": [sha_a, sha_b],
                "plugin": {"dll": "alpha.dll", "abi_version": 1},
            },
            indent=2,
        ) + "\n",
        encoding="utf-8",
    )
    (root / "loader" / "native-hook-catalog.json").write_text(
        json.dumps(
            {
                "schema": 1,
                "release": release_tag,
                "builds": {
                    sha_a: {"build_id": "100001", "mods": {"<host>": {}, "alpha": {}}},
                    sha_b: {"build_id": "100002", "mods": {"<host>": {}, "alpha": {}}},
                },
            }
        ) + "\n",
        encoding="utf-8",
    )
    for rel in ("README.md", "PROVENANCE.md", "specs/mod-loader.md"):
        (root / rel).write_text("Supports 100001 and 100002.\n", encoding="utf-8")
    (root / "specs" / "_readme.md").write_text(
        "Builds 100001 and 100002.\n- [Loader](mod-loader.md)\n",
        encoding="utf-8",
    )
    subprocess.run(["git", "-C", str(root), "init", "-q"], check=True)
    return root, sha_a, sha_b


class TestReleaseReadiness(unittest.TestCase):
    def test_checker_loads_by_filename_without_a_scripts_path(self):
        subprocess.run(
            [sys.executable, "-I", "-B", "-c",
             "import runpy,sys; assert callable(runpy.run_path(sys.argv[1])['render_header'])",
             str(ROOT / "scripts/check_release_readiness.py")],
            cwd=ROOT.parent,
            check=True,
        )

    def test_repository_build_and_manifest_parity(self):
        findings = checker.check_build_and_manifest_parity(ROOT)
        self.assertEqual(findings, [], "Parity check failed:\n" + "\n".join(findings))

    def test_audited_packages_cannot_disappear_or_change_schema(self):
        with tempfile.TemporaryDirectory() as td:
            repo, _, _ = _make_synthetic_repo(Path(td))
            manifest = repo / "mods/alpha/mod.json"
            manifest.write_text('{"id":"alpha","schema":1}', encoding="utf-8")
            self.assertTrue(any("schema 2" in f for f in checker.check_build_and_manifest_parity(repo)))
            manifest.unlink()
            self.assertTrue(any("missing audited" in f for f in checker.check_build_and_manifest_parity(repo)))
            (repo / "sdk/dt_stock_builds.h").write_text("", encoding="ascii")
            self.assertTrue(any("regenerate" in f for f in checker.check_build_and_manifest_parity(repo)))

    def test_detects_missing_build_mismatch_overflow_and_stale_catalog(self):
        with tempfile.TemporaryDirectory() as td:
            repo, sha_a, _sha_b = _make_synthetic_repo(Path(td))
            self.assertEqual(checker.check_build_and_manifest_parity(repo), [])

            manifest = repo / "mods" / "alpha" / "mod.json"
            data = json.loads(manifest.read_text(encoding="utf-8"))
            data["supported_steam_builds"] = ["100001"]
            data["supported_exe_sha256"] = [sha_a]
            manifest.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
            findings = checker.check_build_and_manifest_parity(repo)
            self.assertTrue(any("build matrix drift" in f for f in findings), findings)

        with tempfile.TemporaryDirectory() as td:
            repo, _sha_a, _sha_b = _make_synthetic_repo(Path(td))
            (repo / "loader" / "stock-b.sha256").write_text(("c" * 64) + "  dirttown.exe\n", encoding="utf-8")
            findings = checker.check_build_and_manifest_parity(repo)
            self.assertTrue(any("dirttown.exe digest" in f for f in findings), findings)

        with tempfile.TemporaryDirectory() as td:
            repo, _sha_a, _sha_b = _make_synthetic_repo(Path(td), supported_shas_cap=64)
            findings = checker.check_build_and_manifest_parity(repo)
            self.assertTrue(any("supported_shas[64]" in f for f in findings), findings)

        with tempfile.TemporaryDirectory() as td:
            repo, _sha_a, _sha_b = _make_synthetic_repo(Path(td), release_tag="v0.9.9")
            (repo / "loader" / "core.py").write_text('LOADER_VERSION = "1.0.0"\n', encoding="utf-8")
            findings = checker.check_build_and_manifest_parity(repo)
            self.assertTrue(any("release='v0.9.9' != 'v1.0.0'" in f for f in findings), findings)

    def test_clean_room_tree_catches_binary_header_and_key_marker(self):
        with tempfile.TemporaryDirectory() as td:
            repo = Path(td)
            subprocess.run(["git", "-C", str(repo), "init", "-q"], check=True)
            (repo / "good.txt").write_text("clean text\n", encoding="utf-8")
            self.assertEqual(checker.audit_clean_room_tree(repo), [])

            (repo / "bad_bin.txt").write_bytes(b"\x7fELFsynthetic")
            marker = "-----BEGIN " + "PRIVATE KEY-----"
            (repo / "bad_key.txt").write_text(marker + "\nplaceholder\n", encoding="utf-8")
            findings = checker.audit_clean_room_tree(repo)
            self.assertTrue(any("forbidden binary header" in f for f in findings), findings)
            self.assertTrue(any("private key header" in f for f in findings), findings)
            shutil.rmtree(repo / ".git", ignore_errors=True)


if __name__ == "__main__":
    unittest.main(verbosity=2)
