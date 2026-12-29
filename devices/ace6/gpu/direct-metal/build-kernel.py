#!/usr/bin/env python3
"""Compile the Ace 6 Direct Metal kernel sources against a 23G90 XNU build."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import runpy
import subprocess
import sys


HERE = Path(__file__).resolve().parent
BOARD = HERE.parents[1]
KERNEL = BOARD.parents[1]
SOURCE = KERNEL / "xnu26/files"
COMMON = KERNEL / "common"
XNU = runpy.run_path(str(HERE.parent / "build-native-client-ios26.py"))
KERNEL_NAME = XNU["KERNEL"]


def compile_unit(unit, args, config, database):
    path = (KERNEL if unit.startswith("common/") else SOURCE) / unit
    xnu = args.obj.parents[2]
    headers = xnu / "iokit/Kernel"
    common_board = xnu / "bsd/dev/board"
    if unit in config["xnu_recipes"]:
        recipe = config["xnu_recipes"][unit]
        flags = ["-iquote", str((xnu / recipe).parent)]
        if unit == "iokit/Kernel/GenericARMPE.cpp":
            flags.append(f"-I{headers}")
        if unit == "bsd/miscfs/apfs/apfs_rw.c":
            # The cached XNU tree can predate the writer's completion API.
            flags.extend(("-include", str(COMMON / "fs/apfs/apfs_w.h")))
            flags.extend(("-include", str(COMMON / "fs/apfs/apfs_fsw.h")))
    elif unit == "loader_return.c":
        recipe, flags = "osfmk/arm64/loader_return.c", []
    elif unit == "ace6_usb.c":
        recipe = "bsd/dev/board/ace6_usb.c"
        flags = [
            "-iquote", str(args.out / "generated"), "-iquote", str(COMMON / "drivers/board"),
            f"-I{common_board}", f"-I{args.out / 'generated'}",
            f"-I{SOURCE / 'bsd'}", f"-I{COMMON / 'drivers/board/ace6'}",
            f"-I{BOARD / 'ipa'}",
            "-Dhakios_ace6_gpu_batch_stage=adreno8_step", "-DACE6_DIRECT_SCM",
        ]
    else:
        recipe = "iokit/Kernel/BoardGPU.cpp" if path.suffix == ".cpp" else "bsd/dev/board/ace6_gpu_inputs.c"
        flags = [
            f"-I{SOURCE / 'bsd'}", f"-I{SOURCE / 'iokit/Kernel'}",
            f"-I{headers}", f"-I{common_board}", f"-I{COMMON / 'drivers/board/ace6'}",
        ]
        if path.suffix == ".c":
            flags.extend(("-include", "vm/vm_kern_xnu.h"))
        flags.extend(("-Dace6_tl=hakios_tl", "-Dace6_battery_temperature=hakios_battery_temperature"))
        if path.name in {"ace6_adsp.c", "ace6_adsp_dma.c"}:
            flags.append(f"-I{BOARD / 'power'}")
        if path.name == "mhi_pcie_power.c":
            flags.append(f"-I{BOARD / 'power'}")
        if path.name == "adreno8_hfi.c":
            flags.append("-Dace6_cpufreq_touched=ace6_gpu_touch_last")
        if unit in config["wifi_units"] and unit not in config["xnu_recipes"]:
            flags.extend(("-include", str(BOARD / "wifi/K90Namespace.h")))
    if unit in {"bsd/dev/board/drivers.c", "loader_return.c"}:
        flags.append(f"-I{SOURCE / 'bsd'}")
    if unit in {"common/drivers/board/battery.c", "bsd/dev/ace6/power/ace6_battery.c",
                "bsd/dev/ace6/power/ace6_sn28.c"}:
        flags.extend(("-include", "stdbool.h", "-include", "sys/types.h",
                      "-include", str(COMMON / "include/board/input.h")))
    if path.name == "ace6_sn28.c":
        flags.extend((f"-I{BOARD / 'power'}", "-iquote", str(COMMON / "drivers/board")))
    for option, name in (
        (args.full_performance, "ACE6_FULL_PERFORMANCE"),
        (args.wifi_source, "ACE6_WIFI"),
        (args.trace_malloc, "ACE6_TRACE_MALLOC"),
        (args.trace_user_pac, "ACE6_TRACE_USER_PAC"),
        (args.trace_screenshot_ipc, "ACE6_TRACE_SCREENSHOT_IPC"),
    ):
        if option:
            flags.append(f"-D{name}")
    command, cwd = XNU["recipe"](database, "/" + recipe)
    target = args.out / f"{path.name}.o"
    log = args.out / f"{path.name}.log"
    with log.open("w") as stream:
        result = subprocess.run(
            [*command, *flags, str(path), "-o", str(target)],
            cwd=cwd, stdout=stream, stderr=subprocess.STDOUT,
        )
    if result.returncode:
        error = next((line for line in log.read_text().splitlines() if "error:" in line), "failed")
        print(f"{path.name}: {error}")
        return None
    return target


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    xnu = Path(os.environ.get("XNU_SRC", "/root/hakios26-ace6-xnu"))
    deps = Path(os.environ.get("XNUDEPS", "/root/hakios26-xnudeps"))
    parser.add_argument("--obj", type=Path, default=xnu / "BUILD/obj/DEVELOPMENT_ARM64_BCM2837")
    parser.add_argument("--full-performance", action="store_true")
    parser.add_argument("--trace-user-pac", action="store_true")
    parser.add_argument("--trace-malloc", action="store_true")
    parser.add_argument("--trace-screenshot-ipc", action="store_true")
    parser.add_argument("--wifi-source", type=Path, help="Build directory containing the PLQ110 ath12k object")
    args = parser.parse_args()
    args.obj = args.obj.resolve()
    args.out = args.out.resolve()
    args.out.mkdir(parents=True, exist_ok=True)
    service = args.out / "generated/ace6/usb_runtime_generated.inc"
    service.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run([sys.executable, BOARD / "usb/GenerateRuntime26.py", service, "--console-snapshot", "--direct-return"], check=True)
    abi = args.obj.parents[2] / "osfmk/arm/pmap/ace6_zap_window_abi.h"
    if (SOURCE / "bsd/dev/adreno8/ExactZapWindow.h").read_bytes() != abi.read_bytes():
        raise ValueError("common ZAP window ABI changed")

    config = json.loads((SOURCE.parent / "direct-metal.json").read_text())
    units = config["units"]
    replaced = set(config["replaced"])
    # The cached base can predate this APFS writer unit.
    base_objects = {Path(path).name for path in (args.obj / "link.filelist").read_text().splitlines()}
    if "apfs_dir_stats.o" in base_objects:
        replaced.add("apfs_dir_stats.o")
    ath12k = None
    if args.wifi_source:
        ath12k = args.wifi_source.resolve() / "xnu-deps/build/ath12k/out/ath12k.o"
        if b"ace6-wifi: station using en0 factory address" not in ath12k.read_bytes():
            raise ValueError("expected the PLQ110 ath12k build")
        units.extend(config["wifi_units"])
        replaced.update(config["wifi_replaced"])
    if args.full_performance:
        # Use the original callback definitions and worker state from this XNU build.
        for unit in ("osfmk/kern/DirectThreadCall.c", "osfmk/kern/DirectMachTimer.c", "bsd/kern/DirectEventTimer.c"):
            units.append(unit)
            replaced.add(Path(config["xnu_recipes"][unit]).stem + ".o")
    if args.full_performance and not args.wifi_source:
        units.append("osfmk/arm64/psci_smp.c")
        replaced.add("psci_smp.o")
    if args.trace_screenshot_ipc:
        units.extend(config["screenshot_ipc_units"])
        replaced.update(config["screenshot_ipc_replaced"])

    database = (args.obj / "compile_commands.json").read_text().splitlines()
    with ThreadPoolExecutor(int(os.environ.get("JOBS", "6"))) as workers:
        objects = list(workers.map(lambda unit: compile_unit(unit, args, config, database), units))
    print("compiled", sum(obj is not None for obj in objects), "of", len(units))
    if any(obj is None for obj in objects):
        return 1
    if ath12k:
        objects.append(ath12k)
    print(XNU["link"](args.obj, args.out, objects, deps / "host/bin", replaced))
    return 0


if __name__ == "__main__":
    sys.exit(main())
