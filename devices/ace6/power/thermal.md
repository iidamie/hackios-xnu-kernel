# Ace6 TSENS observation (V54)

The runtime FDT, Android `qcom-tsens` bindings and the pinned OnePlus kernel's
`drivers/thermal/qcom/tsens-v2.c`, `tsens.c` and `tsens.h` establish this layout:

| Bank | TM | SROT | Channels |
|---|---|---|---|
| 0 | 0x0c228000 | 0x0c222000 | 15 |
| 1 | 0x0c229000 | 0x0c223000 | 7 |
| 2 | 0x0c22a000 | 0x0c224000 | 16 |
| 3 | 0x0c22b000 | 0x0c225000 | 9 |

`thermal-hardware.json` and `ThermalLayout.h` retain the FDT's 47 channel names.
The private `device-info/thermal-v54/live-layout-verification.json` binds all
addresses, channel counts and zone references to the exact FDT packaged into
the temporary boot image. References are GPL source outside this device tree;
the device-owned observer implements register facts without embedding those
reference files. Source revision: `affd9c73e846c6a0e4c8d564f5baedd448a65570`.

`ThermalRead.h` accepts a read-only callback. It checks SROT major version 2/3,
TSENS enable and reset state, then observes TM status words at 0xa0 + 4*id.
It requires bit 21 VALID, sign-extends bits 11:0, and converts deci-Celsius to
milli-Celsius. Missing/all-ones, invalid-bit and out-of-range readings are
excluded. It makes at most three immediate status reads per sensor, then waits
for the next normal two-second snapshot. TRDY is captured for diagnostics;
per-sensor VALID is authoritative for this v2-compatible layout. Hardware
reported version 0x30010000 and TRDY=8. A new snapshot clears previous values,
so a failed sensor is not silently reused as a fresh measurement.

`XnuThermal.inc` adds eight 4 KiB pages through `ml_io_map_unmappable`, reads
only the allowlisted version/control/status/ready addresses, and has no write
operation. It neither acquires interrupts nor changes calibration, clock, trip
or protection registers. The existing common `THERMAL` driver stays disabled.
This prototype runs in the USB worker, including when USB is unconfigured;
worker failure/hotplug and an independent worker remain separate work. It does
not connect the common driver's automatic stop/throttling functions.

Readonly sysctls: `kern.hakios.thermal_max_mc` (-273000 if unavailable),
`thermal_valid_sensors` and `thermal_polls`. USB replies use hexadecimal fields:

| Query | Fields |
|---|---|
| `thermal-state` | `n` polls, `g` valid channels, `b` bank mask, `t` signed 32-bit maximum mC, `h` index in the FDT-derived channel list |
| `thermal-top` | channel name and signed decimal mC |
| `thermal-b0` .. `thermal-b3` | `v` version, `c` control, `r` ready, `m` valid sensor mask, `t` signed maximum mC |

An unavailable maximum is INT32_MIN in USB snapshots, not a zero-degree reading.
Queries are separate snapshots; the polling sequence may advance between them.
The host persists every response and captures the final raw log after return.

V54 evidence: 95 polling rounds; 26 captured full 47/47-channel live snapshots;
hot maxima 40.5-42.8 C, with `cpu-0-0-1` the named hottest channel. Final bank
masks were 0x7fff/0x7f/0xffff/0x1ff and maxima 40.9/38.6/37.8/37.2 C. Each
final bank had zero errors. This is an observation test, not a calibration,
load, emergency-stop or throttling test. Native tests add 72 layout/decoding/
register-bounds/retry/freshness checks and eight USB cases, for 645 total.

The same run retained successful battery publication (38 updates, zero failures),
user-confirmed desktop/battery-display/touch behavior, 64 KiB USB readback and
normal return cleanup. No special test of the deferred historical touch issue
was performed.

The charger-path audit identified the FDT-compatible `oplus,hal_sm8350` source
in `vendor/oplus/kernel/charger/v2/charger_ic/oplus_hal_adsp.c`: USB online and
battery status are queried through PMIC GLINK (`PMIC_RTR_ADSP_APPS`, ADSP
charger protection domain). That communication path is not yet qualified in
HakiOS, and charger state/control remain unimplemented. The audit is private
`device-info/thermal-v54/charger-path-audit.json`; no charging classification
was inferred from gauge current/flags or forced USB VBUS values.
