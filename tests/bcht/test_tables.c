/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include <sys/param.h>

#include <assert.h>
#include <errno.h>
#include <stdio.h>

#include "bcht_tables.h"

int
main(void)
{
	static const uint16_t channels[] = { 36, 38 };
	/* Firmware words must decode correctly even from unaligned storage. */
	_Alignas(4) uint8_t buf[4096] = { 0 };
	uint8_t *start = buf + 1, *p = start, *count, *first;
	struct bcht_tables t;
	size_t len;

	le32enc(p, HTPHY_MAGIC);
	le32enc(p + 4, HTPHY_VERSION);
	count = p + 8;
	le32enc(count, BCHT_NPHYTBL);
	first = p = count + 4;
	for (size_t i = 0; i < BCHT_NPHYTBL; i++) {
		p[0] = 63;
		p[1] = 8U << (i % 3);
		le16enc(p + 2, 1023);
		le16enc(p + 4, 1);
		le32enc(p + 8, 0x12345678);
		p += 12;
	}
	le32enc(p, 1);	/* one radio write */
	p += 8;
	le32enc(p, nitems(channels));
	p += 4;
	for (size_t i = 0; i < nitems(channels); i++) {
		le16enc(p, channels[i]);
		p += roundup2(HTPHY_CHAN_LEN, 4);
	}
	le32enc(p, 0x10203040);
	p += BCHT_TXGAIN_LEN * 4;
	le32enc(p, 0xaabbccdd);
	p += BCHT_TXGAIN_LEN * 4;
	len = p - start;

	assert(bcht_tables_parse(&t, start, len) == 0);
	assert(bcht_phytbl_word(t.phytbl[1].data, t.phytbl[1].width) == 0x5678);
	assert(bcht_phytbl_word(t.phytbl[2].data, t.phytbl[2].width) ==
	    0x12345678);
	assert(bcht_phytbl_word(t.txgain_2g, 32) == 0x10203040);
	assert(bcht_phytbl_word(t.txgain_5g, 32) == 0xaabbccdd);
	assert(bcht_chan_lookup(&t, 36) != NULL);
	assert(bcht_chan_lookup(&t, 38) == NULL);	/* present but unsupported */
	assert(bcht_chan_lookup(&t, 40) == NULL);	/* allowed but absent */

	assert(bcht_tables_parse(&t, start, len - 1) == EINVAL);
	le32enc(count, BCHT_NPHYTBL + 1);
	assert(bcht_tables_parse(&t, start, len) == EINVAL);
	le32enc(count, BCHT_NPHYTBL);
	/* Keep the padded payload size unchanged: only the address is invalid. */
	first[0] = 64;
	assert(bcht_tables_parse(&t, start, len) == EINVAL);
	first[0] = 63;
	le16enc(first + 2, 1024);
	assert(bcht_tables_parse(&t, start, len) == EINVAL);
	le16enc(first + 2, 1023);
	le16enc(first + 4, 2);
	assert(bcht_tables_parse(&t, start, len) == EINVAL);
	puts("bcht tables: ok");
	return (0);
}
