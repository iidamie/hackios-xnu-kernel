/* Enabled only by the RAM qualification profile. Never log addresses or packet contents. */
static bool ace6_dhcp_trace;
static unsigned ace6_dhcp_lines[2];

void ace6_wifi_trace_dhcp(void);

void
ace6_wifi_trace_dhcp(void)
{
	__atomic_store_n(&ace6_dhcp_trace, true, __ATOMIC_RELAXED);
}

static const char *
ace6_dhcp_type(const uint8_t *options, size_t length)
{
	static const char *const names[] = {
		"unknown", "discover", "offer", "request", "decline", "ack", "nak", "release", "inform",
	};
	while (length) {
		unsigned option = *options++;
		length--;
		if (option == 255) {
			break;
		}
		if (option == 0) {
			continue;
		}
		if (!length || options[0] > length - 1) {
			break;
		}
		unsigned size = *options++;
		if (option == 53 && size == 1 && options[0] < sizeof(names) / sizeof(names[0])) {
			return names[options[0]];
		}
		options += size;
		length -= size + 1;
	}
	return names[0];
}

static void
ace6_trace_dhcp(bool outgoing, bool delivered, const uint8_t *frame, size_t length)
{
	enum { UDP_HEADER = 8, BOOTP_WITH_COOKIE = 240 };
	if (length < ETHER_HDR_LEN + 20 + UDP_HEADER + BOOTP_WITH_COOKIE ||
	    frame[12] != 0x08 || frame[13] != 0x00) {
		return;
	}
	const uint8_t *ip = frame + ETHER_HDR_LEN;
	size_t header_length = 4 * (ip[0] & 0xf);
	if ((ip[0] >> 4) != 4 || header_length < 20 || ip[9] != IPPROTO_UDP ||
	    (ip[6] & 0x3f) || ip[7] || header_length + UDP_HEADER + BOOTP_WITH_COOKIE > length - ETHER_HDR_LEN) {
		return;
	}
	const uint8_t *udp = ip + header_length;
	unsigned source = (udp[0] << 8) | udp[1], destination = (udp[2] << 8) | udp[3];
	bool from_server = source == 67 && destination == 68;
	if (!from_server && !(source == 68 && destination == 67)) {
		return;
	}
	size_t ip_length = (ip[2] << 8) | ip[3], udp_length = (udp[4] << 8) | udp[5];
	if (udp_length < UDP_HEADER + BOOTP_WITH_COOKIE || header_length + udp_length > ip_length) {
		return;
	}
	const uint8_t *bootp = udp + UDP_HEADER;
	if (bootp[0] != (from_server ? 2 : 1) || bootp[1] != 1 || bootp[2] != ETHER_ADDR_LEN ||
	    memcmp(bootp + 236, "\x63\x82\x53\x63", 4) != 0) {
		return;
	}
	bool own = net_link && memcmp(bootp + 28, net_link->address, ETHER_ADDR_LEN) == 0;
	if (__atomic_fetch_add(&ace6_dhcp_lines[own], 1, __ATOMIC_RELAXED) >= (own ? 32 : 8)) {
		return;
	}
	size_t bytes_present = length - (bootp - frame);
	if (bytes_present > udp_length - UDP_HEADER) {
		bytes_present = udp_length - UDP_HEADER;
	}
	annibale_wifi_tell("ace6-wifi: en0 DHCP %s %s %s %s client=%s broadcast=%u\n",
	    outgoing ? "tx" : "rx", from_server ? "server" : "client",
	    ace6_dhcp_type(bootp + BOOTP_WITH_COOKIE, bytes_present - BOOTP_WITH_COOKIE),
	    delivered ? (outgoing ? "queued" : "delivered") : "dropped",
	    own ? "local" : "other", (bootp[10] >> 7) & 1);
}

static void
ace6_trace_dhcp_output(mbuf_t packet, size_t length, bool sent)
{
	uint8_t start[576];
	size_t have = length < sizeof(start) ? length : sizeof(start);
	if (have && mbuf_copydata(packet, 0, have, start) == 0) {
		ace6_trace_dhcp(true, sent, start, have);
	}
}
