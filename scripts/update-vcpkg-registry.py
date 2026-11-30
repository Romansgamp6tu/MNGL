#!/usr/bin/env python3
"""Synchronize and validate MNGL's vcpkg release metadata."""

from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
from pathlib import Path
from typing import Any

SEMVER = re.compile(
    r"^(?P<major>0|[1-9][0-9]*)\.(?P<minor>0|[1-9][0-9]*)\."
    r"(?P<patch>0|[1-9][0-9]*)"
    r"(?:-(?P<prerelease>[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*))?"
    r"(?:\+(?P<build>[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*))?$"
)
REF_LINE = re.compile(r"(?m)^(\s*REF\s+)([0-9a-f]{40})(\s*)$")
PACKAGE_VERSION_LINE = re.compile(
    r"(?m)^(\s*-DMNGL_PACKAGE_VERSION=)([^\s]+)(\s*)$"
)
GIT_SHA = re.compile(r"^[0-9a-f]{40}$")


def parse_semver(value: str) -> tuple[tuple[int, int, int], tuple[int, tuple[Any, ...]]]:
    match = SEMVER.fullmatch(value)
    if not match:
        raise ValueError(f"Not a supported semantic version: {value!r}")

    prerelease = match.group("prerelease")
    if prerelease:
        for identifier in prerelease.split("."):
            if identifier.isdigit() and len(identifier) > 1 and identifier.startswith("0"):
                raise ValueError(f"Numeric prerelease identifiers cannot have leading zeroes: {value!r}")
        prerelease_key = tuple(
            (0, int(identifier)) if identifier.isdigit() else (1, identifier)
            for identifier in prerelease.split(".")
        )
        prerelease_order = (0, prerelease_key)
    else:
        prerelease_order = (1, ())

    core = (
        int(match.group("major")),
        int(match.group("minor")),
        int(match.group("patch")),
    )
    return core, prerelease_order


def load_json(path: Path) -> dict[str, Any]:
    with path.open(encoding="utf-8") as source:
        return json.load(source)


def port_version_and_ref(portfile: str) -> tuple[str, str]:
    version_matches = list(PACKAGE_VERSION_LINE.finditer(portfile))
    ref_matches = list(REF_LINE.finditer(portfile))
    if len(version_matches) != 1:
        raise ValueError("portfile.cmake must contain exactly one MNGL_PACKAGE_VERSION")
    if len(ref_matches) != 1:
        raise ValueError("portfile.cmake must contain exactly one 40-character REF")
    return version_matches[0].group(2), ref_matches[0].group(2)


def load_port_metadata(root: Path) -> tuple[Path, Path, dict[str, Any], str, dict[str, Any]]:
    port_dir = root / "ports" / "mngl"
    manifest_path = port_dir / "vcpkg.json"
    portfile_path = port_dir / "portfile.cmake"
    baseline_path = root / "versions" / "baseline.json"
    version_db_path = root / "versions" / "m-" / "mngl.json"
    manifest = load_json(manifest_path)
    baseline = load_json(baseline_path)
    versions = load_json(version_db_path)
    portfile = portfile_path.read_text(encoding="utf-8")
    if manifest.get("name") != "mngl":
        raise ValueError("ports/mngl/vcpkg.json must declare the package name 'mngl'")
    return manifest_path, portfile_path, manifest, portfile, {
        "baseline_path": baseline_path,
        "baseline": baseline,
        "version_db_path": version_db_path,
        "versions": versions,
    }


def ensure_current_versions_match(
    manifest: dict[str, Any], portfile: str, registry: dict[str, Any]
) -> tuple[str, int]:
    manifest_version = manifest.get("version-semver")
    portfile_version, _ = port_version_and_ref(portfile)
    baseline_entry = registry["baseline"].get("default", {}).get("mngl")
    if not baseline_entry:
        raise ValueError("versions/baseline.json has no default baseline for mngl")
    baseline_version = baseline_entry.get("baseline")
    port_version = int(manifest.get("port-version", 0))
    baseline_port_version = int(baseline_entry.get("port-version", 0))
    if manifest_version != portfile_version:
        raise ValueError(
            "Port manifest and MNGL_PACKAGE_VERSION disagree: "
            f"{manifest_version!r} != {portfile_version!r}"
        )
    if (manifest_version, port_version) != (baseline_version, baseline_port_version):
        raise ValueError(
            "Port manifest and registry baseline disagree: "
            f"{(manifest_version, port_version)!r} != "
            f"{(baseline_version, baseline_port_version)!r}"
        )
    return manifest_version, port_version


