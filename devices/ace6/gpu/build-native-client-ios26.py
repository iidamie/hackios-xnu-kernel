#!/usr/bin/env python3
"""Cross-compile NativeAdreno against 23G90 XNU and optionally link its RAM kernel."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
from pathlib import Path
import shlex
import subprocess
import sys


GPU = Path(__file__).resolve().parent
PORT = GPU.parents[2] / "ios26-work/common-ace6"
KERNEL = "mach.development.bcm2837"
UNITS = (
    "native_client_iokit.cpp", "native_client_boot.cpp", "native_client_core.cpp",
    "native_client_submit.cpp", "native_client_timer.cpp", "native_vm.cpp",
    "native_vm_core.cpp", "native_vm_live.c", "native_vm_program.c",
    "native_vm_streams.c", "memory.cpp", "cpu.cpp",
)
BACKEND_UNITS = (
    "clock.c", "inputs.c", "memory_probe.cpp", "power.c", "power_survey.c",
    "rpmh.c", "rpmh_probe.c", "s0_board.cpp", "s0_firmware.cpp", "s0_parse.cpp",
    "s0_probe.cpp", "s0_sha.cpp", "s0_votes.cpp", "socinfo.c",
)
REPLACED = {"ace6_gpu_inputs.o", "ace6_gmu_probe.cpo", "Sm8750CmdDb.o", "Sm8750SocInfo.o",
            "drivers.o", "ace6_usb.o", "MiniIOMobileFramebuffer.cpo", "MiniIOSurface.cpo",
            "loader_return.o"}
ALLOCATION_DIAGNOSTICS = {
    "osfmk/vm/vm_kern.c": "vm_kern.o",
    "iokit/Kernel/IOBufferMemoryDescriptor.cpp": "IOBufferMemoryDescriptor.cpo",
}
PAGING_DIAGNOSTICS = {
    "bsd/miscfs/apfs/apfs_vnops.c": "apfs_vnops.o",
    "osfmk/arm64/sleh.c": "sleh.o",
}
PRIVATE_RAMFS_BACKING = {"bsd/miscfs/ramfs/ramfs.c": "ramfs.o"}


def recipe(database, suffix):
    # XNU emits a trailing comma after each compilation database row.
    rows = (json.loads(line.strip().strip("[,] ")) for line in database if suffix in line)
    row = next(row for row in rows if row["file"].endswith(suffix))
    args = iter(row["arguments"])
    command = []
    for arg in args:
        if arg in ("-o", "-MF", "-MT", "-MQ", "-MJ"):
            next(args)
        elif arg not in (row["file"], "-MMD", "-MD", "-MP"):
            command.append(arg)
    targets = [arg for arg in command if arg.startswith("--target=")]
    if not targets or not targets[-1].startswith("--target=arm64e-apple-ios26."):
        raise ValueError(f"Expected an arm64e iOS 26 compiler recipe for {suffix}")
    return command, row["directory"]


def symbols(paths, kind):
    output = subprocess.check_output(["llvm-nm", "-j", kind, *map(str, paths)], text=True)
    return {line for line in output.splitlines() if line.startswith("_")}


def link(obj, out, objects, host_tools, replaced):
    base_files = (obj / "link.filelist").read_text().splitlines()
    removed = {Path(path).name for path in base_files} & replaced
    if removed != replaced:
        raise ValueError(f"Unexpected common XNU link inputs: missing {sorted(replaced - removed)}")
    filelist = out / "link.filelist"
    # Replace the two GPU implementations as a unit. Their independently
    # compiled SCM, SMMU, ring and clock symbols cannot share one kernel.
    kept = [path for path in base_files if Path(path).name not in replaced]
    filelist.write_text("".join(f"{path}\n" for path in [*kept, *objects]))
    command = shlex.split((obj / ".LDFLAGS").read_text().rstrip("\0\n"))
    if command[0] != "xnu-clang++" or "arm64e" not in command or "-Wl,-kernel" not in command:
        raise ValueError("Unexpected 23G90 XNU link recipe")
    archives = shlex.split((obj / f"{KERNEL}.link" / f"{KERNEL}.linkarchives").read_text())
    output = out / f"{KERNEL}.unstripped"
    env = dict(os.environ, XNU_SDK_VERSION="26.5")
    with (out / "link.log").open("w") as log:
        subprocess.run([
            str(host_tools / command[0]), *command[1:], "-filelist", str(filelist),
            "lastkerneldataconst.o", "lastkernelconstructor.o", "nonlto.o", "version.o",
            "-o", str(output), *archives,
        ], cwd=obj, env=env, stdout=log, stderr=subprocess.STDOUT, check=True)
    stripped = out / KERNEL
    subprocess.run([str(host_tools / "strip"), "-S", "-o", str(stripped), str(output)], check=True)
    return stripped


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("xnu_objects", type=Path, help="23G90 DEVELOPMENT_ARM64_BCM2837 object directory")
    parser.add_argument("output", type=Path)
    parser.add_argument("--firmware-include", type=Path, help="Link the backend using the S0 firmware include")
    parser.add_argument("--allocation-diagnostics", action="store_true",
                        help="Log failed IOKit allocations in the 23G90 kernel")
    parser.add_argument("--paging-diagnostics", action="store_true",
                        help="Log APFS page-in failures and user VM memory errors")
    parser.add_argument("--private-ramfs-backing", action="store_true",
                        help="Keep the kernel-only RAMFS slabs in the private data range")
    parser.add_argument("--host-tools", type=Path, default=Path("/root/hakios26-xnudeps/host/bin"))
    args = parser.parse_args()
    if args.allocation_diagnostics and not args.firmware_include:
        parser.error("--allocation-diagnostics requires --firmware-include")
    if args.paging_diagnostics and not args.firmware_include:
        parser.error("--paging-diagnostics requires --firmware-include")
    if args.private_ramfs_backing and not args.firmware_include:
        parser.error("--private-ramfs-backing requires --firmware-include")
    obj = args.xnu_objects.resolve()
    out = args.output.resolve()
    source = GPU.parent / "drivers/gpu"
    database = (obj / "compile_commands.json").read_text().splitlines()
    cxx, cxx_cwd = recipe(database, "/iokit/Kernel/BoardGPU.cpp")
    c, c_cwd = recipe(database, "/bsd/dev/board/ace6_gpu_inputs.c")
    out.mkdir()
    compat = out / "native-client-alloc-compat.h"
    # Clang 24 asserts in __remove_reference_t for a dependent pointer used
    # by IODeleteData. Use XNU's typeof form in these C++ translation units.
    compat.write_text(
        "#include <IOKit/IOLib.h>\n"
        "#undef os_get_pointee_type\n"
        "#define os_get_pointee_type(ptr) __typeof__(*(ptr))\n"
    )

    generated = out / "native-source"
    subprocess.run([sys.executable, str(GPU / "make-native-memory.py"), "--native-client-diagnostic"],
                   env=dict(os.environ, ACE6_NATIVE_OUTPUT=str(generated)), check=True)
    # Rebuild the generated units that use the current port overlays.
    live_units = {"native_client_iokit.cpp", "native_vm.cpp", "native_client_boot.cpp", "memory.cpp"}
    paths = [(generated if name in live_units else source) / f"hakios.ace6_gpu_{name}"
             for name in UNITS]
    options = []
    firmware_hash = None
    if args.firmware_include:
        firmware = args.firmware_include.resolve()
        manifest = json.loads(firmware.with_name("source-manifest.json").read_text())
        firmware_hash = hashlib.sha256(firmware.read_bytes()).hexdigest()
        if firmware_hash != manifest["firmware_include_sha256"]:
            raise ValueError("S0 firmware include differs from its source manifest")
        subprocess.run([
            "python3", str(GPU.parent / "usb/GenerateRuntime26.py"),
            str(PORT / "drivers/board/ace6/usb_runtime_generated.inc"), "--console-snapshot",
        ], check=True)
        paths.extend(source / f"hakios.ace6_gpu_{name}" for name in BACKEND_UNITS)
        paths.extend((GPU / "NativeClientPlatform26.c", GPU / "NativeClientOffscreen26.cpp",
                      PORT / "drivers/board/drivers.c"))
        options = [
            f"-DHAKIOS_ACE6_GPU_{feature}=1"
            for feature in ("COMMON_LOADER", "CLOCK", "NATIVE_VM", "NATIVE_CLIENT", "RPMH")
        ]
        options.extend(("-I", str(GPU), "-I", str(PORT / "drivers/board/ace6"),
                        "-I", str(obj.parents[2] / "bsd/dev/board")))

    def build(path):
        is_cxx = path.suffix == ".cpp"
        command = [*cxx, "-include", str(compat)] if is_cxx else c
        cwd = cxx_cwd if is_cxx else c_cwd
        flags = list(options)
        # These flattened units contain an older copy of the VM geometry.
        if path.name in {"hakios.ace6_gpu_clock.c", "hakios.ace6_gpu_memory_probe.cpp"}:
            flags.extend(("-include", str(GPU / "NativeVmGeometry.h")))
        if path.name in {"drivers.c", "ace6_usb.c"}:
            command, cwd = recipe(database, f"/bsd/dev/board/{path.name}")
        if path.name == "ace6_usb.c":
            flags.extend(("-iquote", str(PORT / "drivers/board")))
        if path.name == "loader_return.c":
            command, cwd = recipe(database, "/osfmk/arm64/loader_return.c")
            flags = []
        if args.firmware_include and path.name == "hakios.ace6_gpu_inputs.c":
            flags.append("-Dhakios_ace6_gpu_inputs_init=hakios_ace6_gpu_legacy_inputs_init")
        if args.firmware_include and path.name == "hakios.ace6_gpu_s0_probe.cpp":
            flags.append(f'-DHAKIOS_ACE6_GPU_FIRMWARE_INCLUDE="{firmware}"')
        if path.name in {"MiniIOMobileFramebuffer.cpp", "MiniIOSurface.cpp"}:
            command, cwd = recipe(database, f"/iokit/Kernel/{path.name}")
            flags = ["-iquote", str(obj.parents[2] / "iokit/Kernel"), "-iquote", str(GPU)]
        if path in patched_sources:
            relative = patched_sources[path]
            command, cwd = recipe(database, f"/{relative}")
            flags = ["-iquote", str((obj.parents[2] / relative).parent)]
        name = path.name.removeprefix("hakios.ace6_gpu_")
        output = out / f"{name}.o"
        logfile = out / f"{name}.log"
        try:
            with logfile.open("w") as log:
                subprocess.run([*command, *flags, str(path), "-o", str(output)],
                               cwd=cwd, stdout=log, stderr=subprocess.STDOUT, check=True)
        except subprocess.CalledProcessError as exc:
            raise SystemExit(f"Compilation failed ({exc.returncode}). See {logfile}") from None
        return output

    patched_sources = {}
    patch_hashes = {"native_vm_geometry_sha256": hashlib.sha256((GPU / "NativeVmGeometry.h").read_bytes()).hexdigest()}
    replaced = set(REPLACED)
    if args.firmware_include:
        log_snapshot = GPU.parent / "usb/RuntimeLog26.inc"
        return_patch = GPU.parent / "usb/RuntimeReturn26.patch"
        return_overlay = out / "return"
        return_overlay.mkdir()
        loader_return = return_overlay / "loader_return.c"
        ace6_usb = return_overlay / "ace6_usb.c"
        loader_return.write_bytes((obj.parents[2] / "osfmk/arm64/loader_return.c").read_bytes())
        ace6_usb.write_bytes((PORT / "drivers/board/ace6_usb.c").read_bytes())
        subprocess.run(["patch", "--batch", "--fuzz=0", "-p1", "-i", str(return_patch)],
                       cwd=return_overlay, check=True)
        with loader_return.open("ab") as output:
            output.write(b"\n" + log_snapshot.read_bytes())
        paths.extend((ace6_usb, loader_return))
        patch_hashes["runtime_return_patch_sha256"] = hashlib.sha256(return_patch.read_bytes()).hexdigest()
        overlay = out / "display"
        overlay.mkdir()
        display = overlay / "drivers/iokit"
        display.mkdir(parents=True)
        for name in ("MiniIOMobileFramebuffer.cpp", "MiniIOSurface.cpp", "MiniIOSurface.h"):
            (display / name).write_bytes((PORT / "drivers/iokit" / name).read_bytes())
        accelerator_patch = GPU / "patches/accelerator-ios26-discovery.patch"
        handoff_patch = GPU / "patches/desktop-ios26-frame-handoff.patch"
        capture_patch = GPU / "patches/desktop-ios26-frame-capture.patch"
        row_patch = GPU / "patches/desktop-ios26-surface-row.patch"
        for display_patch in (accelerator_patch, handoff_patch, capture_patch, row_patch):
            subprocess.run(["patch", "--batch", "--fuzz=0", "-p1", "-i", str(display_patch)],
                           cwd=overlay, check=True)
        paths.extend(display / name for name in ("MiniIOMobileFramebuffer.cpp", "MiniIOSurface.cpp"))
    for enabled, name, units in (
        (args.allocation_diagnostics, "allocation-diagnostics", ALLOCATION_DIAGNOSTICS),
        (args.paging_diagnostics, "paging-diagnostics", PAGING_DIAGNOSTICS),
        (args.private_ramfs_backing, "private-ramfs-backing", PRIVATE_RAMFS_BACKING),
    ):
        if not enabled:
            continue
        overlay = out / name
        patch = GPU / f"patches/desktop-ios26-{name}.patch"
        for relative in units:
            path = overlay / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes((obj.parents[2] / relative).read_bytes())
            patched_sources[path] = relative
            paths.append(path)
        subprocess.run(["patch", "--batch", "--fuzz=0", "-p1", "-i", str(patch)],
                       cwd=overlay, check=True)
        patch_hashes[f"{name.replace('-', '_')}_patch_sha256"] = hashlib.sha256(
            patch.read_bytes()).hexdigest()
        replaced.update(units.values())

    with ThreadPoolExecutor(max_workers=6) as pool:
        objects = list(pool.map(build, paths))

    kernel = obj / f"{KERNEL}.unstripped"
    needed = symbols(objects, "--undefined-only")
    found = symbols(objects, "--defined-only") | symbols([kernel], "--defined-only")
    report = {
        "compiled_objects": [path.name for path in objects],
        "missing_from_objects_and_kernel": sorted(needed - found),
    }
    (out / "native-client-symbols.json").write_text(json.dumps(report, indent=2) + "\n")
    if args.firmware_include:
        linked = link(obj, out, objects, args.host_tools.resolve(), replaced)
        report.update(kernel=linked.name, firmware_include_sha256=firmware_hash,
                      accelerator_patch_sha256=hashlib.sha256(accelerator_patch.read_bytes()).hexdigest(),
                      desktop_handoff_patch_sha256=hashlib.sha256(handoff_patch.read_bytes()).hexdigest(),
                      desktop_capture_patch_sha256=hashlib.sha256(capture_patch.read_bytes()).hexdigest(),
                      desktop_surface_row_patch_sha256=hashlib.sha256(row_patch.read_bytes()).hexdigest(),
                      desktop_capture_source_sha256=hashlib.sha256(
                          (GPU / "DesktopFrameCapture26.inc").read_bytes()).hexdigest(),
                      runtime_log_sha256=hashlib.sha256(log_snapshot.read_bytes()).hexdigest(),
                      automatic_submission_sha256=hashlib.sha256((GPU / "AutomaticSubmission.h").read_bytes()).hexdigest(),
                      desktop_bo_pool_sha256=hashlib.sha256((GPU / "XnuDesktopBoPool.cpp.inc").read_bytes()).hexdigest(),
                      runtime_submission_plan_sha256=hashlib.sha256(
                          (GPU / "RuntimeSubmissionPlan.h").read_bytes()).hexdigest(),
                      kernel_sha256=hashlib.sha256(linked.read_bytes()).hexdigest())
        report.update(patch_hashes)
        (out / "native-client-symbols.json").write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    main()
