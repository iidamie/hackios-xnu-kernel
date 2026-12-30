#!/usr/bin/env python3
"""Exercise the native Apple service policies on a local 23G90 System image."""

import argparse
from contextlib import closing
from pathlib import Path
import plistlib
import runpy


def rejects(operation, message):
    try:
        operation()
    except ValueError as error:
        if message in str(error):
            return
        raise
    raise AssertionError(f"Expected rejection: {message}")


class MissingFile:
    """Expose the real image except for one path."""

    def __init__(self, volume, path):
        self.volume = volume
        self.path = path

    def lookup(self, path):
        if path == self.path:
            return None
        return self.volume.lookup(path)

    def inode(self, oid):
        return self.volume.inode(oid)


def check_apns(original, volume, base, stock, services):
    stage = services["stage"]
    groups = ("apns",)
    aps_path, aps_stock = stock["com.apple.apsd"]
    dns_path, dns_stock = stock["com.apple.configd"]
    trust_path, trust_stock = stock["com.apple.trustd"]
    jobs = base.copy()
    stage(jobs, original, volume, groups)
    apsd = jobs[aps_path]
    assert apsd["MachServices"] == {"com.apple.apsd": True, "com.apple.apsd.nsxpc": True}
    assert apsd["UserName"] == "mobile"
    assert apsd["KeepAlive"] == aps_stock["KeepAlive"]
    assert apsd["LaunchEvents"] == aps_stock["LaunchEvents"]
    assert {path for path in base if jobs[path] != base[path]} == {aps_path}
    assert set(services["verify_dependencies"](jobs, original, volume, groups)) == {
        "com.apple.configd", "com.apple.mDNSResponder.reloaded", "com.apple.notifyd",
        "com.apple.securityd", "com.apple.timed", "com.apple.trustd",
    }

    missing_dns = base.copy()
    del missing_dns[dns_path]
    duplicate_dns = {"Label": "test.apns-dns", "MachServices": dns_stock["MachServices"]}
    cases = (
        (missing_dns, volume, "Missing native service dependency: com.apple.configd"),
        ({**base, trust_path: dict(trust_stock, Disabled=True)}, volume,
         "Unexpected Disabled for com.apple.trustd"),
        ({**base, "/test.apns-dns.plist": duplicate_dns},
         volume, "Conflicting launchd registration for com.apple.configd"),
        (base, MissingFile(volume, services["executable"](aps_stock)),
         "System executable differs from 23G90: com.apple.apsd"),
        (base, MissingFile(volume, services["executable"](trust_stock)),
         "System executable differs from 23G90: com.apple.trustd"),
    )
    for source, image, message in cases:
        candidate = source.copy()
        rejects(lambda: stage(candidate, original, image, groups), message)
        assert candidate == source

    broken = {**jobs, aps_path: dict(apsd, KeepAlive=True)}
    rejects(lambda: services["verify_jobs"](original, volume, base, broken, groups, stock),
            "Packaged job differs from staged com.apple.apsd")
    print(f"Native APNs staging and six dependencies passed and {len(cases) + 1} negative cases were rejected")


def check(system, original, helpers, services):
    stage = services["stage"]
    verify_ui = services["verify_native_ui"]
    verify_jobs = services["verify_jobs"]

    with closing(helpers["Container"](system)) as container:
        volume = helpers["pick_volume"](container, "System")
        cache = plistlib.loads(services["read_file"](volume, services["CACHE"]))
        base = cache["LaunchDaemons"]
        names = set().union(*services["GROUPS"].values(), *services["NATIVE_DEPENDENCIES"].values())
        stock = services["stock_jobs"](original, volume, names)

        media_path, media_stock = stock["com.apple.amsaccountsd"]
        download_path, download_stock = stock["com.apple.itunesstored"]
        changed_paths = {media_path, download_path}
        for groups in ((), ("account",), ("store",), ("account", "store"), ("apns",), tuple(services["GROUPS"])):
            current = base.copy()
            legacy = base.copy()
            stage(current, original, volume, groups)
            stage(legacy, original, volume, groups, profile_version=1)
            delta = {path for path in current.keys() | legacy.keys() if current.get(path) != legacy.get(path)}
            assert delta == (changed_paths if "store" in groups else set()), (groups, delta)
            if "store" in groups:
                assert current[media_path]["RunAtLoad"] is media_stock["RunAtLoad"] is True
                assert current[download_path]["KeepAlive"] == download_stock["KeepAlive"]
                assert current[download_path]["KeepAlive"] == {"AfterInitialDemand": True, "SuccessfulExit": False}
            stage(current, original, volume, groups)
            verify_jobs(original, volume, base, current, groups, stock)
            verify_jobs(original, volume, base, legacy, groups, stock, profile_version=1)
        rejects(lambda: verify_jobs(original, volume, base, legacy, tuple(services["GROUPS"]), stock),
                "Packaged job differs from staged com.apple.amsaccountsd")
        print("Default, account, store, APNs, account/store and six-profile staging passed for both cache versions")

        check_apns(original, volume, base, stock, services)

        profiles = ("account", "store")
        assert set(verify_ui(original, volume, cache, profiles)) == {
            "Preferences", "AppleIDSetupUIService", "AuthKitUIService",
            "AKSecondFactorEntryAlert", "AKSecondFactorAlert", "AppStore"
        }
        apps = {
            "/Applications/AppStore.app/AppStore": "Missing native bundle executable",
            "/Applications/AuthKitUIService.app/AuthKitUIService": "Missing native bundle executable",
        }
        for path, message in apps.items():
            rejects(lambda: verify_ui(original, MissingFile(volume, path), cache, profiles), message)
        extensions = cache["AppExtensions"].copy()
        del extensions["/System/Library/PrivateFrameworks/AuthKitUI.framework/PlugIns/AKSecondFactorAlert.appex"]
        rejects(lambda: verify_ui(original, volume, dict(cache, AppExtensions=extensions), profiles),
                "Missing or altered AuthKit extension registration")

        trust_path, _ = stock["com.apple.trustd"]
        install_path, install_stock = stock["com.apple.mobile.installd"]
        variants = [
            ("missing installd", base.keys() - {install_path}, None,
             "Missing native service dependency: com.apple.mobile.installd"),
            ("changed native job identity", base.keys(), (trust_path, dict(base[trust_path], UserName="root")),
             "Unexpected UserName for com.apple.trustd"),
            ("duplicate install endpoint", base.keys(), ("/test.plist", {
                "Label": "test.duplicate", "MachServices": install_stock["MachServices"]}),
             "Conflicting launchd registration for com.apple.mobile.installd"),
        ]
        for label, paths, patch, message in variants:
            jobs = {path: base[path] for path in paths}
            if patch:
                path, replacement = patch
                jobs[path] = replacement
            snapshot = jobs.copy()
            rejects(lambda: stage(jobs, original, volume, profiles), message)
            assert jobs == snapshot, label
        print(f"Native UI checks passed and {len(apps) + 2 + len(variants)} negative cases were rejected")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--original", type=Path, required=True)
    parser.add_argument("--system", type=Path, required=True)
    args = parser.parse_args()
    board = Path(__file__).resolve().parent
    helpers = runpy.run_path(str(board / "gpu/package-turnip-ios26.py"))
    services = runpy.run_path(str(board / "apple_services.py"))
    check(args.system, args.original, helpers, services)
