/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef ZZNET_ACKPROBE_H
#define ZZNET_ACKPROBE_H

#include <stdint.h>

/* The IP packet may be in the RX or TX window. Use volatile byte reads:
 * a legacy slot's IP header is only word aligned. Check the protocol
 * first, then the server port, before reading any sequence or ACK bytes. */
static inline const volatile uint8_t *zznet_smb_tcp(const volatile uint8_t *ip,
                                                   uint32_t len, unsigned port_off,
                                                   uint32_t *tcp_len)
{
	const volatile uint8_t *tcp;
	uint32_t ihl, total;
	uint8_t first;

	if (len < 40 || ip[9] != 6)
		return 0;
	first = ip[0];
	ihl = (first & 15) * 4;
	if ((first >> 4) != 4 || ihl < 20 || ihl + 20 > len)
		return 0;
	tcp = ip + ihl;
	if (tcp[port_off] != (445 >> 8) || tcp[port_off + 1] != (445 & 255))
		return 0;
	/* A later fragment has no TCP header, even if its data looks like one. */
	if ((ip[6] & 0x1f) || ip[7])
		return 0;
	total = ((uint32_t)ip[2] << 8) | ip[3];
	if (total < ihl + 20)
		return 0;
	if (tcp_len)
		*tcp_len = (total < len ? total : len) - ihl;
	return tcp;
}

static inline uint32_t zznet_tcp_u32(const volatile uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
	       ((uint32_t)p[2] << 8) | p[3];
}

static inline int zznet_smb_ack(const volatile uint8_t *ip, uint32_t len, uint32_t *ack)
{
	const volatile uint8_t *tcp = zznet_smb_tcp(ip, len, 0, 0); /* source port */
	if (!tcp)
		return 0;
	*ack = zznet_tcp_u32(tcp + 8);
	return 1;
}

static inline int zznet_smb_upload(const volatile uint8_t *ip, uint32_t len,
                                   uint32_t *seq, uint32_t *end)
{
	uint32_t size, header;
	const volatile uint8_t *tcp = zznet_smb_tcp(ip, len, 2, &size); /* destination port */
	if (!tcp)
		return 0;
	header = (tcp[12] >> 4) * 4;
	if (header < 20)
		header = 20;
	*seq = zznet_tcp_u32(tcp + 4);
	*end = *seq + (size > header ? size - header : 0);
	return 1;
}

#endif /* ZZNET_ACKPROBE_H */
