// SPDX-License-Identifier: MIT
// Read-only bootstrap state, from pinned OnePlus Ace6 GCC/Sun pinctrl sources.
// No FIFO reads, command submission, GPIO/clock writes, reset or firmware load.
STATIC CONST volatile UINT64 TouchStateStamp[] = {
  0x3150535436454341ULL, 0x100000ULL, 0xA90000ULL, 0xF100000ULL,
  0x152008ULL, 0x1183CCULL, 0x123140ULL, 0x123144ULL
};

STATIC UINT32 TouchStateRead32 (UINT64 Address)
{
  MemoryFence ();
  UINT32 Value = *(volatile UINT32 *)(UINTN)Address;
  MemoryFence ();
  return Value;
}

STATIC VOID TouchStateProbe (VOID)
{
  STATIC CONST UINT32 Pins[] = {48, 49, 50, 51, 161, 162};
  BOOLEAN PinmuxReady = TRUE, ValuesReadable = TRUE;
  Line ("=== ACE6 TOUCH READ-ONLY STATE V32 ===\r\n");
  Line ("GCC=%Lx SE=%Lx TLMM_GPIO=%Lx\r\n", TouchStateStamp[1], TouchStateStamp[2], TouchStateStamp[3]);
  // GPIO CTL and IN_OUT only. Do not read/ack interrupt status registers.
  for (UINTN I = 0; I < ARRAY_SIZE (Pins); I++) {
    UINT64 Address = TouchStateStamp[3] + (UINT64)Pins[I] * 0x1000;
    UINT32 Cfg = TouchStateRead32 (Address), Io = TouchStateRead32 (Address + 4);
    UINT32 Mux = (Cfg >> 2) & 15;
    Line ("GPIO%u cfg=%08x io=%08x mux=%u oe=%u in=%u out=%u\r\n",
      Pins[I], Cfg, Io, Mux, (Cfg >> 9) & 1, Io & 1, (Io >> 1) & 1);
    if (Cfg == MAX_UINT32 || Io == MAX_UINT32) ValuesReadable = FALSE;
    if (I < 4 && Mux != 1) PinmuxReady = FALSE;
  }
  UINT32 Vote = TouchStateRead32 (TouchStateStamp[4]);
  UINT32 Se = TouchStateRead32 (TouchStateStamp[5]);
  UINT32 Master = TouchStateRead32 (TouchStateStamp[6]);
  UINT32 Slave = TouchStateRead32 (TouchStateStamp[7]);
  Line ("GCC vote=%08x S4_CBCR=%08x M_AHB=%08x S_AHB=%08x\r\n", Vote, Se, Master, Slave);
  if (Vote == MAX_UINT32 || Se == MAX_UINT32 || Master == MAX_UINT32 || Slave == MAX_UINT32)
    ValuesReadable = FALSE;
  // A strict prerequisite gate: an all-zero/protected read cannot authorize
  // SE access. Require all three AP votes as well as non-halted CBCRs.
  BOOLEAN ClocksProven = ValuesReadable && (Vote & 0x04300000U) == 0x04300000U &&
    ((Se | Master | Slave) & 0x80000000U) == 0;
  Line ("STATE pinmux_ready=%u clock_gate_proven=%u readable=%u\r\n", PinmuxReady, ClocksProven, ValuesReadable);
  if (ClocksProven) {
    UINT32 Firmware = TouchStateRead32 (TouchStateStamp[2] + 0x68);
    UINT32 Status = TouchStateRead32 (TouchStateStamp[2] + 0x40);
    Line ("SE FW_REV=%08x protocol=%u STATUS=%08x\r\n", Firmware, (Firmware >> 8) & 255, Status);
    Line ("READINESS=%a\r\n", PinmuxReady && ((Firmware >> 8) & 255) == 1 ?
      "SPI_CONTROLLER_PREREQUISITES" : "PINMUX_OR_SPI_FIRMWARE_NOT_READY");
  } else {
    Line ("SE register reads SKIPPED: clocks not proven on.\r\n");
    Line ("READINESS=CLOCK_GATE_NOT_PROVEN\r\n");
  }
  Line ("ACE6 TOUCH STATE READ COMPLETE; no bus transaction executed.\r\n");
  Line ("Touch communication, chip power and contacts remain UNQUALIFIED.\r\n");
}
