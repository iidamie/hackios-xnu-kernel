/* Fastboot runs under xu_lock. Copyout and all filesystem I/O run elsewhere. */
#include <os/atomic_private.h>
#include <sys/kauth.h>
#include <sys/sysctl.h>
#include "UsbIpaProtocol.h"

enum ace6_ipa_state {
    IPA_OFFLINE, IPA_IDLE, IPA_RECEIVING, IPA_PENDING, IPA_COPYING, IPA_PROCESSING, IPA_RESULT
};

static bool ipa_enabled;
static unsigned ipa_state;
static uint32_t ipa_crc;
static int ipa_result;
static size_t ipa_bytes;
static uint8_t ipa_mailbox[ACE6_IPA_CHUNK_MAX];

SYSCTL_DECL(_kern_hakios);

static int
ace6_ipa_sysctl SYSCTL_HANDLER_ARGS
{
    if (!os_atomic_load(&ipa_enabled, acquire) || !kauth_cred_issuser(kauth_cred_get())) {
        return EPERM;
    }
    if (req->newptr != USER_ADDR_NULL) {
        int result = 0;
        if (req->newlen != sizeof(result) || req->oldptr != USER_ADDR_NULL) {
            return EINVAL;
        }
        int error = SYSCTL_IN(req, &result, sizeof(result));
        if (error) {
            return error;
        }
        if (!os_atomic_cmpxchg(&ipa_state, IPA_PROCESSING, IPA_COPYING, acq_rel)) {
            return EBUSY;
        }
        ipa_result = result;
        os_atomic_store(&ipa_state, IPA_RESULT, release);
        return 0;
    }
    if (req->oldptr == USER_ADDR_NULL) {
        return EINVAL;
    }
    os_atomic_cmpxchg(&ipa_state, IPA_OFFLINE, IPA_IDLE, acq_rel);
    if (!os_atomic_cmpxchg(&ipa_state, IPA_PENDING, IPA_COPYING, acq_rel)) {
        /* XNU retries EAGAIN inside the system call. Let the daemon wait. */
        return ENODATA;
    }
    int error = SYSCTL_OUT(req, ipa_mailbox, ipa_bytes);
    os_atomic_store(&ipa_state, error ? IPA_PENDING : IPA_PROCESSING, release);
    return error;
}

SYSCTL_PROC(_kern_hakios, OID_AUTO, usb_ipa, CTLTYPE_OPAQUE | CTLFLAG_RW | CTLFLAG_LOCKED,
    NULL, 0, ace6_ipa_sysctl, "S,ace6_ipa_header", "Ace 6 USB IPA inbox");

static bool
ace6_ipa_begin(void)
{
    return ipa_enabled && (os_atomic_cmpxchg(&ipa_state, IPA_IDLE, IPA_RECEIVING, acq_rel) ||
        os_atomic_cmpxchg(&ipa_state, IPA_RESULT, IPA_RECEIVING, acq_rel));
}

static void
ace6_ipa_receive_aborted(void)
{
    os_atomic_cmpxchg(&ipa_state, IPA_RECEIVING, IPA_IDLE, acq_rel);
}

static void
ace6_ipa_receive_done(size_t bytes, uint32_t crc)
{
    ipa_bytes = bytes;
    ipa_crc = crc;
    os_atomic_store(&ipa_state, IPA_PENDING, release);
}

static const char *
ace6_ipa_status(char *text, size_t capacity)
{
    switch (os_atomic_load(&ipa_state, acquire)) {
    case IPA_OFFLINE:
        return "offline";
    case IPA_IDLE:
        return "ready";
    case IPA_RESULT:
        snprintf(text, capacity, "%08x:%d", ipa_crc, ipa_result);
        return text;
    default:
        return "busy";
    }
}
