#!/usr/bin/env python3
"""Joint host regression for account, store, iCloud, APNs and FairPlay."""

import argparse
from contextlib import closing
import copy
import hashlib
import json
import plistlib
from pathlib import Path
import runpy
import struct
import tempfile


BOARD = Path(__file__).resolve().parent
HELPERS = runpy.run_path(str(BOARD / "gpu/package-turnip-ios26.py"))
SERVICES = runpy.run_path(str(BOARD / "apple_services.py"))
FAIRPLAY = runpy.run_path(str(BOARD / "fairplay_services.py"))
PACKAGE = runpy.run_path(str(BOARD / "gpu/direct-metal/package.py"))
GROUPS = tuple(sorted(SERVICES["GROUPS"]))

EXPECTED_STORE_TARGETS = {
    "amsaccountsd", "appstored", "itunesstored", "jetpackassetd", "storekitd",
}
EXPECTED_ACCOUNT_TARGETS = {
    "accountsd", "akd", "appleaccountd", "Preferences",
}
EXPECTED_IOS_KERNEL_SYMBOLS = {
    "_ace6_fairplay_init",
    "_ace6_fp_text_crypter_create",
    "_apfs_fs_set_dataless",
    "_apfs_fs_get_dir_stats",
    "_apfs_fs_punch_dataless",
    "_vfs_materialize_file",
    "_vfs_materialize_dir",
}


def rejects(operation, message):
    try:
        operation()
    except ValueError as error:
        if message in str(error):
            return
        raise
    raise AssertionError(f"Expected rejection: {message}")


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def macho_symbols(blob):
    """Read a thin 64-bit Mach-O symbol table without a host nm dependency."""
    if len(blob) < 32:
        raise ValueError("Truncated kernel Mach-O")
    magic, cpu, subtype, filetype, count, command_bytes, _, _ = \
        struct.unpack_from("<8I", blob)
    if (magic, cpu, filetype) != (0xfeedfacf, 0x0100000c, 2):
        raise ValueError("Expected an arm64 kernel executable")
    if count > 4096 or 32 + command_bytes > len(blob):
        raise ValueError("Invalid kernel load commands")
    symbol_table = None
    offset = 32
    for _ in range(count):
        command, size = struct.unpack_from("<II", blob, offset)
        if size < 8 or size % 8 or offset + size > 32 + command_bytes:
            raise ValueError("Invalid kernel load command")
        if command == 0x2:
            if size != 24 or symbol_table is not None:
                raise ValueError("Invalid kernel symbol table command")
            symbol_table = struct.unpack_from("<4I", blob, offset + 8)
        offset += size
    if offset != 32 + command_bytes or symbol_table is None:
        raise ValueError("Kernel lacks a Mach-O symbol table")
    symbol_offset, symbol_count, string_offset, string_bytes = symbol_table
    if (symbol_offset + symbol_count * 16 > len(blob) or
            string_offset + string_bytes > len(blob) or string_bytes == 0):
        raise ValueError("Invalid kernel symbol table bounds")
    strings = blob[string_offset:string_offset + string_bytes]
    names = set()
    for index in range(symbol_count):
        string_index = struct.unpack_from(
            "<I", blob, symbol_offset + index * 16)[0]
        if string_index >= len(strings):
            raise ValueError("Invalid kernel symbol name offset")
        end = strings.find(b"\0", string_index)
        if end < 0:
            raise ValueError("Unterminated kernel symbol name")
        try:
            names.add(strings[string_index:end].decode("ascii"))
        except UnicodeDecodeError as error:
            raise ValueError("Non-ASCII kernel symbol name") from error
    return names


def stage_cache(system, original, tree, *, groups=(), suite=None):
    tree.mkdir(parents=True)
    if suite is not None:
        (tree / "etc").mkdir()
        (tree / "etc/inject.conf").write_text("", encoding="utf-8")
    PACKAGE["stage_job_cache"](
        system,
        tree,
        original,
        wifi=True,
        apple_services=groups,
        fairplay=suite,
    )
    cache_path = tree / "xpc/launchd.plist"
    if not cache_path.is_file():
        raise ValueError("Joint staging did not write launchd.plist")
    cache_bytes = cache_path.read_bytes()
    cache = plistlib.loads(cache_bytes)
    jobs = cache["LaunchDaemons"]
    return cache_bytes, cache, jobs


