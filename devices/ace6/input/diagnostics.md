# Touch failure telemetry (V51)

V50 recorded one aggregate `bad` report. Its cause cannot be determined from
that build's log. V51 retains the aggregate counter and adds separate raw
read/decode counters and a count of failures observed while stop was requested.
No failures are removed from `bad`, including failures during stop.

The normal stop path acquires the existing touch mutex before requesting stop,
so an in-flight SPI transaction can finish. The IRQ-masked emergency quiesce
path remains unchanged. This fixes a plausible cancellation race without
claiming it explains the historical V50 rejection.

The runtime USB channel exposes read-only `getvar` replies, with hexadecimal
values and at most 55 text bytes:

| Query | Fields |
|---|---|
| `touch-stats` | `f` decoded frames, `b` aggregate rejects, `r` read rejects, `d` decode rejects, `s` rejects while stopping |
| `touch-faults` | `r` last read reason, `d` last decode reason, `i` last offending report index (`ff` if unavailable), `c` last failed packet code, `n` failed packet length |
| `touch-wire` | `h` last failed header, `p` continuation prefix, `t` padding byte, `v` snapshot validity bits |

Read reasons: 0 none/success, 1 header transfer, 2 header marker, 3 oversized
length, 4 invalid header status, 5 continuation transfer, 6 continuation
prefix, 7 padding. Decode reasons: 0 none/success, 1 layout/length, 2 slot ID,
3 duplicate slot ID, 4 coordinate bounds. Read/decode reasons retain the last
failure of their respective category; index/code/length/wire describe the most
recent failure overall. Zero-initialized fields before the first failure are
unavailable; consult the counters.

Snapshot validity bit 0 means the four-byte header transfer completed; bit 1
means the entire continuation transfer completed. Failed transfers never copy
partially written or uninitialized RX data into telemetry. These bounded
snapshots contain framing bytes only, not contact coordinates.

The getter uses `lck_mtx_try_lock`; a busy touch driver produces `FAILtouch busy`
without waiting under the USB mutex. A busy reply is not a report failure.
Each query is an independent snapshot, so frames may advance between queries.
No extra SPI transaction, report command, firmware operation, acceptance rule,
or bus delay is added. The first eight rejected packets are logged; final
quiesce logs always include counters, last reasons and framing snapshots.

The host return monitor samples these queries approximately every five seconds
after the boot/probe client exits, then exports the final log after five-finger
return. V51 hardware results: 20 valid live counter samples, 494 decoded frames,
55 balanced down/up events, zero read/decode/stop-time failures, successful
64 KiB USB readback and clean touch/DMA shutdown. Busy diagnostic replies were
also observed without a blocked input worker. No rejection reproduced in this
short run; V50's historical cause and long-run reliability remain unproven.
