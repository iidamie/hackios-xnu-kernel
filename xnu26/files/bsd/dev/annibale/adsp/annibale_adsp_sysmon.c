/* ADSP firmware coordination over QRTR SSCTL. */
#include <kern/clock.h>
#include <libkern/libkern.h>
#include <sys/annibale_qmi.h>
#include <sys/annibale_qrtr.h>
#include <sys/param.h>
#include "ace6_adsp_glink.h"

extern void hakios_tl(const char *format, ...) __printflike(1, 2);
#define say(...) hakios_tl("ace6-adsp-sysmon: " __VA_ARGS__)
#define SSCTL_SERVICE             43u
#define SSCTL_ADSP_INSTANCE     0x14u
#define SSCTL_SHUTDOWN          0x21u
#define SSCTL_SHUTDOWN_TXN         1u

static _Atomic uint32_t sysmon_service_port;
static _Atomic bool sysmon_shutdown_ack;
static _Atomic uint32_t sysmon_shutdown_reply;

static uint64_t now_us(void)
{
	uint64_t ns = 0;
	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / 1000ULL;
}

static void sleep_us(uint32_t us) { delay_for_interval(us, NSEC_PER_USEC); }

static void sysmon_server(__unused void *context, bool arrived, uint32_t service, uint32_t version,
    uint32_t instance, uint32_t node, uint32_t port)
{
	if (service == SSCTL_SERVICE && version == 2 && instance == SSCTL_ADSP_INSTANCE && node == ACE6_ADSP_QRTR_NODE) {
		sysmon_service_port = arrived ? port : 0;
	}
}

static void sysmon_receive(__unused void *context, uint32_t node, uint32_t port, const void *data, size_t length)
{
	const uint8_t *message = data;
	if (node != ACE6_ADSP_QRTR_NODE || port != sysmon_service_port || length < QMI_HEADER_SIZE ||
	    message[3] != SSCTL_SHUTDOWN || message[4] != 0 ||
	    (size_t)(message[5] | (message[6] << 8)) != length - QMI_HEADER_SIZE) return;
	if (message[0] == QMI_INDICATION && length == QMI_HEADER_SIZE) {
		sysmon_shutdown_ack = true;
	} else if (message[0] == QMI_RESPONSE && message[1] == SSCTL_SHUTDOWN_TXN && message[2] == 0 &&
	    length == QMI_HEADER_SIZE + 7 && message[7] == 2 && message[8] == 4 && message[9] == 0) {
		/* Standard QMI result TLV 0x02: two little-endian u16 values. Zero is reserved for no reply. */
		uint32_t result = message[10] | ((uint32_t)message[11] << 8);
		uint32_t error = message[12] | ((uint32_t)message[13] << 8);
		sysmon_shutdown_reply = result || error ? (error << 16) | 2u : 1u;
	}
}

bool ace6_adsp_sysmon_stop(bool (*shutdown_ack)(void))
{
	if (!ace6_adsp_glink_qrtr_ready()) return false;
	sysmon_service_port = 0;
	sysmon_shutdown_ack = false;
	sysmon_shutdown_reply = 0;
	bool confirmed = false;
	struct annibale_qrtr_port *sysmon_port = annibale_qrtr.open(sysmon_receive, sysmon_server, NULL);
	if (!sysmon_port) return false;
	if (annibale_qrtr.lookup(sysmon_port, SSCTL_SERVICE, 2, SSCTL_ADSP_INSTANCE) != 0) goto out;
	annibale_qrtr_fresh();
	uint64_t deadline = now_us() + 500000;
	while (!sysmon_service_port && ace6_adsp_glink_qrtr_ready() && now_us() < deadline) {
		ace6_adsp_glink_poll();
		sleep_us(1000);
	}
	if (!sysmon_service_port) {
		say("SSCTL service unavailable\n");
		goto out;
	}
	static const uint8_t request[QMI_HEADER_SIZE] = { QMI_REQUEST, SSCTL_SHUTDOWN_TXN, 0, SSCTL_SHUTDOWN, 0, 0, 0 };
	int error = annibale_qrtr.send(sysmon_port, ACE6_ADSP_QRTR_NODE, sysmon_service_port, request, sizeof(request));
	if (error) {
		say("SSCTL shutdown request failed: %d\n", error);
		goto out;
	}
	deadline = now_us() + 2000000;
	do {
		if (ace6_adsp_glink_qrtr_ready()) ace6_adsp_glink_poll();
		/* PLQ110 supplies shutdown-ack. As in qcom_sysmon, that event or the ready
		 * indication establishes completion independently of the QMI response. */
		confirmed |= sysmon_shutdown_ack || (shutdown_ack && shutdown_ack());
		if (confirmed && sysmon_shutdown_reply) break;
		sleep_us(1000);
	} while (now_us() < deadline);
	say("SSCTL shutdown response=%u error=%u ready=%u\n", sysmon_shutdown_reply & 0xffffu,
	    sysmon_shutdown_reply >> 16, confirmed);
out:
	annibale_qrtr.close(sysmon_port);
	return confirmed;
}
