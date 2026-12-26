// SPDX-License-Identifier: MIT
// Fixed-address gauge telemetry with a whitelist of read-only MAC selectors.
#ifndef ACE6_SN28_READ_H
#define ACE6_SN28_READ_H
#include <stdbool.h>
#include <stdint.h>
enum xg_result {XgOk,XgIo,XgConfig,XgBusy,XgNack,XgArbitration,XgClock,XgRestore,XgData,XgRegister,XgEcho};
enum {XgSda,XgScl};
enum {XgAddress = 0x55, XgWriteAddress = XgAddress << 1, XgReadAddress = XgWriteAddress | 1,
 XgMac = 0x3e, XgDaStatus1 = 0x0071, XgItStatus3 = 0x0075, XgOplusData = 0x00b1 };
enum { XgRemainingCapacity = 0x10, XgFullCapacity = 0x12, XgCycleCount = 0x2a, XgStateOfHealth = 0x2e };
struct xg_bus {void *ctx;int (*low)(void *,unsigned,unsigned);int (*sample)(void *,unsigned);void (*delay)(void *,unsigned);};
struct xg_gauge_io {
 void *ctx;
 enum xg_result (*read)(void *, unsigned, uint8_t *, unsigned);
 enum xg_result (*select_mac)(void *, uint16_t);
 void (*delay)(void *, unsigned);
};
static int xg_register_allowed(unsigned r){
 return r==6||r==8||r==10||r==12||r==44||r==XgRemainingCapacity||r==XgFullCapacity||r==XgCycleCount||r==XgStateOfHealth;
}
static enum xg_result xg_clock_high(struct xg_bus *b){
 if(!b->low(b->ctx,XgScl,0))return XgIo;
 for(unsigned n=0;n<1000;n++){int v=b->sample(b->ctx,XgScl);if(v<0)return XgIo;if(v)return XgOk;b->delay(b->ctx,1);}return XgClock;
}
static enum xg_result xg_start(struct xg_bus *b, bool repeated){
 if(!b->low(b->ctx,XgSda,0))return XgIo;
 // After the register ACK, keep SCL low for Standard-mode tLOW before releasing it.
 if(repeated)b->delay(b->ctx,5);
 enum xg_result r=xg_clock_high(b);if(r)return r;
 int v=b->sample(b->ctx,XgSda);if(v<0)return XgIo;if(!v)return XgBusy;
 b->delay(b->ctx,5);if(!b->low(b->ctx,XgSda,1))return XgIo;b->delay(b->ctx,5);
 return b->low(b->ctx,XgScl,1)?XgOk:XgIo;
}
static enum xg_result xg_stop(struct xg_bus *b){
 if(!b->low(b->ctx,XgSda,1))return XgIo;b->delay(b->ctx,5);
 enum xg_result r=xg_clock_high(b);if(r)return r;b->delay(b->ctx,5);
 if(!b->low(b->ctx,XgSda,0))return XgIo;b->delay(b->ctx,5);
 int v=b->sample(b->ctx,XgSda);return v<0?XgIo:v?XgOk:XgBusy;
}
static enum xg_result xg_send(struct xg_bus *b,unsigned byte){
 for(int bit=7;bit>=0;bit--){unsigned one=(byte>>bit)&1;
  if(!b->low(b->ctx,XgSda,!one))return XgIo;b->delay(b->ctx,5);
  enum xg_result r=xg_clock_high(b);if(r)return r;
  if(one){int v=b->sample(b->ctx,XgSda);if(v<0)return XgIo;if(!v)return XgArbitration;}
  b->delay(b->ctx,5);if(!b->low(b->ctx,XgScl,1))return XgIo;
 }
 if(!b->low(b->ctx,XgSda,0))return XgIo;b->delay(b->ctx,5);
 enum xg_result r=xg_clock_high(b);if(r)return r;int ack=b->sample(b->ctx,XgSda);
 b->delay(b->ctx,5);if(!b->low(b->ctx,XgScl,1)||ack<0)return XgIo;
 return ack?XgNack:XgOk;
}
static enum xg_result xg_receive(struct xg_bus *b,unsigned nack,uint8_t *out){
 unsigned value=0;if(!b->low(b->ctx,XgSda,0))return XgIo;
 for(unsigned bit=0;bit<8;bit++){
  b->delay(b->ctx,5);enum xg_result r=xg_clock_high(b);if(r)return r;
  int v=b->sample(b->ctx,XgSda);if(v<0)return XgIo;value=(value<<1)|(unsigned)v;
  b->delay(b->ctx,5);if(!b->low(b->ctx,XgScl,1))return XgIo;
 }
 if(!b->low(b->ctx,XgSda,!nack))return XgIo;b->delay(b->ctx,5);
 enum xg_result r=xg_clock_high(b);if(r)return r;b->delay(b->ctx,5);
 if(!b->low(b->ctx,XgScl,1)||!b->low(b->ctx,XgSda,0))return XgIo;
 *out=(uint8_t)value;return XgOk;
}
static inline enum xg_result
xg_finish(struct xg_bus *bus, enum xg_result result)
{
 // Never generate STOP if the bus belongs to another master.
 if (result == XgArbitration || result == XgBusy) return result;
 enum xg_result stopped = xg_stop(bus);
 return result ? result : stopped;
}

