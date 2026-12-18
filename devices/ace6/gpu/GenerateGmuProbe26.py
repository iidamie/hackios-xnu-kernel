#!/usr/bin/env python3
"""Build the local input for the 23G90 GMU firmware parser and layout planner."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess


HERE = Path(__file__).resolve().parent
ADRENO = HERE.parents[3] / "references" / "UniXNU-Adreno830"
LOCAL_INCLUDE = re.compile(r'^#include "([^"]+)"$', re.MULTILINE)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--cp-firmware-dir", type=Path)
    args = parser.parse_args()

    pins = (HERE / "generated" / "Ace6GpuFirmwarePins.h").read_text(encoding="utf-8")

    def firmware_input(path, name):
        firmware = path.read_bytes()
        size = int(re.search(rf"ACE6_GPU_FW_{name}_BYTES (\d+)", pins)[1])
        digest = bytes.fromhex("".join(re.findall(
            r"0x([0-9a-f]{2})", re.search(rf"ACE6_GPU_FW_{name}_SHA256 (\{{[^}}]+\}})", pins)[1]
        )))
        if len(firmware) != size or hashlib.sha256(firmware).digest() != digest:
            parser.error(f"{name} firmware length or SHA-256 differs from the Ace 6 pin")
        return name.lower(), firmware

    images = [firmware_input(args.firmware, "GMU")]
    if args.cp_firmware_dir:
        for name, filename in (("SQE", "gen80000_sqe.fw"), ("AQE", "gen80000_aqe.fw"),
                               ("ZAP", "gen80000_zap.mbn")):
            images.append(firmware_input(args.cp_firmware_dir / filename, name))

    pins_json = json.loads((HERE / "source-pins.json").read_text(encoding="utf-8"))
    revision = next(source["revision"] for source in pins_json["sources"]
                    if source["component"] == "Adreno830")

    def source(name, repo=ADRENO, pin=revision):
        return subprocess.check_output(
            ["git", "-C", str(repo), "show", f"{pin}:{name}"],
            encoding="utf-8",
        )

    def dependency(name):
        if name in ("AdrenoPM4.h", "AdrenoPM4.c"):
            pin = next(item["revision"] for item in pins_json["sources"]
                       if item["component"] == "AdrenoPM4")
            return source(name, ADRENO.with_name("UniXNU-main") / "kits" / "AdrenoPM4", pin)
        if name in ("Sm8750Rpmh.h", "Sm8750SocInfo.h", "Sm8750Scm.h"):
            return source("platform/sm8750/" + name)
        local = HERE / name
        return local.read_text(encoding="utf-8") if local.is_file() else source(name)

    included = set()

    def expand(text):
        def header(match):
            name = match[1]
            if name in included:
                return ""
            included.add(name)
            if name == "NativeAdrenoGmuMemory.h":
                memory = source(name)
                types = memory[memory.index("enum : uint32_t {"):
                               memory.index("struct NativeAdrenoGmuMemoryLayout")]
                return ("#include <IOKit/IOTypes.h>\n#include <stddef.h>\n#include <stdint.h>\n" + types +
                        "class NativeAdrenoGmuMemory;\n")
            if name == "Sm8750Rpmh.h":
                rpmh = dependency(name)
                votes = rpmh[rpmh.index("    Sm8750RpmhLowSvs"):rpmh.index("    Sm8750RpmhKernelStackBytes")]
                requests = rpmh[rpmh.index("typedef struct Sm8750RpmhCmd"):rpmh.index("typedef enum {\n    Sm8750RpmhStepNone")]
                return ('#include "ace6/Sm8750CmdDb.h"\nenum { Sm8750RpmhMaxCommands = 16,\n'
                        + votes + "};\n" + requests)
            if name == "ZapMetadata.h":
                # The 23G90 board owns a dedicated page using its XNU VM allocator.
                return "class Ace6ZapMetadata;\n"
            if name in ("GmuStage.h", "ArmSmmu4K.h", "Sm8750Scm.h"):
                return ""  # Already included by the firmware probe translation unit.
            return f"\n/* {name} */\n" + expand(dependency(name)) + "\n"

        return LOCAL_INCLUDE.sub(header, text)

    # Reuse the parser and pure layout planner without importing their VM or MMIO services.
    gmu_source = source("A830GmuFirmware.cpp")
    helpers = gmu_source[gmu_source.index("uint32_t le32("):gmu_source.index("void completeStores()")]
    parse = gmu_source[gmu_source.index("IOReturn A830GmuFirmware::parse("):
                       gmu_source.index("IOReturn A830GmuFirmware::plan(")]
    memory = source("NativeAdrenoGmuMemory.cpp")
    planner_helpers = (memory[memory.index("namespace {"):memory.index("/* The CPU view")] +
                       memory[memory.index("NativeAdrenoGmuRegion fixedRegion("):
                              memory.index("/* A plan allocate()")]+ "}\n")
    planner = memory[memory.index("IOReturn NativeAdrenoGmuPlanRequests("):
                     memory.index("int NativeAdrenoGmuMemory::indexOf(")]
    rpmh = source("platform/sm8750/Sm8750Rpmh.c")
    bcm = rpmh[rpmh.index("uint32_t Sm8750BcmCommand("):rpmh.index("int Sm8750RpmhRailRequest(")]
    bandwidth = rpmh[rpmh.index("typedef enum { GmuTable, HostVote }"):rpmh.index("int Sm8750RpmhHostDdrRequest(")]
    socinfo = source("platform/sm8750/Sm8750SocInfo.c")
    levels = socinfo[socinfo.index("static int bin_valid("):]
    hfi = source("A830Hfi.cpp").split("/* ---- kernel services", 1)[0]
    boot = ('#include "A830Votes.h"\n' + bcm + bandwidth + 'extern "C" {\n' + levels + '\n}\n'
            + source("A830Votes.cpp") + hfi
            + dependency("Ace6GpuBoard.cpp")
            + '#include "GmuBoot.h"\n#include "GmuLiveMemory.h"\n'
            + dependency("XnuHfiProtocol.cpp.inc"))
    output = [
        f"/* Generated locally using Adreno830 {revision} (MIT). */\n",
        "#define ACE6_GMU_PROBE_HAS_FIRMWARE 1\n",
        pins,
        expand('#include "A830GmuFirmware.h"\n#include <string.h>\n'
               f"namespace {{\n{helpers}}}\n{parse}"),
        "/* Keep the planner's private range helper distinct from the parser's. */\n",
        "#define within nativeGmuPlanWithin\n",
        planner_helpers,
        planner,
        "#undef within\n",
        expand(source("NativeAdrenoSha256.cpp")),
        expand(boot),
    ]
    if args.cp_firmware_dir:
        cp = source("A830Cp.cpp")
        ring = source("NativeAdrenoRing.cpp")
        pm4 = dependency("AdrenoPM4.c")
        zap = source("A830Zap.cpp")
        rail_max = "enum { Sm8750RpmhRange = -34 };\n"
        rail_max += rpmh[rpmh.index("static int arc_usable("):rpmh.index("int Sm8750RpmhArcLevel(")]
        rail_max += rpmh[rpmh.index("int Sm8750RpmhArcTop("):rpmh.index("uint32_t Sm8750BcmCommand(")]
        # The board checks each fixed packet at WPTR and owns the aperture and DMA backing.
        output.append("#define ACE6_GPU_CP_FIRMWARE 1\n")
        output.append(expand(
            rail_max + '#include "GxPowerLease.h"\n#include "GxRailPlan.h"\n#include "CpInitLease.h"\n'
            '#include "CpBufferLayout.h"\n#include "CpExecutionMemory.h"\n'
            '#include "A830Cp.h"\n#include "A830HwInit.h"\n'
            '#include "A830Profile.h"\n#include "A830Zap.h"\n#include "NativeAdrenoPwrup.h"\n'
            '#include "ZapSession.h"\n#include "CpPostVerify.h"\n'
            + cp[cp.index("namespace {"):cp.index("static_assert(A830_HWINIT_PWRUP_COUNT")]
            + "}\n"
            + cp[cp.index("A830HwInitConfig A830HwInitDefaults()"):cp.index("void A830Cp::dumpLocked()")]
            + cp[cp.index("IOReturn A830Cp::exitSecure("):cp.index("/* a8xx_set_hwcg(on)")]
            + source("NativeAdrenoPwrup.cpp")
            + ring[ring.index("const NativeAdrenoRingRegs NativeAdrenoRingGen8Regs"):
                   ring.index("NativeAdrenoRingFence NativeAdrenoRing::observeFence(")]
            + pm4[:pm4.index("static AdrenoPM4Status decode(")]
            + zap[zap.index("namespace {"):zap.index("IOReturn ioreturnOf(")]
            + "}\n"
            + zap[zap.index("IOReturn A830Zap::parseMdt("):zap.index("IOReturn A830Zap::init(")]
        ))
    for name, firmware in images:
        output.append(f"static const uint8_t ace6_{name}_firmware[] = {{\n")
        for offset in range(0, len(firmware), 16):
            output.append("    " + ", ".join(f"0x{byte:02x}" for byte in firmware[offset:offset + 16]) + ",\n")
        output.append("};\n")
    args.output.write_text("".join(output), encoding="utf-8")


if __name__ == "__main__":
    main()
