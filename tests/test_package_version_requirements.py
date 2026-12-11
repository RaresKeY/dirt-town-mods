"""Headless author checks for mod dependency constraints."""

from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
import json
from pathlib import Path
import sys
from types import SimpleNamespace
import unittest
from unittest.mock import patch


LOADER_DIR = Path(__file__).resolve().parents[1] / "loader"
if str(LOADER_DIR) not in sys.path:
    sys.path.insert(0, str(LOADER_DIR))

import core
import main as cli
import package_check


def _package(mod_id, *, requires=(), floors=(), provides_services=(), requires_services=()):
    return SimpleNamespace(
        id=mod_id, name=mod_id.title(), version="1.0.0", kind="plugin",
        requires=requires, requires_versions=floors, conflicts=(), providers=(),
        provides_services=provides_services, requires_services=requires_services,
        is_native=True, supported_builds=(), steam_build_id="", steam_app_id="5275590",
    )


class TestPackageVersionRequirements(unittest.TestCase):
    def setUp(self):
        self.consumer = _package("consumer", requires=("dep",), floors=(("dep", "1.2.3"),))
        self.provider = _package("dep")
        self.label = self.enterContext(patch.object(core, "mod_requirement_label", return_value=None, create=True))
        self.import_package = self.enterContext(patch.object(core, "import_mod_source"))
        self.check_builds = self.enterContext(patch.object(package_check, "_check_builds"))
        self.enterContext(patch.object(cli, "run_gui", side_effect=AssertionError("Unexpected GUI entry point")))

    def _invoke(self, *arguments):
        output, error = StringIO(), StringIO()
        with redirect_stdout(output), redirect_stderr(error):
            code = cli.main(["check-package", "consumer.zip", *arguments])
        return code, output.getvalue(), error.getvalue()

    def test_compatible_provider_and_raw_minimum_pairs_in_json(self):
        self.import_package.side_effect = (self.consumer, self.provider)
        code, output, error = self._invoke("--dependency", "dep.zip", "--json")
        self.assertEqual((code, error), (0, ""))
        report = json.loads(output)
        self.assertTrue(report["valid"])
        self.assertEqual(report["requires"], ["dep"])
        self.assertEqual(report["requires_versions"], [["dep", "1.2.3"]])
        self.label.assert_called_once_with(self.consumer, "dep", self.provider)
        self.assertEqual(self.check_builds.call_args.args[0], [self.consumer, self.provider])

    def test_text_lists_required_versions_and_reports_incompatible_provider(self):
        self.import_package.side_effect = (self.consumer, self.provider)
        self.label.return_value = "dep >= 1.2.3 (found 1.0.0)"
        code, output, error = self._invoke("--dependency", "old-dep.zip")
        self.assertEqual(code, 1)
        self.assertIn("Requires dep >= 1.2.3.", output)
        self.assertIn("consumer requires dep >= 1.2.3 (found 1.0.0). Supply a compatible package with --dependency.", error)
        self.assertIn("Package check failed.", output)

    def test_missing_provider_uses_the_shared_label_and_keeps_legacy_message(self):
        for consumer, label in (
            (self.consumer, "dep >= 1.2.3"),
            (_package("consumer", requires=("dep",)), "dep"),
        ):
            with self.subTest(label=label):
                self.import_package.return_value = consumer
                self.label.reset_mock()
                self.label.return_value = label
                code, output, error = self._invoke("--json")
                self.assertEqual((code, error), (1, ""))
                self.assertEqual(json.loads(output)["errors"], [
                    f"consumer requires {label}. Supply its package with --dependency.",
                ])
                self.label.assert_called_once_with(consumer, "dep", None)

    def test_incompatible_transitive_version_keeps_cycle_detection(self):
        provider = _package("dep", requires=("shared",), floors=(("shared", "2.0.0"),))
        shared = _package("shared", requires=("consumer",))
        self.import_package.side_effect = (self.consumer, provider, shared)
        self.label.side_effect = (None, "shared >= 2.0.0 (found 1.0.0)", None)
        code, output, error = self._invoke("--dependency", "dep.zip", "--dependency", "shared.zip", "--json")
        self.assertEqual((code, error), (1, ""))
        report = json.loads(output)
        self.assertIn("dep requires shared >= 2.0.0 (found 1.0.0). Supply a compatible package with --dependency.", report["errors"])
        self.assertTrue(any(message.startswith("Dependency cycle: ") for message in report["errors"]))
        self.label.assert_any_call(provider, "shared", shared)
        self.assertEqual(self.check_builds.call_args.args[0], [self.consumer, provider, shared])

    def test_service_advertisements_and_requirements_in_text_and_json(self):
        consumer = _package(
            "consumer", requires=("dep",), provides_services=(("dt.consumer", 3),),
            requires_services=(("dep", "dt.input", 2),),
        )
        provider = _package("dep", provides_services=(("dt.input", 2),))
        self.import_package.side_effect = (consumer, provider, consumer, provider)
        code, output, error = self._invoke("--dependency", "dep.zip", "--json")
        self.assertEqual((code, error), (0, ""))
        report = json.loads(output)
        self.assertEqual(report["provides_services"], [["dt.consumer", 3]])
        self.assertEqual(report["requires_services"], [["dep", "dt.input", 2]])
        code, output, error = self._invoke("--dependency", "dep.zip")
        self.assertEqual((code, error), (0, ""))
        self.assertIn("Advertises native service dt.consumer v3.", output)
        self.assertIn("Requires native service dt.input v2 or later from dep.", output)

    def test_reports_the_shared_service_requirement_failure(self):
        consumer = _package("consumer", requires=("dep",), requires_services=(("dep", "dt.input", 2),))
        provider = _package("dep", provides_services=(("dt.input", 1),))
        self.import_package.side_effect = (consumer, provider)
        self.label.return_value = "dep (dt.input >= 2, advertised 1)"
        code, output, error = self._invoke("--dependency", "dep.zip", "--json")
        self.assertEqual((code, error), (1, ""))
        self.label.assert_called_once_with(consumer, "dep", provider)
        self.assertEqual(json.loads(output)["errors"], [
            "consumer requires dep (dt.input >= 2, advertised 1). Supply a compatible package with --dependency.",
        ])


if __name__ == "__main__":
    unittest.main()