// SMBus I2C block reads have a fixed byte count and no prefixed length byte.
static inline enum xg_result
xg_read_bytes(struct xg_bus *bus, unsigned reg, uint8_t *data, unsigned count)
{
 enum xg_result result = xg_start(bus, false);
 if (result) return result;
 if (!(result = xg_send(bus, XgWriteAddress)) && !(result = xg_send(bus, reg)) &&
     !(result = xg_start(bus, true)) && !(result = xg_send(bus, XgReadAddress))) {
  for (unsigned index = 0; index < count && !result; index++) {
   result = xg_receive(bus, index == count - 1, &data[index]);
  }
 }
 return xg_finish(bus, result);
}

static inline uint16_t
xg_le16(const uint8_t *data)
{
 return (uint16_t)(data[0] | ((uint16_t)data[1] << 8));
}

static inline enum xg_result
xg_gauge_read_word(const struct xg_gauge_io *io, unsigned reg, uint16_t *out)
{
 if (!xg_register_allowed(reg)) return XgRegister;
 uint8_t data[2];
 enum xg_result result = io->read(io->ctx, reg, data, sizeof(data));
 if (!result) *out = xg_le16(data);
 return result;
}

static inline enum xg_result
xg_gpio_read(void *ctx, unsigned reg, uint8_t *data, unsigned count)
{
 return xg_read_bytes(ctx, reg, data, count);
}

static inline enum xg_result
xg_gpio_select_mac(void *ctx, uint16_t command)
{
 struct xg_bus *bus = ctx;
 if (command != XgDaStatus1) return XgRegister;
 enum xg_result result = xg_start(bus, false);
 if (result) return result;
 if (!(result = xg_send(bus, XgWriteAddress)) && !(result = xg_send(bus, XgMac)) &&
     !(result = xg_send(bus, command & 0xff))) {
  result = xg_send(bus, command >> 8);
 }
 return xg_finish(bus, result);
}

static inline void
xg_gpio_delay(void *ctx, unsigned usec)
{
 struct xg_bus *bus = ctx;
 bus->delay(bus->ctx, usec);
}

static inline enum xg_result
xg_gauge_read_mac(const struct xg_gauge_io *io, uint16_t command, uint8_t *data, unsigned bytes)
{
 // The OnePlus extended command uses Write Word, STOP, 1 ms, then a read with an echo.
 for (unsigned attempt = 0; attempt < 4; attempt++) {
  if (attempt) io->delay(io->ctx, 2000);
  enum xg_result result = io->select_mac(io->ctx, command);
  if (result) return result;

  io->delay(io->ctx, 1000);
  result = io->read(io->ctx, XgMac, data, bytes);
  if (result) return result;
  if (xg_le16(data) == command) return XgOk;
 }
 return XgEcho;
}

static inline enum xg_result
xg_gauge_read_cells(const struct xg_gauge_io *io, uint16_t cells[2])
{
 uint8_t data[6];
 enum xg_result result = xg_gauge_read_mac(io, XgDaStatus1, data, sizeof(data));
 if (!result) {
  cells[0] = xg_le16(data + 2);
  cells[1] = xg_le16(data + 4);
 }
 return result;
}

static inline enum xg_result
xg_gauge_read_qmax(const struct xg_gauge_io *io, uint16_t cells[2])
{
 // SN28Z729 IT_STATUS3 returns ten bytes after the MAC echo. The first
 // two words are the learned chemical capacities in mAh, in cell order.
 uint8_t data[12];
 enum xg_result result = xg_gauge_read_mac(io, XgItStatus3, data, sizeof(data));
 if (result) return result;
 uint16_t first = xg_le16(data + 2), second = xg_le16(data + 4);
 if (first < 10 || first > 12000 || second < 10 || second > 12000) return XgData;
 cells[0] = first;
 cells[1] = second;
 return XgOk;
}

struct xg_eco_details {
 uint32_t first_use_yyyymmdd;
 int32_t ui_soh_percent;
};

