"""Offline preflight for mod packages and their required packages."""

from __future__ import annotations

from dataclasses import dataclass, field
from graphlib import CycleError, TopologicalSorter
from pathlib import Path
import tempfile
from typing import Sequence
from zipfile import BadZipFile

import core
import steam
from verify import KNOWN_STOCK_BUILDS, format_build_label


@dataclass
class BuildCheck:
    build_id: str
    label: str
    compatibility: list[core.ModBuildCompatibility]
    missing_shader_patches: list[str]


@dataclass
class PackageCheck:
    source: str
    mod_id: str = ""
    name: str = ""
    version: str = ""
    kind: str = ""
    requires: tuple[str, ...] = ()
    requires_versions: tuple[tuple[str, str], ...] = ()
    provides_services: tuple[tuple[str, int], ...] = ()
    requires_services: tuple[tuple[str, str, int], ...] = ()
    providers: list[str] = field(default_factory=list)
    untrusted_dlls: list[core.UntrustedDllEntry] = field(default_factory=list)
    builds: list[BuildCheck] = field(default_factory=list)
    errors: list[str] = field(default_factory=list)

    @property
    def valid(self) -> bool:
        return not self.errors


def known_build_ids() -> tuple[str, ...]:
    return tuple(sorted(build_id for build_id, _ in KNOWN_STOCK_BUILDS.values()))


def _required_packages(
    primary: core.ModPackage, packages: dict[str, core.ModPackage], errors: list[str],
) -> list[core.ModPackage]:
    selected = {primary.id: primary}
    pending = [primary]
    while pending:
        mod = pending.pop()
        for requirement in mod.requires:
            required = packages.get(requirement)
            label = core.mod_requirement_label(mod, requirement, required)
            if label is not None:
                action = "its package" if required is None else "a compatible package"
                errors.append(f"{mod.id} requires {label}. Supply {action} with --dependency.")
            if required is not None and requirement not in selected:
                selected[requirement] = required
                pending.append(required)
    try:
        TopologicalSorter({mod.id: mod.requires for mod in selected.values()}).prepare()
        core.check_mod_conflicts(list(selected.values()))
    except CycleError as error:
        errors.append(f"Dependency cycle: {' -> '.join(error.args[1])}.")
    except ValueError as error:
        errors.append(str(error))
    return list(selected.values())


def _patch_inputs(mod: core.ModPackage) -> dict[tuple[str, str], set[str]]:
    inputs: dict[tuple[str, str], set[str]] = {}
    shader = mod.shader_pack
    if shader is not None:
        for rel_path in (*shader.patch_files, *shader.clean_patch_files, *shader.procedural_patch_files):
            path = mod.root_dir / rel_path
            match = core.PATCH_STEM_PATTERN.fullmatch(path.stem)
            assert match is not None  # The staged manifest has already validated this path.
            stock_sha = str(core._inspect_dxil_patch_file_header(path)["stock_sha256"])
            inputs.setdefault((Path(rel_path).parent.as_posix(), match[1]), set()).add(stock_sha)
    return inputs


def _check_builds(
    packages: list[core.ModPackage], requested: set[str], loader_dir: Path, report: PackageCheck,
) -> None:
    stock_builds = {build_id: (exe_sha, filename) for exe_sha, (build_id, filename) in KNOWN_STOCK_BUILDS.items()}
    for build_id in sorted(requested - stock_builds.keys()):
        report.errors.append(f"No stock profile for requested Steam build {build_id}.")
    patch_inputs = {mod.id: _patch_inputs(mod) for mod in packages}
    by_id = {mod.id: mod for mod in packages}
    for build_id, (exe_sha, filename) in sorted(stock_builds.items()):
        rows = core.mod_build_compatibility(packages, exe_sha, build_id, None)
        stock = core.load_stock_manifest(loader_dir, filename) if any(patch_inputs.values()) else {}
        shader_gaps: list[str] = []
        for row in rows:
            mod = by_id[row.mod_id]
            claimed = mod.is_native and build_id in mod.supported_builds
            tested = build_id in requested
            if (claimed or tested) and (row.excluded or (mod.is_native and row.status != "Supported")):
                report.errors.append(f"{mod.id} on Steam build {build_id}: {row.detail}")
            if not mod.supports_exe(exe_sha):
                continue
            for (lane, stem), available in sorted(patch_inputs[mod.id].items()):
                expected = stock.get(f"shaders/{stem}.dxil")
                if expected is None and stem in core.OPTIONAL_BUILD_MISSING_SHADERS.get(build_id, ()):
                    continue
                if expected not in available:
                    gap = f"{mod.id} has no {lane}/{stem} patch for Steam build {build_id}."
                    shader_gaps.append(gap)
                    if claimed or tested:
                        report.errors.append(gap)
        report.builds.append(BuildCheck(build_id, format_build_label(build_id), rows, shader_gaps))


def check_package(
    source: Path,
    dependency_sources: Sequence[Path],
    build_ids: Sequence[str],
    loader_dir: Path,
) -> PackageCheck:
    """Use the regular importer in a disposable library. No native code is loaded."""
    report = PackageCheck(source=str(source))
    packages: dict[str, core.ModPackage] = {}
    build_shas = {bid: sha for sha, (bid, _) in KNOWN_STOCK_BUILDS.items()}
    with tempfile.TemporaryDirectory(prefix="dirttown-check-") as temp:
        def inspect_dlls(entries: list[core.UntrustedDllEntry], _override: bool) -> bool:
            report.untrusted_dlls.extend(entries)
            return True  # Approval is scoped to temporary validation only.

        primary = None
        for index, path in enumerate((source, *dependency_sources)):
            try:
                mod = core.import_mod_source(path, Path(temp) / str(index), confirm_dlls=inspect_dlls)
            except (OSError, BadZipFile, ValueError, TypeError, KeyError, AttributeError, RuntimeError) as error:
                report.errors.append(f"{path}: {error}")
                if index == 0:
                    return report
                continue
            if mod.id in packages:
                report.errors.append(f"{path}: more than one package supplies {mod.id}.")
                continue
            packages[mod.id] = mod
            if index == 0:
                primary = mod

        assert primary is not None
        report.mod_id, report.name = primary.id, primary.name
        report.version, report.kind = primary.version, primary.kind
        report.requires = primary.requires
        report.requires_versions = primary.requires_versions
        report.provides_services = primary.provides_services
        report.requires_services = primary.requires_services
        selected = _required_packages(primary, packages, report.errors)
        report.providers = [
            f"{mod.id}: {provider.filename} ({'required' if provider.required else 'optional'}, SHA-256 {provider.sha256})"
            for mod in selected for provider in mod.providers
        ]
        for mod in selected:
            if mod.steam_app_id != steam.APP_ID:
                report.errors.append(f"{mod.id}: package targets Steam app {mod.steam_app_id}, expected {steam.APP_ID}.")
            if mod.is_native:
                for build_id in sorted(set(mod.supported_builds) - build_shas.keys()):
                    report.errors.append(f"{mod.id}: no stock profile for declared Steam build {build_id}.")
                primary_sha = build_shas.get(mod.steam_build_id)
                if primary_sha is not None and primary_sha != mod.stock_exe_sha256:
                    report.errors.append(f"{mod.id}: primary executable SHA-256 differs from Steam build {mod.steam_build_id}.")
        _check_builds(selected, set(build_ids), loader_dir, report)
    return report
