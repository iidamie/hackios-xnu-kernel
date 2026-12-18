// SPDX-License-Identifier: MIT
#ifndef ACE6_TOUCH_DIAGNOSTICS_H
#define ACE6_TOUCH_DIAGNOSTICS_H
#include "S3910Contacts.h"
// Caller supplies snprintf (libkern in XNU; libc in native tests).
struct ace6_touch_diagnostics {
  unsigned frames,bad,read_bad,decode_bad,stop_bad;
  unsigned last_read,last_decode,index,code,bytes;
  struct ace6_tcm_wire wire;
};
static int ace6_touch_format(unsigned selector,const struct ace6_touch_diagnostics *d,
    char *out,size_t capacity) {
  int n;
  if(!out||capacity<56||selector>2)return 0;
  if(selector==0)n=snprintf(out,capacity,"f=%x b=%x r=%x d=%x s=%x",
    d->frames,d->bad,d->read_bad,d->decode_bad,d->stop_bad);
  else if(selector==1)n=snprintf(out,capacity,"r=%x d=%x i=%x c=%x n=%x",
    d->last_read,d->last_decode,d->index,d->code,d->bytes);
  else n=snprintf(out,capacity,"h=%02x%02x%02x%02x p=%02x%02x t=%02x v=%x",
    d->wire.header[0],d->wire.header[1],d->wire.header[2],d->wire.header[3],
    d->wire.prefix[0],d->wire.prefix[1],d->wire.padding,d->wire.valid);
  return n>=0&&(size_t)n<capacity;
}
#endif