static inline struct xg_eco_details
xg_decode_eco_details(const uint8_t data[27])
{
 // OnePlus SN28Z729 OPLUS_DATA offsets 20 and 23, preceded by the two-byte MAC echo.
 const uint8_t *date = data + 22;
 const uint8_t *soh = data + 25;
 struct xg_eco_details details = { .ui_soh_percent = -1 };
 if ((uint8_t)(soh[0] + soh[1]) == 0xff && soh[0] <= 100) details.ui_soh_percent = soh[0];
 if ((uint8_t)(date[0] + date[1] + date[2]) != 0xff) return details;
 uint16_t word = xg_le16(date);
 unsigned year = (word >> 9) + 1980, month = (word >> 5) & 15, day = word & 31;
 static const uint8_t days[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
 if (!month || month > 12 || !day) return details;
 unsigned leap = month == 2 && year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
 if (day <= days[month - 1] + leap) details.first_use_yyyymmdd = year * 10000 + month * 100 + day;
 return details;
}

static inline struct xg_eco_details
xg_gauge_read_eco_details(const struct xg_gauge_io *io)
{
 uint8_t data[27];
 if (xg_gauge_read_mac(io, XgOplusData, data, sizeof(data)) == XgOk) return xg_decode_eco_details(data);
 return (struct xg_eco_details){ .ui_soh_percent = -1 };
}

static inline enum xg_result
xg_read_word(struct xg_bus *bus, unsigned reg, uint16_t *out)
{
 if (!bus || !out || !bus->low || !bus->sample || !bus->delay) return XgIo;
 const struct xg_gauge_io io = {bus, xg_gpio_read, xg_gpio_select_mac, xg_gpio_delay};
 return xg_gauge_read_word(&io, reg, out);
}

static inline enum xg_result
xg_read_cells(struct xg_bus *bus, uint16_t cells[2])
{
 if (!bus || !cells || !bus->low || !bus->sample || !bus->delay) return XgIo;
 const struct xg_gauge_io io = {bus, xg_gpio_read, xg_gpio_select_mac, xg_gpio_delay};
 return xg_gauge_read_cells(&io, cells);
}
struct xg_raw {uint16_t temperature,voltage,flags,current,soc;};
static inline int xg_raw_valid(const struct xg_raw *r){
 return r->temperature>=2331&&r->temperature<=3731&&r->voltage>=4000&&r->voltage<=10000&&r->soc<=100;
}

struct xg_pack {
 uint16_t cell_mv[2], pack_mv, soc;
 uint16_t remaining_mah, full_mah, cycles;
 int32_t temperature_centi, current_ua;
 int32_t soh_percent;
};

static inline enum xg_result
xg_gauge_read_pack(const struct xg_gauge_io *io, struct xg_pack *out)
{
 struct xg_raw raw = {0};
 struct xg_pack pack = {0};
 enum xg_result result = xg_gauge_read_cells(io, pack.cell_mv);
 if (!result) result = xg_gauge_read_word(io, 0x08, &raw.voltage);
 if (!result) result = xg_gauge_read_word(io, 0x2c, &raw.soc);
 if (!result) result = xg_gauge_read_word(io, 0x06, &raw.temperature);
 if (!result) result = xg_gauge_read_word(io, 0x0c, &raw.current);
 if (result) return result;
 if (!xg_raw_valid(&raw) || pack.cell_mv[0] < 1000 || pack.cell_mv[0] > 5000 ||
     pack.cell_mv[1] < 1000 || pack.cell_mv[1] > 5000) return XgData;

 // SN28 thresholds from the OnePlus gauge HAL. Zero RM and cycle count are valid.
 result = xg_gauge_read_word(io, XgRemainingCapacity, &pack.remaining_mah);
 if (!result) result = xg_gauge_read_word(io, XgFullCapacity, &pack.full_mah);
 if (!result) result = xg_gauge_read_word(io, XgCycleCount, &pack.cycles);
 if (result) return result;
 if (pack.remaining_mah > 12000 || pack.full_mah < 10 || pack.full_mah > 12000 ||
     pack.cycles > 5000) return XgData;

 // Stock SOH is an unscaled SMBus word. An unavailable SOH must not discard the pack sample.
 uint16_t soh;
 pack.soh_percent = xg_gauge_read_word(io, XgStateOfHealth, &soh) == XgOk && soh <= 100 ? soh : -1;

 pack.pack_mv = raw.voltage;
 pack.soc = raw.soc;
 pack.temperature_centi = ((int32_t)raw.temperature - 2731) * 10;
 pack.current_ua = (raw.current & 0x8000 ? (int32_t)raw.current - 0x10000 : raw.current) * 1000;
 *out = pack;
 return XgOk;
}

static inline enum xg_result
xg_read_pack(struct xg_bus *bus, struct xg_pack *out)
{
 if (!bus || !out || !bus->low || !bus->sample || !bus->delay) return XgIo;
 const struct xg_gauge_io io = {bus, xg_gpio_read, xg_gpio_select_mac, xg_gpio_delay};
 return xg_gauge_read_pack(&io, out);
}
#endif