def job_path(jobs, label):
    matches = [path for path, job in jobs.items() if job.get("Label") == label]
    if len(matches) != 1:
        raise ValueError(f"Expected one launchd job for {label}")
    return matches[0]


def differences(before, after):
    return (
        set(after) - set(before),
        set(before) - set(after),
        {path for path in before.keys() & after.keys() if before[path] != after[path]},
    )


def inventory_files(tree):
    return {
        path.relative_to(tree).as_posix()
        for path in tree.rglob("*")
        if path.is_file() and not path.relative_to(tree).as_posix().startswith("xpc/")
    }


def verify_joint_outputs(args, suite, report):
    if report.get("verified") is not True:
        raise ValueError("Joint payload audit is not verified")
    if report.get("apple_services") != list(GROUPS):
        raise ValueError("Payload does not select the complete six-service profile")
    if report.get("profile_version") != SERVICES["PROFILE_VERSION"]:
        raise ValueError("Payload does not use the current Apple service profile")
    audited_fairplay = report.get("fairplay_services")
    if not isinstance(audited_fairplay, dict) or \
            audited_fairplay.get("profile") != FAIRPLAY["PROFILE"]:
        raise ValueError("Payload lacks the current App Store FairPlay suite")
    if len(audited_fairplay.get("artifacts", ())) != 5:
        raise ValueError("Payload does not contain all five FairPlay roles")

    expected_dependencies = {
        "com.apple." + name
        for group in ("account", "store")
        for name in SERVICES["NATIVE_DEPENDENCIES"].get(group, {})
    }
    actual_dependencies = set(report["native_account_store"]["dependencies"])
    if actual_dependencies != expected_dependencies:
        raise ValueError("Account/store native dependency set differs")
    expected_bundles = {
        "Preferences", "AppleIDSetupUIService", "AuthKitUIService",
        "AKSecondFactorAlert", "AKSecondFactorEntryAlert", "AppStore",
    }
    if set(report["native_account_store"]["bundles"]) != expected_bundles:
        raise ValueError("Account/store native bundle set differs")
    expected_apns = {
        "com.apple." + name
        for name in SERVICES["NATIVE_DEPENDENCIES"]["apns"]
    }
    if set(report["native_apns"]["dependencies"]) != expected_apns:
        raise ValueError("APNs native dependency set differs")

    managed = {
        "com.apple." + name
        for group in GROUPS
        for name in SERVICES["GROUPS"][group]
    }
    for label in sorted(managed):
        row = report["services"].get(label)
        if not isinstance(row, dict):
            raise ValueError(f"Joint audit omitted selected service: {label}")
        for field in (
                "executable_matches", "auxiliary_job", "mach_matches"):
            if row.get(field) is not True:
                raise ValueError(f"Joint audit failed {field} for {label}")
        name = label.removeprefix("com.apple.")
        if name not in SERVICES["RESTORE_MISSING"] and row.get("system_job") is not True:
            raise ValueError(f"Joint audit lost System03 job for {label}")

    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        control_tree = root / "control"
        native_tree = root / "native"
        joint_tree = root / "joint"
        control_bytes, _, control_jobs = stage_cache(
            args.system, args.original, control_tree)
        native_bytes, _, native_jobs = stage_cache(
            args.system,
            args.original,
            native_tree,
            groups=GROUPS,
        )
        joint_bytes, _, joint_jobs = stage_cache(
            args.system,
            args.original,
            joint_tree,
            groups=GROUPS,
            suite=suite,
        )
        if sha256(control_bytes) == sha256(native_bytes) or \
                sha256(native_bytes) == sha256(joint_bytes):
            raise ValueError("Combined staging did not apply each service layer")
        if sha256(joint_bytes) != report["cache_sha256"]:
            raise ValueError("Joint staging differs byte-for-byte from the payload cache")

        added, removed, modified = differences(control_jobs, native_jobs)
        group_names = {
            "com.apple." + name
            for group in GROUPS
            for name in SERVICES["GROUPS"][group]
        }
        if removed:
            raise ValueError("Native service staging removed selected jobs")
        if any(native_jobs[path].get("Label") not in group_names for path in added | modified):
            raise ValueError("Native service staging changed an unrelated job")

        added, removed, modified = differences(native_jobs, joint_jobs)
        if added != {FAIRPLAY["ANISETTE_JOB"], FAIRPLAY["NAC_JOB"]}:
            raise ValueError("FairPlay staging added an unexpected launchd job set")
        if removed:
            raise ValueError("FairPlay staging removed a native service job")
        protected_paths = set()
        for path, spec in FAIRPLAY["SYSTEM_JOBS"].items():
            if path not in joint_jobs or joint_jobs[path].get("Label") != spec["label"]:
                raise ValueError(f"FairPlay staging lost protected job: {spec['label']}")
            protected_paths.add(path)
        if modified != protected_paths:
            raise ValueError("FairPlay staging changed an unexpected native service job")

        expected_aux = set(FAIRPLAY["_runtime_files"](suite)) | {"etc/inject.conf"}
        native_files = inventory_files(native_tree)
        joint_files = inventory_files(joint_tree)
        if native_files:
            raise ValueError("Native-only staging unexpectedly wrote runtime files")
        if joint_files != expected_aux:
            raise ValueError("Joint staging wrote an unexpected auxiliary file set")

        inject = (joint_tree / "etc/inject.conf").read_text(encoding="utf-8")
        expected_inject = (
            FAIRPLAY["STORE_INJECT_LINE"] + FAIRPLAY["INSTALLER_INJECT_LINE"])
        if inject != expected_inject:
            raise ValueError("Joint injection configuration differs from the suite")
        store_targets = set(FAIRPLAY["INJECT_TARGETS"])
        installer_targets = set(FAIRPLAY["INSTALLER_INJECT_TARGETS"])
        if not EXPECTED_ACCOUNT_TARGETS <= store_targets:
            raise ValueError("Store library lost an Apple ID process target")
        store_service_targets = (
            set(SERVICES["GROUPS"]["store"]) & store_targets)
        if store_service_targets != EXPECTED_STORE_TARGETS:
            raise ValueError("Store library target set and native store jobs diverged")
        cloud_processes = {
            "cloudd", "ckdiscretionaryd", "SecureBackupDaemon", "cloudphotod",
            "syncdefaultsd", "FileProvider", "bird", "apsd",
        }
        if cloud_processes & (store_targets | installer_targets):
            raise ValueError("Store/install injection unexpectedly covers cloud or APNs")
        if installer_targets != {"installd"}:
            raise ValueError("Installer library target set is not install-only")

        artifacts = suite["artifacts"]
        anisette = artifacts["anisette"]["data"]
        identity = artifacts["identity"]["data"]
        nac = artifacts["nac"]["data"]
        for marker in (
                b"/v1/fairplay/auto_enroll",
                b"/v1/fairplay/decrypt",
                b"/fairplay/bin/fairplay/redwood_fpdec"):
            if marker not in anisette:
                raise ValueError("Anisette artifact lost its FairPlay bridge marker")
        for marker in (
                b"AppInstallDownloadTask plaintext IPA fallback armed",
                b"AppInstallInstallTask injected rewritten SINF",
                b"plaintext IPA rewrite OK"):
            if marker not in identity:
                raise ValueError("Store artifact lost its download/SINF marker")
        for marker in (
                b"apns_identity.p12", b"deviceActivation?device=MacOS",
                b"ids-validation"):
            if marker not in nac:
                raise ValueError("NAC/APNs artifact lost a signing marker")

        metadata = FAIRPLAY["metadata"](suite)
        audit = FAIRPLAY["verify_tree"](joint_tree, joint_jobs, metadata)
        if len(audit["artifacts"]) != 5:
            raise ValueError("FairPlay verify_tree did not report five artifacts")

        with closing(HELPERS["Container"](args.system)) as container:
            volume = HELPERS["pick_volume"](container, "System")
            cache = plistlib.loads(SERVICES["read_file"](volume, SERVICES["CACHE"]))
            base = cache["LaunchDaemons"]
            names = set(SERVICES["OBSERVE_ONLY"]).union(
                *SERVICES["GROUPS"].values())
            stock = SERVICES["stock_jobs"](args.original, volume, names)

            broken_cloud = copy.deepcopy(joint_jobs)
            cloud_path = job_path(broken_cloud, "com.apple.cloudd")
            broken_cloud[cloud_path]["RunAtLoad"] = False
            rejects(
                lambda: SERVICES["verify_jobs"](
                    args.original, volume, base, broken_cloud, GROUPS, stock),
                "Packaged job differs from staged com.apple.cloudd",
            )

            broken_apns = copy.deepcopy(joint_jobs)
            aps_path = job_path(broken_apns, "com.apple.apsd")
            broken_apns[aps_path]["MachServices"] = {}
            rejects(
                lambda: SERVICES["verify_jobs"](
                    args.original, volume, base, broken_apns, GROUPS, stock),
                "Packaged job differs from staged com.apple.apsd",
            )

            broken_store = copy.deepcopy(joint_jobs)
            media_path = job_path(broken_store, "com.apple.amsaccountsd")
            broken_store[media_path]["RunAtLoad"] = False
            rejects(
                lambda: SERVICES["verify_jobs"](
                    args.original, volume, base, broken_store, GROUPS, stock),
                "Packaged job differs from staged com.apple.amsaccountsd",
            )

        broken_fairplay = copy.deepcopy(joint_jobs)
        broken_fairplay[FAIRPLAY["ANISETTE_JOB"]]["RunAtLoad"] = False
        rejects(
            lambda: FAIRPLAY["verify_tree"](joint_tree, broken_fairplay, metadata),
            "Packaged FairPlay launchd job differs",
        )

        inject_path = joint_tree / "etc/inject.conf"
        original_inject = inject_path.read_bytes()
        try:
            inject_path.write_bytes(
                original_inject.replace(b" identityservicesd", b""))
            rejects(
                lambda: FAIRPLAY["verify_tree"](joint_tree, joint_jobs, metadata),
                "Conflicting FairPlay identity injection",
            )
        finally:
            inject_path.write_bytes(original_inject)

        kernel_symbols = macho_symbols(args.kernel.read_bytes())
        missing_symbols = EXPECTED_IOS_KERNEL_SYMBOLS - kernel_symbols
        if missing_symbols:
            raise ValueError(
                "Kernel lacks joint FPFS/FairPlay symbols: " +
                ", ".join(sorted(missing_symbols)))

    return {
        "groups": list(GROUPS),
        "profile_version": report["profile_version"],
        "fairplay_profile": report["fairplay_services"]["profile"],
        "fairplay_artifacts": len(report["fairplay_services"]["artifacts"]),
        "account_store_dependencies": len(report["native_account_store"]["dependencies"]),
        "account_store_bundles": len(report["native_account_store"]["bundles"]),
        "apns_dependencies": len(report["native_apns"]["dependencies"]),
        "service_delta": len(modified),
        "protected_jobs": report["fairplay_services"]["protected_jobs"],
        "kernel_symbols": len(EXPECTED_IOS_KERNEL_SYMBOLS),
        "cache_sha256": report["cache_sha256"],
        "negative_cases": 5,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--original", type=Path, required=True)
    parser.add_argument("--system", type=Path, required=True)
    parser.add_argument("--suite", type=Path, required=True)
    parser.add_argument("--payload", type=Path, required=True)
    parser.add_argument("--kernel", type=Path, required=True)
    args = parser.parse_args()
    suite = FAIRPLAY["load_suite"](args.suite)
    if suite["schema"] != FAIRPLAY["SCHEMA"] or suite["profile"] != FAIRPLAY["PROFILE"]:
        raise SystemExit("Joint regression requires the current App Store FairPlay suite")
    report = SERVICES["audit"](
        args.original,
        args.system,
        args.payload,
        verify=True,
        expected_groups=list(GROUPS),
        expected_kernel=args.kernel,
    )
    print(json.dumps(verify_joint_outputs(args, suite, report), indent=2))


if __name__ == "__main__":
    main()
