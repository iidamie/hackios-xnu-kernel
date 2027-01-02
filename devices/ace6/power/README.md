# Ace 6 battery and SDP charging

The current System03 charging profile is described under
[SDP charging](#sdp-charging). The V52/V53 sections below record the initial
read-only GPIO prototype. Current builds use the GENI hardware controller.

Android's actual driver binding is `sn28z729-battery` at `5-0055`, under the
GENI I2C controller at `0x984000`. The runtime FDT resolves its active pin state
to GPIO66 SDA and GPIO67 SCL, both mux 1 (`i2chub0_se1_l0/l1`). Device facts are
in `../battery-hardware.json`. Private Android collection, corrected shell-loop
outputs, FDT and source provenance are in `device-info/battery-v52/` outside the
device repository. The original incorrectly expanded shell outputs are retained
and explicitly excluded from evidence.

The reference is OnePlusOSS's module tree at
`b8d60e4ca773ae7ffcfa62fe9611f2454561b556`,
`vendor/oplus/kernel/charger/v2/gauge_ic/oplus_hal_sn28z729.[ch]`.
The device-owned implementation uses register/protocol facts; the GPL reference
files remain outside this repository and are not embedded in the generated
driver. No binary firmware is added.

The V52/V53 path fixes the 7-bit address to 0x55 and uses only standard read-word
transactions for temperature (0x06), voltage (0x08), flags (0x0a), current
(0x0c) and SOC (0x2c). There is no API for data writes, manufacturer access,
unseal, authentication, firmware/calibration/NVM changes, or charger control.
The host test exhaustively rejects all other byte command values. It also
checks the actual address/command/repeated-start waveform, low-byte-first
readback, final NACK, arbitration loss and bounded clock stretching.

`Sn28Gpio.h` uses output-enable to drive low and input mode to release each
line; it never drives a high bus level. It checks initial mux/configuration,
saves both GPIO configurations and output latches before any write, then
restores them after every sample, including error paths. It never pulses a
bus-clear sequence. Arbitration loss generates no STOP. Boot arguments must
explicitly enable `ace6_usb=1 ace6_gauge=1`. Two additional MMIO pages (8 KiB)
are mapped using `ml_io_map_unmappable`, independently of the eight USB pages.

The first prototype is deliberately contained in the existing polled USB
worker. It attempts five standard word reads every five seconds while the
USB command phase is idle, stops after three initial failed attempts, and
stops on a restoration failure. USB shutdown/emergency quiesce restores any
owned GPIO state. It neither starts the GENI engine nor changes clock, rail,
charger or PMIC configuration. A successful raw sample validates bounded
temperature, voltage and SOC; it does not authenticate the chip or interpret
all flag bits.

Read-only USB queries use hexadecimal values:

| Query | Fields |
|---|---|
| `battery-state` | `s` result, `n` successful samples, `e` failed samples, `r` last attempted register, `g` GPIO restore flag |
| `battery-raw` | last successful sample: `t` temperature word, `v` voltage word, `i` signed-current word, `f` flags, `p` SOC |
| `battery-gpio` | saved configuration `a/b` and latches/input snapshots `x/y` |

Result codes: 0 success; 1 MMIO/IO; 2 incompatible GPIO configuration; 3 bus
busy; 4 NACK; 5 arbitration lost; 6 clock-stretch timeout; 7 restore failure;
8 implausible raw sample; 9 disallowed register. `battery-raw` is unavailable
until a complete valid sample is read. It retains the last good sample after
a failure; consumers must inspect `battery-state` to assess freshness/errors.

V52 hardware results: 20 successful samples, zero failures; 11 valid live
USB snapshots, original GPIO cfg `0x2007/0x2007`, restoration=1 and ownership=0
at return. Final words: temperature=3037, voltage=7691, current=0, flags=0xc0,
SOC=49. The pinned source's -2731 conversion gives 30.6 C. Current is a signed
16-bit word; charger connection, charging state and per-cell voltage are not
inferred from these raw values. Darwin power-source publication, status-bar
integration, independent worker operation without USB, hotplug and long-run
coverage remain later work.

The same boot passed 64 KiB USB SHA/CRC readback, the user-observed desktop
touch/five-finger return and clean DMA/touch/USB log recovery. Touch recorded
261 accepted frames and 22 balanced down/up events with no rejected report.
Automatic key counters also recorded balanced 2/2 power and volume transitions,
but no new complete key UI-observation claim is made. The previous user-confirmed
key baseline remains V50. The historical touch rejection was not specially
retested, following the user's direction.

## V53 native power-source publication

`drivers/power/conf` adds the fourth configured driver, `ACE6_POWER_SOURCE`,
which depends on `ACE6_USB`. `make-power-source.py` generates a self-contained
IOKit translation unit from `PowerSourceContract.h` and `PowerSource.cpp.inc`.
The common reference-phone `BATTERY` driver stays disabled. The class is named
`HakiosBattery`, matching the existing userland's native-power-source check;
the Apple system/root images and injected userland binaries are unchanged.

Only complete validated gauge samples cross the 20-byte C/C++ ABI. Measured SOC,
voltage, signed current, Celsius hundredths and raw flags are published as
IOPMPowerSource properties. CurrentCapacity and MaxCapacity are percentage/100.
Pack voltage is preserved, without an assumed per-cell conversion. Capacity
in mAh, cycles and external-power/charging classifications are not invented.
`Ace6ChargerStateKnown=0` records that charging state remains unknown; charger
properties are omitted. Each update uses native `updateStatus()` notifications.

The `battery-source` USB query reads back actual registry OSNumber properties,
not a second copy of the gauge sample: hexadecimal `s` validity, `p` capacity,
`m` maximum capacity, `n` sequence. Initial IOKit/platform unavailability can
retry on later samples. Sampling no longer requires USB Configured, but it
still uses the USB worker and stops if that worker fails; physical unplug /
replug behavior has not been qualified. Existing GPIO/USB shutdown handles
the hardware; the power-source object itself owns no controller or DMA state.

V53 hardware evidence: 24 successful samples/publications, zero read or publish
failures, 14 advancing valid registry/gauge comparisons, all reporting 48%.
The user explicitly reported `48% 正常 已返回`. The final raw sample was
temperature=3045 (31.4 C), voltage=7664, current=0, flags=0xc0, SOC=48. The
short run passed normal desktop touch and USB cleanup/returned-log export.
Native tests add 20 ABI/units/sign/range/atomic-output cases and two USB cases,
for 565 cases total. The actual linked USB-worker call to `Ace6PowerReport`
was verified. The test establishes one visible percentage match, not visible
tracking across SOC changes, charging/adapter status or long-run reliability.

## 23G90 dual-cell gauge

The dedicated SN28Z729 worker samples every five seconds and restores the
bus resources before publishing. The fixed `DA_STATUS1`
transaction selects `0x0071` at `0x3e`, waits 1 ms after STOP, then reads the
two-byte echo and two little-endian cell voltages. An echo mismatch retries
the transaction after 2 ms, up to three times. Pack voltage and SOC come
from separate standard words. The earlier PMIC-only mode remains `ace6_battmgr=1`.

`--battery-telemetry` selects `ace6_battmgr=3` and the PLQ110 QUP hub S1
controller at `0x984000`. It applies the stock 100 kHz hub timing and GPIO66/67
mux for each sample, then releases the controller and its resource votes.
`--battery-gpio` explicitly selects `ace6_battmgr=2` for comparison.

`ace6_battmgr=4` selects the same GENI gauge with the read-only PMIC charge
probe. It logs the stock `BATT_STATUS`, `BATT_CHG_EN`, and `BATT_CAPACITY`
between two confirmations of USB input presence. Those fields are for
qualification and are not published to the system power source.

`ace6_battmgr=5` enables experimental publication of the charger hardware
state. The stock `OEM_OPCODE_READ_BUFFER` reply supplies the CHGR phase and
enabled charging modes from one snapshot. Trickle, precharge, constant
current and taper report charging when a charge mode is enabled. Inhibit,
pause and disable report not charging. Termination reports full only when
the gauge also reports 100%. An attached input must be confirmed around
the round. USB notifications, transport errors, malformed replies and
expired samples invalidate the charge state. The usual
`--battery-telemetry` profile still selects mode 3.

`HakiosBattery` publishes `Voltage` for the pack and `Ace6Cell1Voltage` and
`Ace6Cell2Voltage` for the cells, all in mV. SOC is published as
`CurrentCapacity` out of 100. `Ace6USBStateKnown` indicates whether the USB snapshot is current,
and `Ace6ChargingState` reports the Linux power-supply status (0 unknown,
1 charging, 2 discharging, 3 not charging, 4 full). `Ace6ChargingStateKnown`
indicates a valid state. The gauge reports discharging with a confirmed
disconnect. USB attachment in modes 2–4 keeps the charge status unknown.

The PMIC supplies the adapter class through the stock `USB_ADAP_TYPE` GET.
The power source publishes available readings as `Ace6USBAdapterType`,
`Ace6USBInputVoltage` (mV), `Ace6USBInputCurrent` (mA) and
`Ace6USBInputPower` (mW). Input power requires both measurements from the
same round. Unknown readings are omitted, and disconnect clears all four
properties. The Apple `AdapterDetails` dictionary carries the adapter
family. Adapter ratings require a source for the negotiated limits.
If a read-only input detail times out, the worker closes and reopens
the PMIC channel before continuing. It retries that field after the
per-field interval or a confirmed input change.

The gauge's read-only SOH word at `0x2e` is optional. `BatteryData`
contains the measured cycle count, learned and design capacities in mAh,
and `Ace6StateOfHealth` when the register returns a valid percentage.
An unavailable SOH leaves the other fields intact. iOS Settings and
`batteryintelligenced` consumption remain to be verified on device.

Mode 5 also reads the OnePlus `OPLUS_DATA` window on GENI at startup and
on a 60-second cadence. `BatteryData` contains `Ace6FirstUseDate` in
YYYYMMDD format and `Ace6OplusUISOH` as a percentage when their separate
checksums and values are valid. The first-use date is distinct from the
manufacture date. Raw gauge SOH and the stored OnePlus UI SOH remain
separate readings.

The same low-frequency GENI sampling reads the stock `IT_STATUS3` selector
`0x0075`. When both words pass the OnePlus HAL range check,
`BatteryData.Qmax` carries the lower cell Qmax as the series-pack value
in mAh. `BatteryData.Ace6CellQmax` preserves the pair in cell order.
A failed refresh retains the last complete pair from this boot. Both fields
are omitted before the first complete pair. In the PLQ110 battery-27 run,
the two cells reported 3603 and 3610 mAh, and Darwin's 3603 mAh series-pack
Qmax matched the stock Android benchmark.

### SDP charging

`--battery-sdp-policy` selects `ace6_battmgr=7` for UFS builds with the local
ADSP firmware. This is the profile accepted on PLQ110 with System03 23G90
through battery-53. Keep this argument in the routine payload. The kernel's
unspecified mode remains disabled, while explicit telemetry and qualification
profiles retain their separate behavior.

Mode 7 reads the SN28 gauge through GENI, authenticates the pack with the
stock AP provider, and reads the CV reduction record from `oplusreserve1`
without writing the partition. A coherent attachment, sink role, dry connector,
fresh gauge, two fresh thermistor readings and an inactive GPIO6 output are
required before the stock ICL/FCC/FV votes can authorize charging.

Startup disables output, releases input suspend, applies bounded ICL, per-cell
FV and FCC, enables output, and reapplies the effective FCC and ICL votes.
Each SET requires its own acknowledgment. Active changes update the affected
limit independently. A USB event invalidates the plan after draining the
in-flight response. Protection failures disable output before suspending input.
The stock temperature-region hysteresis, voltage gear, CV aging and three-sample
over-FV reduction remain active. Hardware readbacks are kept separate from AP
requests and independent user policy inputs.

The normal SDP budget is 500 mA ICL, further bounded by port capability.
The tested temperature and voltage region selected 600 mA FCC and 4510 mV
per-cell FV. FCC property 10 GET is an aggregate firmware value; the hardware
FCC register at SID7 `0x2656` confirmed `0x0c`, or 600 mA. The charger can
operate in constant current while the complete device has net battery discharge.

The two connector thermistors use PMK8550 ADC5 SDAM0 with the stock mailbox,
completion windows, status acknowledgment and slot recovery. A serialized
normal-kernel-priority callout maintains the 50 ms sampling cadence, 50 ms
pair validity and 100 ms freshness checks. PM8550VS GPIO6 uses PPID `0x98d`
and the measured stock electrical configuration. The CC-disable/discharge
overheat and recovery planner has host coverage. Its full hardware executor
and physical overheat/recovery acceptance remain pending.

`--battery-sdp-qualify` selects mode 6 for GET-only charger qualification.
`--battery-telemetry` selects mode 3 for the existing gauge and USB telemetry.
Neither profile enables mode 7 charger SETs.

Clang and GCC ASan/UBSan cover GENI, PMIC request/reply and timeout handling,
ADC5, GPIO6, policy votes, startup failures, active limit updates and IOKit
publication. The stable composition also compiles and links all 104 kernel
units. Hardware evidence covers cold-start and replug charging, both NTCs,
500 mA ICL, 600 mA hardware FCC, USB 64 KiB each way and return to Android.
The battery-53 retained snapshots span about 231 seconds of continuous
attachment without the prior sampler-induced stop. Final sampler totals and
gesture/flush lines were outside that run's retained USB windows.

Battery health details, full-charge and user-pause UI acceptance, extreme
thermal scenarios and additional charging protocols remain pending.

### DCP development profile

`--battery-dcp-policy` selects opt-in mode 8. It adds ordinary 5 V DCP to the
SDP policy using the installed PLQ110 charging module and live device tree.
Raw adapter types 2 and 9 qualify only after the subtype check. VOOC, SVOOC
and QC subtype overrides require their own protocol implementation.

The DCP budget is 10 W at 5 V. The driver applies the stock temperature and
voltage FCC table, display-on vote, authentication and CV/FV reductions.
After starting at 500 mA and confirming output enable, the asynchronous AICL
worker probes through 900, 1200, 1350, 1500, 1750 and 2000 mA. Each step waits
at least 50 ms, checks collapse and then VBUS, and uses the stock fallback
table. First-step collapse permits three delayed retries. A separate final
ICL GET records the effective firmware limit before retaining the result.

Mode 8 executes the normal-protocol thermal shutdown and recovery sequence.
The installed module sends Type-C configuration 3 for shutdown and 4 for
recovery. Type-C GET reports the current role, so the executor uses the stock
SET acknowledgment contract and separate input-suspend and GPIO readbacks.
A trip stays latched across failed actions, unplug and reheat. Successful
recovery requires fresh cool readings, GPIO-low verification, the Type-C SET
ACK and a new attachment qualification before charging resumes.

Clang/GCC ASan/UBSan cover the production worker, AICL, cancellation and thermal
action failure paths, including the production SET/GET result contract. The full
104-unit kernel links. PLQ110 tests confirmed DCP current-limit readback at 2000 mA,
constant-current charging and positive pack current. Host USB re-enumeration
after charger use, independent hardware FCC readback, physical overheat recovery
and the stock cooldown-level mapping remain pending.

### QC 2.0 development profile

`--battery-qc2-policy` selects opt-in mode 9. It retains SDP and DCP and adds
the PLQ110 non-SOCCP QC detection and fixed 5 V / 9 V voltage transitions.
The PMIC worker checks the actual subtype, applies and verifies a 500 mA
transition limit, waits 350 ms after SET, and reads VBUS before permitting
the qualified 9 V AICL budget. The profile retains the normal protection
sequence, stock QC temperature/gearing votes and 5 V rollback with independent readback at
normal exit when the QC source remains attached. QC 3.0, 12 V, and protocol
arbitration with VOOC, SVOOC or UFCS are outside this profile.

### QC 3.0 adapter development profile

`--battery-qc3-compat` selects mode 10. In addition to the mode 9 inputs,
it accepts a raw HVDCP_3 or HVDCP_3P5 report with stock QC subtype 4.
The OnePlus ADSP buck HAL uses the same fixed-voltage requests for these
adapters. Mode 10 retains the 500 mA transition check, measured VBUS,
protection votes, AICL and verified 5 V rollback. Continuous voltage
control requires a confirmed PLQ110 firmware interface.

### UFCS capability probe

`--battery-ufcs-probe` selects mode 11. On a qualified 5 V DCP attachment,
the PMIC worker uses the stock ADSP to identify the adapter, reads device
info, PDOs, vendor e-marker capability, vendor power data, and PMIC wired
VBUS. Both probe modes confirm the 5 V input with the sink qualified on the
current attachment. Adapter `SOURCE_INFO` belongs to monitoring after the
first PDO request. The firmware's verify-ready indication and ADSP MOS readback
are separate observations. The worker checks the physical SC8517 over GENI
SE8, serialized with the SN28 controller's hub accesses. It confirms firmware
exit, ADSP MOS off and SC8517 off before normal DCP AICL can resume. Existing
connector protections and the initial ICL remain active. The reported source
ceiling combines the board current limit, PDO, cable and vendor capabilities.

This profile performs capability discovery at 5 V. The separate
`--battery-ufcs-auth` development profile selects mode 12 and requires a
locally staged `ufcsd` provider job. It loads the unchanged stock provider
only after the battery worker requests it. The worker provisions the ADSP,
negotiates with the adapter, waits for verify-ready, then obtains a separate
firmware verdict. Provisioning replies and user-space responses cannot
authorize an adapter. The verdict is bound to the original attachment and
GLINK transport. This profile stays at 5 V and checks the SC8517 work state
and watchdog register before the probe and before returning DP/DM to DCP.
After a verified adapter's capability, VBUS and MOS reads, mode 12 observes
the current session's PDO power-ready indication for up to the stock HAL's
740 ms wait budget. Reading other notices does not clear that latch.
The probe records the result, then verifies exit and hands off to DCP.

`--battery-ufcs-initial-pdo` selects development mode 13. After the same
authenticated capability checks, it confirms dry USB input and suspends the
buck with USB ICL SET 0 before waiting for power-ready. A read-only SPMI
observer verifies PMIH010X register `0x2564` bit 0 before each PDO SET.
The GLINK suspend property reads `0x2954`, which is the suspend register for
other PMIC models. The ICL GET reports a separate current-limit setting. The only PDO
pair in this profile is 5000 mV / 800 mA. Voltage and current use the shared
PMIC slot with separate acknowledgements. The worker then reads adapter
`SOURCE_INFO`, wired VBUS and both MOS states, and exits. Only the normal buck
policy can restore input, after exit and fresh attachment qualification.
Mode 13 keeps the SC8517 MOS and watchdog off throughout qualification.

`--battery-ufcs-bypass-probe` selects development mode 14. It starts at
5000 mV / 800 mA with the buck suspended. After each pair of acknowledgements
it waits 100 ms, reads PMIC VBUS and verifies that the ADSP MOS and physical
SC8517 are off. It uses the highest cell voltage and the PLQ110 BYPASS
window to calculate the next step. Each pair requires a new power-ready
notification on the authenticated attachment. The unloaded probe has a
10-second deadline and exits on unexpected voltage, loss of suspend or
failure of any existing interlock. DCP resumes only after firmware exit,
both MOS checks and independent VBUS readback. This profile qualifies the
voltage ramp up to the pump-entry window.

`--battery-ufcs-pump-probe` selects mode 15. It confirms SC8517 BYPASS work
under the 800 mA startup request for up to 12 seconds and verifies shutdown
before DCP takes over. `--battery-ufcs-current-probe` selects mode 16. It uses
the same 12-second window to qualify the subsequent 11 V / 800 mA request and
adjusts current within the stock curve and protection votes, capped at 1.6 A.
Both profiles require the device-local UFCS provider and a valid current
session. Mode 16 requires on-device validation.

On PLQ110 the physical SC8517 is the main pump and the ADSP MOS child
exports MOS temperature. The device tree omits ADSP work-start and
watchdog-reset operations for that child. Host coverage includes physical
watchdog configuration readback and the stock shell-temperature current
vote. Modes 11–14 keep the physical pump off.

The UFCS probe profiles also read the separate battery connector, USB connector, and MOS
thermistors through the existing SDAM0 worker. Connector overheat confirmation
and recovery take precedence over these readings. Host checks cover the
same-device ADC5 conversion and the 80 °C, ten-observation UFCS stop rule.
Between those reads, the same worker collects a six-input PM8550 Gen3 group
at the stock fitting thread's five-second interval. It keeps the original
GPIO4 state and checks the stock IIO scale. These are inputs for the future
shell-temperature provider.
High-power runtime integration still needs verified shell temperature, full
charging curves and physical watchdog evidence during sustained charging.

The host control model replays the PLQ110 OnePlus BYPASS startup from
measured wired VBUS, then the 200 ms current steps for the non-PLC path.
Hardware and protection ceilings bound each request. The probe also decodes
ADSP power-ready separately from PDO availability and authentication.
Stock Android kept SC8517 working for a retained 92.9 s SMBus trace with
no writes to the watchdog configuration register during that interval.
The original 1000 ms startup configuration and verified shutdown remain in
place pending confirmation of the physical watchdog's service mechanism.
