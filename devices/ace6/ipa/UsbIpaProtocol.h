#ifndef ACE6_USB_IPA_PROTOCOL_H
#define ACE6_USB_IPA_PROTOCOL_H

#include <stdint.h>

#define ACE6_IPA_MAILBOX "kern.hakios.usb_ipa"
#define ACE6_IPA_CHUNK_MAX (2U * 1024U * 1024U)
#define ACE6_IPA_FILE_MAX (UINT64_C(1) << 30)
#define ACE6_IPA_MAGIC UINT32_C(0x31415049) /* IPA1, little endian */

struct ace6_ipa_header {
    uint32_t magic;
    uint32_t length;
    uint64_t offset;
    uint64_t total;
    uint8_t sha256[32];
};

_Static_assert(sizeof(struct ace6_ipa_header) == 56, "USB IPA record layout");

#endif
