#!/usr/bin/env python3
"""Package arm64e graphics for a verified 23G90 resident RAM boot."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import runpy
import shutil
import stat
import subprocess
import sys
import tempfile


WORK = Path(__file__).resolve().parents[3] / "ios26-work"
COMMON = WORK.parent / "common"
APFS_TOOLS = COMMON / "tools/apfs"
PATCHES = Path(__file__).resolve().parent / "patches"
sys.path.insert(0, str(APFS_TOOLS))

from apfs import Container, ROOT_DIR_INO_NUM, pick_volume, walk

verify = runpy.run_path(str(WORK / "verify-ramboot-ace6.py"))
inspect_macho = verify["inspect_macho"]
kernel_fixups = verify["kernel_fixups"]
payload_entries = verify["payload_entries"]


def digest(data):
    return hashlib.sha256(data).hexdigest()


def native_boot_args(cmdline):
    # The linked native backend owns the full GPU lifetime. The earlier
    # GMU/CP probes used a separate, write-once board implementation.
    native_args = (
        "ace6_gpu_inputs=1", "ace6_gpu_s0=1", "ace6_gpu_rpmh=2",
        "ace6_gpu_clock=23", "ace6_gpu_native_vm=1", "ace6_gpu_client=18",
        "ace6_desktop_metal=1",
    )
    args = [word for word in cmdline.split(" ")
            if not word.startswith(("ace6_gpu_", "ace6_gmu_boot=", "ace6_desktop_metal=",
                                    "ace6_metal_discovery="))]
    if ("gpu=0" not in args or "ace6_usb=1" not in args or
            not any(arg.startswith("loader_return_after=") for arg in args)):
        raise ValueError("Expected the USB-enabled software desktop with a timed return")
    return " ".join((*args, *native_args))


def desktop_compressor_args(cmdline, mib):
    # XNU reserves compressor VA early, before it divides the remaining VA
    # between the pointer ranges and shared/private data. Maintain the same
    # nominal input page budget as the 3 GiB x 4 RAM desktop profile.
    settings = {
        "vm_compression_limit": mib * (1 << 20) // 16384,
        "kern.compressor_pool_multiplier": (3 * 1024 * 4) // mib,
    }
    words = cmdline.split()
    for key, value in settings.items():
        indices = [i for i, word in enumerate(words) if word.startswith(key + "=")]
        if len(indices) != 1:
            raise ValueError(f"Expected one desktop setting for {key}")
        words[indices[0]] = f"{key}={value}"
    return " ".join(words)


def extract_auxiliary(image, directory):
    container = Container(image)
    try:
        volume = pick_volume(container, "Hakios")
        for name, _, oid, _ in walk(volume, ROOT_DIR_INO_NUM):
            path = directory / name.removeprefix("/")
            if not path.resolve().is_relative_to(directory):
                raise ValueError(f"Invalid auxiliary image path: {name}")
            inode = volume.inode(oid)
            if (inode.owner, inode.group) != (0, 0):
                raise ValueError(f"Unexpected owner in auxiliary image: {name}")
            if stat.S_ISDIR(inode.mode):
                path.mkdir()
            elif stat.S_ISREG(inode.mode):
                path.write_bytes(inode.contents())
            else:
                raise ValueError(f"Unexpected file type in auxiliary image: {name}")
            path.chmod(stat.S_IMODE(inode.mode))
    finally:
        container.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline", type=Path)
    parser.add_argument("turnip_build", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--native-kernel", type=Path, help="Linked NativeAdreno build directory")
    parser.add_argument("--metal-build", type=Path, help="Add the linked offscreen Metal blit probe")
    discovery = parser.add_mutually_exclusive_group()
    discovery.add_argument("--system-metal", action="store_true",
                           help="Run the Metal probe through framework discovery")
    discovery.add_argument("--desktop-metal", action="store_true",
                           help="Enable framework discovery for the window server")
    parser.add_argument("--capture-desktop", action="store_true",
                        help="Enable same-frame USB evidence in the desktop Metal build")
    parser.add_argument("--desktop-return-seconds", type=int, choices=range(120, 301), metavar="SECONDS",
                        help="Override the XNU timed RAM return for desktop Metal")
    parser.add_argument("--desktop-compressor-mib", type=int, choices=(2048, 3072),
                        help="Set the XNU compressor VA reservation for this 16 KiB RAM desktop")
    args = parser.parse_args()
    if args.desktop_compressor_mib is not None and not args.desktop_metal:
        parser.error("--desktop-compressor-mib requires --desktop-metal")
    if args.capture_desktop and not args.desktop_metal:
        parser.error("--capture-desktop requires --desktop-metal")
    if args.desktop_return_seconds is not None:
        if not args.desktop_metal:
            parser.error("--desktop-return-seconds requires --desktop-metal")
    if args.metal_build and not args.native_kernel:
        parser.error("--metal-build requires --native-kernel")
    framework_metal = args.system_metal or args.desktop_metal
    if framework_metal and not args.metal_build:
        parser.error("--system-metal and --desktop-metal require --metal-build")
    baseline, build, output = (path.resolve() for path in (args.baseline, args.turnip_build, args.output))
    source_bytes = (build / "source-inputs.json").read_bytes()
    graphics_source = json.loads(source_bytes)
    turnip = build / "libvulkan_freedreno.dylib"
    if args.desktop_metal:
        row_patch = PATCHES / "desktop-ios26-surface-row.patch"
        native_row_patch_hash = json.loads(
            (args.native_kernel / "native-client-symbols.json").read_text()
        ).get("desktop_surface_row_patch_sha256")
        if native_row_patch_hash != digest(row_patch.read_bytes()):
            raise ValueError("Desktop kernel lacks the pinned IOSurface row-alignment patch")
        pins = json.loads((PATCHES.parent / "source-pins.json").read_text())["port_patches"]
        missing = [name for name, checksum in pins.items()
                   if name.startswith("turnip-") and checksum not in graphics_source["patch_sha256"]]
        if missing:
            raise ValueError("Desktop Turnip missing pinned patches: " + ", ".join(missing))
        # build-turnip-ios26.sh embeds the first 40 hex digits as tu-build-id.
        if digest(source_bytes)[:40].encode("ascii") not in turnip.read_bytes():
            raise ValueError("Desktop Turnip build ID does not match source-inputs.json")
    metadata = json.loads((baseline / "ace6-23g90.xnup.json").read_text())
    xnup = (baseline / "ace6-23g90.xnup").read_bytes()
    if digest(xnup) != metadata["payload_sha256"]:
        raise ValueError("Baseline XNUP does not match its manifest")
    entries = payload_entries(xnup)
    if set(entries) != {"kernel", "ramdisk", "identity", "cmdline", "rdres"}:
        raise ValueError("Expected a standalone resident-root XNUP")
    cmdline = entries["cmdline"].rstrip(b"\0").decode("ascii")
    root = (baseline / metadata["resident_root"]).resolve()
    root_size = int(entries["rdres"].rstrip(b"\0"), 16)
    if not root_size == metadata["resident_root_bytes"] == root.stat().st_size:
        raise ValueError("Unexpected base system volume length")
    kernel_bytes = entries["kernel"]
    native = None
    if args.native_kernel:
        native = json.loads((args.native_kernel / "native-client-symbols.json").read_text())
        kernel_bytes = (args.native_kernel / "mach.development.bcm2837").read_bytes()
        if digest(kernel_bytes) != native["kernel_sha256"] or native["missing_from_objects_and_kernel"]:
            raise ValueError("NativeAdreno build failed its symbol or SHA-256 check")
        if args.desktop_metal:
            previous = metadata.get("native_client") or {}
            for option in ("private-ramfs-backing", "allocation-diagnostics", "paging-diagnostics"):
                key = option.replace("-", "_") + "_patch_sha256"
                if previous.get(key) and not native.get(key):
                    print(f"Desktop kernel dropped baseline build option --{option}", file=sys.stderr)
        cmdline = native_boot_args(cmdline)
    if framework_metal:
        patch = PATCHES / "accelerator-ios26-discovery.patch"
        if native.get("accelerator_patch_sha256") != digest(patch.read_bytes()):
            raise ValueError("Kernel lacks the recorded 23G90 accelerator discovery overlay")
        system = Container(root)
        try:
            volume = pick_volume(system, "System")
            hit = volume.lookup("/System/Library/Extensions/HakiosMetal.bundle")
            if not hit or volume.inode(hit[0]).symlink_target_bytes() != b"/hakios/lib/HakiosMetal.bundle":
                raise ValueError("System APFS lacks the HakiosMetal extension link")
            if not volume.lookup("/System/Library/Frameworks/QuartzCore.framework/default.metallib"):
                raise ValueError("System APFS lacks the 23G90 QuartzCore metallib")
        finally:
            system.close()
        if args.desktop_metal:
            # The software desktop uses synchronous CA as a workaround for
            # its CPU surface push path. Use dada's asynchronous CA path for
            # GPU composition, where IOSurface completion is tracked.
            # Strict sysmem also covers transient attachments. The regular
            # TU_DEBUG=sysmem flag can still choose GMEM for those passes.
            desktop_args = (
                "ace6_metal_discovery=3",
                "sheng-tum=s",
                "caenv=CA_DISABLE_FRAMEBUFFER_COMPRESSION=1",
                "caenv=CA_DISABLE_FILTER_MERGING=1",
                "caenv=CA_DISABLE_TILE_SHADERS=1",
                "caenv=CA_DISABLE_INLINE_SDFS=1",
                # The injected thread sampler crashed inside dladdr while
                # symbolizing a suspended thread's saved return address.
                "sample=0",
            )
            if args.capture_desktop:
                capture_inputs = {
                    "desktop_capture_patch_sha256": PATCHES / "desktop-ios26-frame-capture.patch",
                    "desktop_capture_source_sha256": PATCHES.parent / "DesktopFrameCapture26.inc",
                }
                if any(native.get(name) != digest(path.read_bytes()) for name, path in capture_inputs.items()):
                    raise ValueError("Kernel lacks the recorded desktop frame capture overlay")
                desktop_args += ("ace6_desktop_capture=1",)
            replaced_keys = tuple(setting.rsplit("=", 1)[0] + "=" for setting in desktop_args)
            replaced_keys += ("caenv=CA_DISABLE_ASYNCHRONOUS=",)
            unchanged_args = (arg for arg in cmdline.split() if not arg.startswith(replaced_keys))
            cmdline = " ".join((*unchanged_args, *desktop_args))
            if args.desktop_compressor_mib is not None:
                cmdline = desktop_compressor_args(cmdline, args.desktop_compressor_mib)
            if args.desktop_return_seconds is not None:
                cmdline = " ".join(
                    f"loader_return_after={args.desktop_return_seconds}"
                    if arg.startswith("loader_return_after=") else arg for arg in cmdline.split()
                )
        else:
            cmdline += " ace6_metal_discovery=2"
    segments, entry, chains, pac_keys, dyld = inspect_macho(kernel_bytes)
    if (not pac_keys or dyld or not chains or min(va for va, _, _ in segments) != 0xFFFFFFF007004000 or
            kernel_fixups(chains, segments) != metadata["kernel_fixup_segments"]):
        raise ValueError("Kernel does not match the arm64e resident loader contract")

    metal_probe = None
    metal_source = None
    metal_bundle = {}
    if args.metal_build:
        if not args.desktop_metal:
            metal_probe = args.metal_build / ("ace6-metal-system-probe" if args.system_metal else "metal-blit-probe")
        sums = (args.metal_build / "build/SHA256SUMS").read_text().splitlines()
        checksums = {name: checksum for checksum, name in (line.split("  ", 1) for line in sums)}
        source_name = "build/metal-source-inputs.json"
        source_bytes = (args.metal_build / source_name).read_bytes()
        if digest(source_bytes) != checksums.get(source_name):
            raise ValueError("Metal source inputs do not match the bridge build manifest")
        metal_source = json.loads(source_bytes)
        if args.desktop_metal:
            kernel_handoff = digest((PATCHES / "desktop-ios26-frame-handoff.patch").read_bytes())
            metal_handoff = digest((PATCHES / "metal-ios26-frame-handoff.patch").read_bytes())
            if (native.get("desktop_handoff_patch_sha256") != kernel_handoff or
                    metal_source["adrenometal"].get("desktop_handoff_patch_sha256") != metal_handoff):
                raise ValueError("Desktop Metal requires matching IOSurface handoff overlays")
            callback_patch = PATCHES / "metal-ios26-command-buffer-callbacks.patch"
            if metal_source["adrenometal"].get("command_buffer_callbacks_patch_sha256") != digest(callback_patch.read_bytes()):
                raise ValueError("Desktop Metal requires the matching command buffer callback overlay")
        if framework_metal:
            metal_bundle = {
                f"lib/HakiosMetal.bundle/{name}": args.metal_build / "NativeAdrenoMetal.bundle" / name
                for name in ("Info.plist", "NativeAdrenoMetal")
            }
        metal_artifacts = list(metal_bundle.values())
        if metal_probe:
            metal_artifacts.append(metal_probe)
        for artifact in metal_artifacts:
            name = artifact.relative_to(args.metal_build).as_posix()
            artifact_hash = digest(artifact.read_bytes())
            if artifact_hash != checksums.get(name) or artifact_hash != metal_source["artifacts_sha256"].get(name):
                raise ValueError(f"Metal artifact differs from the bridge build manifest: {name}")

    output.mkdir()
    with tempfile.TemporaryDirectory() as scratch:
        staging = Path(scratch)
        aux = staging / "auxiliary"
        aux.mkdir()
        base_aux = staging / "base.apfs"
        base_aux.write_bytes(entries["ramdisk"])
        extract_auxiliary(base_aux, aux)
        if args.desktop_metal:
            seed = runpy.run_path(str(PATCHES.parent.parent / 'seed-keyboard-ios26.py'))
            keyboard = seed['seed_keyboard'](aux)
            metadata['keyboard_preferences_sha256'] = digest(keyboard.read_bytes())
        rc = aux / "etc/rc"
        if (aux / "etc/rc.gpu").exists():
            raise ValueError("Select a baseline without an auxiliary graphics probe script")
        artifacts = {"lib/libvulkan_freedreno.dylib": turnip}
        # The compositor and GPU probes would compete for the same client slot.
        if not args.desktop_metal:
            rc.write_text("/hakios/sbin/init /hakios/etc/rc.gpu &\n" + rc.read_text())
            commands = ["--device"]
            if native:
                commands.extend(("--execute-fill", "--execute-copy"))
            metal_command = f"/hakios/bin/{metal_probe.name}\n" if metal_probe else ""
            (aux / "etc/rc.gpu").write_text(
                "sleep 12\n"
                "/hakios/bin/turnip-enum-probe --loader-only\n"
                "/hakios/bin/metal-abi-probe\n"
                "/hakios/bin/surf_test\n"
                + "".join(f"/hakios/bin/turnip-enum-probe {option}\n" for option in commands)
                + metal_command
            )
            artifacts.update({
                f"bin/{name}": build / name
                for name in ("turnip-enum-probe", "metal-abi-probe", "surf_test")
            })
        if metal_probe:
            artifacts[f"bin/{metal_probe.name}"] = metal_probe
        artifacts.update(metal_bundle)
        graphics = {}
        for name, source in artifacts.items():
            target = aux / name
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(source, target)
            graphics[name] = digest(target.read_bytes())

        aux_image = output / "auxiliary.apfs"
        subprocess.run([
            sys.executable, str(APFS_TOOLS / "mkapfs.py"), "-z", "-o", str(aux_image), f"Hakios={aux}",
        ], check=True)
        verified_tree = staging / "readback"
        verified_tree.mkdir()
        extract_auxiliary(aux_image, verified_tree)
        for path in aux.rglob("*"):
            readback = verified_tree / path.relative_to(aux)
            if path.stat().st_mode != readback.stat().st_mode:
                raise ValueError(f"Auxiliary image changed permissions: {path.name}")
            if path.is_file() and path.read_bytes() != readback.read_bytes():
                raise ValueError(f"Auxiliary image changed contents: {path.name}")

        kernel = staging / "kernel"
        kernel.write_bytes(kernel_bytes)
        identity = output / "identity.bin"
        identity.write_bytes(entries["identity"])
        payload = output / "ace6-23g90.xnup"
        subprocess.run([
            sys.executable, str(COMMON / "arch/arm64/boot/mkpayload.py"),
            "-o", str(payload), "--cmdline", cmdline, "--rdres", f"{root_size:x}",
            f"kernel={kernel}", f"ramdisk={aux_image}", f"identity={identity}",
        ], check=True)

    data = payload.read_bytes()
    if len(data) > 60 << 20:
        raise ValueError("23G90 XNUP overlaps the runtime USB DMA pool")
    candidate = payload_entries(data)
    if candidate != dict(entries, kernel=kernel_bytes, ramdisk=aux_image.read_bytes(),
                         cmdline=cmdline.encode("ascii") + b"\0"):
        raise ValueError("Unexpected XNUP entry change")
    shutil.copy2(baseline / "ace6-stage1-ramboot.img", output)
    shutil.copy2(baseline / "ace6-stage1-ramboot.json", output)
    metadata.update(
        payload_bytes=len(data), payload_sha256=digest(data),
        entry_bytes={key: len(value) for key, value in candidate.items()},
        entry_sha256={key: digest(value) for key, value in candidate.items()},
        kernel_entry=hex(entry), resident_root=os.path.relpath(root, output),
        boot_args=cmdline,
        graphics_sha256=graphics,
        graphics_source=graphics_source,
    )
    if native:
        metadata["native_client"] = native
    if metal_source is not None:
        metadata["metal_source"] = metal_source
    payload.with_suffix(".xnup.json").write_text(json.dumps(metadata, indent=2) + "\n")
    with (output / "SHA256SUMS").open("w") as sums:
        for path in sorted(output.iterdir()):
            if path.name != "SHA256SUMS":
                sums.write(f"{digest(path.read_bytes())}  {path.name}\n")


if __name__ == "__main__":
    main()