def update(root: Path, version: str, source_ref: str) -> None:
    parse_semver(version)
    if not GIT_SHA.fullmatch(source_ref):
        raise ValueError("The release source ref must be a 40-character Git commit SHA")

    manifest_path, portfile_path, manifest, portfile, registry = load_port_metadata(root)
    current_version, _ = ensure_current_versions_match(manifest, portfile, registry)
    current_precedence = parse_semver(current_version)
    new_precedence = parse_semver(version)
    if new_precedence < current_precedence:
        raise ValueError(
            f"Refusing to move the MNGL registry baseline backwards "
            f"from {current_version} to {version}"
        )
    if new_precedence == current_precedence and version != current_version:
        raise ValueError(
            "A release differing only in SemVer build metadata cannot create a distinct vcpkg version"
        )

    version_matches = list(PACKAGE_VERSION_LINE.finditer(portfile))
    ref_matches = list(REF_LINE.finditer(portfile))
    if len(version_matches) != 1 or len(ref_matches) != 1:
        raise ValueError("portfile.cmake must contain one package version and one pinned source REF")

    version_match = version_matches[0]
    ref_match = ref_matches[0]
    portfile = (
        portfile[: version_match.start()]
        + version_match.group(1)
        + version
        + version_match.group(3)
        + portfile[version_match.end() :]
    )
    ref_match = list(REF_LINE.finditer(portfile))[0]
    portfile = (
        portfile[: ref_match.start()]
        + ref_match.group(1)
        + source_ref
        + ref_match.group(3)
        + portfile[ref_match.end() :]
    )
    manifest["version-semver"] = version
    if version != current_version:
        manifest.pop("port-version", None)
    manifest_path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    portfile_path.write_text(portfile, encoding="utf-8")
    print(f"Updated MNGL vcpkg metadata to {version} at {source_ref}")


def verify(root: Path, expected_version: str, expected_ref: str) -> None:
    parse_semver(expected_version)
    if not GIT_SHA.fullmatch(expected_ref):
        raise ValueError("The expected source ref must be a 40-character Git commit SHA")

    _, _, manifest, portfile, registry = load_port_metadata(root)
    current_version, port_version = ensure_current_versions_match(manifest, portfile, registry)
    portfile_version, source_ref = port_version_and_ref(portfile)
    if current_version != expected_version or portfile_version != expected_version:
        raise ValueError(
            f"Expected all package version fields to be {expected_version}; "
            f"manifest={current_version}, portfile={portfile_version}"
        )
    if source_ref != expected_ref:
        raise ValueError(f"Port REF {source_ref} does not match release commit {expected_ref}")

    baseline_entry = registry["baseline"]["default"]["mngl"]
    if baseline_entry.get("baseline") != expected_version:
        raise ValueError("Registry baseline does not match the release version")
    if int(baseline_entry.get("port-version", 0)) != port_version:
        raise ValueError("Registry baseline port-version does not match the port manifest")

    entries = [
        item
        for item in registry["versions"].get("versions", [])
        if item.get("version-semver") == expected_version
        and int(item.get("port-version", 0)) == port_version
    ]
    if len(entries) != 1:
        raise ValueError("Version database must contain exactly one matching MNGL release entry")

    root_tree = subprocess.run(
        ["git", "write-tree"],
        cwd=root,
        check=True,
        capture_output=True,
        text=True,
    ).stdout.strip()
    port_tree = subprocess.run(
        ["git", "rev-parse", f"{root_tree}:ports/mngl"],
        cwd=root,
        check=True,
        capture_output=True,
        text=True,
    ).stdout.strip()
    if entries[0].get("git-tree") != port_tree:
        raise ValueError(
            "Version database tree hash does not match the staged ports/mngl directory: "
            f"{entries[0].get('git-tree')} != {port_tree}"
        )

    print(
        f"Verified MNGL {expected_version}: manifest, CMake package version, "
        "source commit, baseline, and port tree all match"
    )


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest="command", required=True)

    update_parser = subparsers.add_parser("update", help="sync port metadata to a release tag")
    update_parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1])
    update_parser.add_argument("--version", required=True)
    update_parser.add_argument("--source-ref", required=True)

    verify_parser = subparsers.add_parser("verify", help="verify vcpkg registry release metadata")
    verify_parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1])
    verify_parser.add_argument("--version", required=True)
    verify_parser.add_argument("--source-ref", required=True)

    args = parser.parse_args()
    try:
        if args.command == "update":
            update(args.root.resolve(), args.version, args.source_ref)
        else:
            verify(args.root.resolve(), args.version, args.source_ref)
    except (OSError, ValueError, json.JSONDecodeError, subprocess.CalledProcessError) as error:
        print(f"vcpkg registry update failed: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
