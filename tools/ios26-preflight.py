#!/usr/bin/env python3
"""Check the Ace 6 iOS 26 source pins and metadata of locally supplied inputs."""

import argparse
import json
import plistlib
import subprocess
import sys
import zipfile
from pathlib import Path
from xml.parsers.expat import ExpatError


ROOT = Path(__file__).resolve().parents[1]
PROFILE = ROOT / "devices" / "ace6" / "ios26.json"
WORK = ROOT / "ios26-work"


def git_output(tree, *args):
    run = subprocess.run(
        ["git", "--no-optional-locks", "-C", str(tree), *args],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )
    if run.returncode:
        raise ValueError(run.stderr.strip() or f"git {' '.join(args)} failed")
    return run.stdout.strip()


def check_source(tree, label, expected_commit):
    if not (tree / ".git").exists():
        raise ValueError(f"missing {label} checkout at {tree}")
    commit = git_output(tree, "rev-parse", "HEAD")
    if commit != expected_commit:
        raise ValueError(f"{tree}: HEAD is {commit}, expected {expected_commit}")
    if git_output(tree, "status", "--porcelain"):
        raise ValueError(f"{label} checkout has local changes at {tree}")
    print(f"{label} at {commit} (clean)")


def check_ipsw(path, expected):
    try:
        with zipfile.ZipFile(path) as archive:
            info = archive.getinfo("BuildManifest.plist")
            if info.file_size > 16 * 1024 * 1024:
                raise ValueError("BuildManifest.plist exceeds 16 MiB")
            manifest = plistlib.loads(archive.read(info))
            members = set(archive.namelist())
    except KeyError as error:
        raise ValueError("IPSW is missing BuildManifest.plist") from error

    if not isinstance(manifest, dict):
        raise ValueError("BuildManifest.plist must be a dictionary")
    version = manifest.get("ProductVersion")
    build = manifest.get("ProductBuildVersion")
    if (version, build) != (expected["version"], expected["build"]):
        raise ValueError(
            f"IPSW is {version} ({build}), expected {expected['version']} ({expected['build']})"
        )
    models = manifest.get("SupportedProductTypes")
    if not isinstance(models, list) or expected["product"] not in models:
        raise ValueError(f"IPSW must list {expected['product']} in SupportedProductTypes")
    identities = manifest.get("BuildIdentities")
    if not isinstance(identities, list):
        raise ValueError("BuildManifest.plist has no build identity list")

    device_class = expected["device_class"]
    for identity in identities:
        info = identity.get("Info") if isinstance(identity, dict) else None
        if isinstance(info, dict) and (
            info.get("DeviceClass"), info.get("Variant")
        ) == (device_class, "Customer Erase Install (IPSW)"):
            break
    else:
        raise ValueError(f"IPSW has no full restore identity for {device_class}")

    for component in ("DeviceTree", "KernelCache", "OS", "Cryptex1,SystemOS", "Cryptex1,AppOS"):
        try:
            member = identity["Manifest"][component]["Info"]["Path"]
        except (TypeError, KeyError) as error:
            raise ValueError(f"IPSW restore identity has no path for {component}") from error
        if not isinstance(member, str) or member not in members:
            raise ValueError(f"IPSW archive is missing the {component} member")
    print(f"IPSW metadata matches iOS {version} ({build}), {expected['product']} / {device_class}")


def check_sdk(path, major):
    settings = path / "SDKSettings.plist"
    if settings.is_file():
        sdk = plistlib.loads(settings.read_bytes())
    else:
        sdk = json.loads((path / "SDKSettings.json").read_text(encoding="utf-8"))
    if not isinstance(sdk, dict):
        raise ValueError("SDK settings must be a dictionary")
    version = str(sdk.get("Version", ""))
    name = sdk.get("CanonicalName")
    if name != f"iphoneos{version}" or version.split(".")[0] != major:
        raise ValueError(f"expected an iPhoneOS {major} SDK, got {name} ({version})")
    print(f"SDK metadata matches iPhoneOS {version}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--xnu", type=Path, help="pristine Apple checkout under xnu-src by default")
    parser.add_argument("--upstream", type=Path, help="pristine HakiOS common checkout under ../references by default")
    inputs = parser.add_mutually_exclusive_group()
    inputs.add_argument("--source-only", action="store_true", help="verify only the source checkouts")
    inputs.add_argument("--ipsw", type=Path, help="local IPSW, default under ios26-work/inputs")
    parser.add_argument("--sdk", type=Path, help="optional local iPhoneOS SDK directory")
    args = parser.parse_args()
    if args.source_only and args.sdk:
        parser.error("--source-only cannot be combined with --sdk")

    try:
        profile = json.loads(PROFILE.read_text(encoding="utf-8"))
        upstream = profile["hakios"]
        source = profile["xnu"]
        target = profile["ipsw"]
        check_source(
            args.upstream or ROOT.parent / "references" / "HakiOS-common",
            f"HakiOS {upstream['branch']}",
            upstream["commit"],
        )
        check_source(args.xnu or ROOT / "xnu-src" / source["tag"], source["tag"], source["commit"])
        for dependency in profile["dependencies"]:
            check_source(WORK / "deps" / "src" / dependency["name"], dependency["tag"], dependency["commit"])
        if not args.source_only:
            filename = f"{target['product']}_{target['version']}_{target['build']}_Restore.ipsw"
            check_ipsw(args.ipsw or WORK / "inputs" / filename, target)
            if args.sdk:
                check_sdk(args.sdk, target["version"].split(".")[0])
    except (OSError, ValueError, zipfile.BadZipFile, plistlib.InvalidFileException, ExpatError) as error:
        print(f"ios26-preflight: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
