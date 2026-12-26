# Ace6 battery bring-up (V52 / V53)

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

### SDP policy qualification

`--battery-sdp-qualify` selects `ace6_battmgr=6`. It preserves mode 5
telemetry and reads USB port capability, the PMIC power-role property
and battery presence for a coherent SDP snapshot. An SN28 sample is
eligible for comparison after the gauge transaction and resource release
succeed. The driver logs the calculated ICL, FCC, base FV, raw role and
reasons that block programming. The voltage gear uses the PLQ110
threshold and region-specific hysteresis. The preview uses SN28
temperature for region selection. Loss of the gauge sample or an
incoherent attachment invalidates the comparison.

The charger interface in this profile issues GETs only. Connector
qualification samples the independent left and right thermistors
through PMK8550 SDAM0 on a separate thread call. It reports the
calibrated voltages and the PLQ110 `855` curve temperatures when both
conversions complete. Disconnect, loss of coherent attachment or failed
sampling invalidates the pair. A late result is drained before the
immediate slot can be used again.

In the `battery-33` development snapshot, the opt-in profile now runs a
thread-call monitor at the PLQ110's normal 50 ms cadence. It applies the
normal-boot low-current absolute and battery-relative overheat confirmation,
fast-rise history window, and separate three-vote thermal cooldown and
recovery state. A charger-suspend, Type-C, USB-discharge, or automatic
recovery action has not been connected. The sampler reports `connector_safe`
only for a recent pair of valid readings with no pending confirmation,
cooldown, trip, or recovery state. The 100 C sentinel, out-of-table readings,
failed conversions, stale data, and incomplete attachment checks cannot
qualify a connector for charging. A trip remains latched across stale data,
GLINK resets, detach, and thermal recovery observations.

The active interface remains GET-only in mode 6, so this thermal state is a
qualification and test input. It does not program the charger. Stock thermal
recovery depends on Type-C detection and then changes discharge and suspend
state. Those hardware actions and their positive readback are still required
before enabling SDP charging. The ADC currently uses the stock EOC status
fallback. Mode 3 remains the routine telemetry profile.

### Protected SDP actuation plan

The `battery-34` development snapshot adds the verified non-SOCCP Type-C mode
control encoding. The stock values are DRP `0`, sink `1`, source `2`, and CC
disable `3`, carried by USB property `0x33/0x16`. Host tests cover all four
values and reject values outside the stock range.

The new action planner models the stock USB temperature order without issuing
hardware writes. Overheat protection requires an attached SDP sink with a
positive Type-C detection result, then orders CC disable, a 15 ms settle,
input ICL `0`, a 20 ms settle, and discharge enable. Recovery requires a new
attachment generation, a separate cool and valid readback result, pack and
policy checks, and an active discharge readback. It orders discharge release,
DRP, and a bounded ICL. It never uses `UINT32_MAX` as a recovery shortcut.
### Native SDP policy and protected runtime writes

The `battery-38` development snapshot connects the guarded plan to
`ace6_battmgr=7` after the complete attachment, gauge, SN28 authentication,
connector and charger-state snapshot is coherent. Each PMIC SET is sent and
acknowledged independently. Output disable is applied before ICL zero, and
normal start pauses output, applies ICL, FV, FCC, then enables output.

The user input-suspend and output-disable bits are accepted only from the
corresponding PMIC readbacks after this policy has enabled the attachment.
They are never inferred from battery current or from a stale output state.
The native temperature thresholds use the stock table with one-region
hysteresis. A charging sample above the stock over-FV threshold must occur
three consecutive times before the 10 mV `OVER_FV_VOTER` reduction is added.
Full, detach, stale gauge, failed readback and failed SET paths clear or block
the relevant state and reopen the GLINK channel before retrying.

Host tests cover the temperature latch, over-FV counter, user-stop blocks,
composed FV and ordered runtime SET plan. The current snapshot still requires
one normal SDP charge-demand device run before it can be considered accepted.

The controller confirms the USB power source independently of gauge reads.
If a gauge transaction fails after the first valid sample, IOKit retains
the measured capacity and receives current PMIC status. A start plan still
requires fresh gauge and connector data plus verified GPIO6 state. The worker
drains the active SET response before discarding a start plan invalidated by
a USB event. It also checks the protection inputs before enabling output.
