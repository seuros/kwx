/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include <sys/types.h>
#include <sys/stat.h>

#include <err.h>
#include <fcntl.h>
#include <sha256.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "bcht_tables.h"

#define	MH_MAGIC_64		0xfeedfacfU
#define	FAT_MAGIC		0xcafebabeU
#define	CPU_TYPE_X86_64		0x01000007U
#define	LC_SEGMENT_64		0x19U
#define	LC_SYMTAB		0x02U
#define	INITVAL_END		0xffffU
#define	HTPHY_NCHAN		123
_Static_assert(HTPHY_NCHAN <= BCHT_NCHANINFO, "channel table too large");

static const uint8_t	*img;
static size_t		 imglen;
static const uint8_t	*mh;
static size_t		 mhlen;

static uint32_t
le32(const uint8_t *p)
{
	return (p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24);
}

static uint64_t
le64(const uint8_t *p)
{
	return (le32(p) | (uint64_t)le32(p + 4) << 32);
}

static uint32_t
be32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]);
}

static void
select_slice(void)
{
	if (imglen >= 8 && be32(img) == FAT_MAGIC) {
		uint32_t n = be32(img + 4);

		for (uint32_t i = 0; i < n; i++) {
			const uint8_t *fa = img + 8 + i * 20;

			if ((size_t)(fa + 20 - img) > imglen)
				break;
			if (be32(fa) != CPU_TYPE_X86_64)
				continue;
			uint32_t off = be32(fa + 8), len = be32(fa + 12);
			if (off > imglen || len > imglen - off)
				errx(1, "truncated x86_64 slice");
			mh = img + off;
			mhlen = len;
			break;
		}
		if (mh == NULL)
			errx(1, "no x86_64 slice");
	} else {
		mh = img;
		mhlen = imglen;
	}
	if (mhlen < 32 || le32(mh) != MH_MAGIC_64)
		errx(1, "not a 64-bit Mach-O image");
}

static bool
vm_to_off(uint64_t va, size_t *off, size_t *avail)
{
	uint32_t ncmds = le32(mh + 16);
	size_t p = 32;

	for (uint32_t i = 0; i < ncmds; i++) {
		if (p + 8 > mhlen)
			return (false);
		uint32_t cmd = le32(mh + p), size = le32(mh + p + 4);
		if (size < 8 || size > mhlen - p)
			return (false);
		if (cmd == LC_SEGMENT_64 && size >= 72) {
			uint64_t vmaddr = le64(mh + p + 24);
			uint64_t fileoff = le64(mh + p + 40);
			uint64_t filesize = le64(mh + p + 48);

			if (va >= vmaddr && va - vmaddr < filesize &&
			    fileoff + filesize <= mhlen) {
				*off = fileoff + (va - vmaddr);
				*avail = filesize - (va - vmaddr);
				return (true);
			}
		}
		p += size;
	}
	return (false);
}

static bool
lookup(const char *name, size_t *off, size_t *avail)
{
	uint32_t ncmds = le32(mh + 16);
	size_t p = 32;

	for (uint32_t i = 0; i < ncmds; i++) {
		if (p + 8 > mhlen)
			break;
		uint32_t cmd = le32(mh + p), size = le32(mh + p + 4);
		if (size < 8 || size > mhlen - p)
			break;
		if (cmd == LC_SYMTAB && size >= 24) {
			uint32_t symoff = le32(mh + p + 8);
			uint32_t nsyms = le32(mh + p + 12);
			uint32_t stroff = le32(mh + p + 16);
			uint32_t strsize = le32(mh + p + 20);

			if (stroff > mhlen || strsize > mhlen - stroff ||
			    symoff > mhlen || nsyms > (mhlen - symoff) / 16)
				errx(1, "bad symbol table");
			const char *strtab = (const char *)mh + stroff;

			for (uint32_t s = 0; s < nsyms; s++) {
				const uint8_t *nl = mh + symoff + s * 16;
				uint32_t strx = le32(nl);

				if (strx >= strsize)
					continue;
				const char *sn = strtab + strx;
				size_t max = strsize - strx;

				if (strnlen(sn, max) == max ||
				    strcmp(sn, name) != 0)
					continue;
				return (vm_to_off(le64(nl + 8), off, avail));
			}
		}
		p += size;
	}
	return (false);
}

static void
emit(const char *name, const uint8_t *data, size_t len)
{
	char path[1024], hash[SHA256_DIGEST_STRING_LENGTH];
	int fd;

	if ((size_t)snprintf(path, sizeof(path), "/boot/firmware/%s", name) >=
	    sizeof(path))
		errx(1, "path too long");
	fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0)
		err(1, "%s", path);
	if (write(fd, data, len) != (ssize_t)len)
		err(1, "%s", path);
	close(fd);
	printf("%s %zu %s\n", path, len, SHA256_Data(data, len, hash));
}

static void
ucode(const char *sym, const char *out)
{
	char szsym[128];
	size_t off, avail, szoff, szavail;
	uint32_t len;

	snprintf(szsym, sizeof(szsym), "%ssz", sym);
	if (!lookup(sym, &off, &avail) || !lookup(szsym, &szoff, &szavail) ||
	    szavail < 4)
		errx(1, "%s not found", sym);
	len = le32(mh + szoff);
	if (len == 0 || len % 4 != 0 || len > avail)
		errx(1, "%s: bad size %u", sym, len);
	emit(out, mh + off, len);
}

static void
initvals(const char *sym, const char *out)
{
	size_t off, avail, len;

	if (!lookup(sym, &off, &avail))
		errx(1, "%s not found", sym);
	for (len = 0; len + 8 <= avail; len += 8) {
		const uint8_t *r = mh + off + len;
		uint16_t addr = r[0] | r[1] << 8, size = r[2] | r[3] << 8;

		if (addr == INITVAL_END) {
			len += 8;
			if (len == 8)
				errx(1, "%s: empty", sym);
			emit(out, mh + off, len);
			return;
		}
		if (size != 2 && size != 4)
			errx(1, "%s: record %zu has size %u", sym, len / 8,
			    size);
	}
	errx(1, "%s: no terminator", sym);
}

static uint8_t	*blob;
static size_t	 bloblen, blobcap;

static void
put(const void *p, size_t n)
{
	if (n > blobcap - bloblen) {
		blobcap = (bloblen + n) * 2;
		if ((blob = realloc(blob, blobcap)) == NULL)
			err(1, NULL);
	}
	memcpy(blob + bloblen, p, n);
	bloblen += n;
}

static void
put32(uint32_t v)
{
	uint8_t b[4] = { v, v >> 8, v >> 16, v >> 24 };

	put(b, sizeof(b));
}

static void
pad4(void)
{
	static const uint8_t zero[3];

	put(zero, -bloblen & 3);
}

static const uint8_t *
symdata(const char *sym, size_t need)
{
	size_t off, avail;

	if (!lookup(sym, &off, &avail))
		errx(1, "%s not found", sym);
	if (avail < need)
		errx(1, "%s: truncated", sym);
	return (mh + off);
}

static bool
chan_freq_ok(u_int chan, u_int freq)
{
	if (chan >= 1 && chan <= 13)
		return (freq == 2407 + 5 * chan);
	if (chan == 14)
		return (freq == 2484);
	if (chan >= 184)
		return (freq == 4000 + 5 * chan);
	return (freq == 5000 + 5 * chan);
}

static void
htphy(void)
{
	const uint8_t *info, *r, *c;
	size_t off, avail, n, nradio;

	n = le32(symdata("_htphytbl_info_sz_rev0", 4));
	if (n == 0 || n > BCHT_NPHYTBL)
		errx(1, "htphytbl_info: bad count %zu", n);
	info = symdata("_htphytbl_info_rev0", n * 24);
	put32(HTPHY_MAGIC);
	put32(HTPHY_VERSION);
	put32(n);
	for (size_t i = 0; i < n; i++) {
		const uint8_t *e = info + i * 24;
		uint32_t len = le32(e + 8), id = le32(e + 12);
		uint32_t toff = le32(e + 16), w = le32(e + 20);
		uint8_t h[8] = { id, w, toff, toff >> 8, len, len >> 8 };

		if (!bcht_phytbl_valid(id, toff, w, len))
			errx(1, "htphytbl_info[%zu]: bad entry", i);
		if (!vm_to_off(le64(e), &off, &avail) ||
		    avail < len * w / 8)
			errx(1, "htphytbl_info[%zu]: bad data", i);
		put(h, sizeof(h));
		put(mh + off, len * w / 8);
		pad4();
	}

	if (!lookup("_regs_2059_rev0v1", &off, &avail))
		errx(1, "regs_2059_rev0v1 not found");
	r = mh + off;
	for (n = nradio = 0;; n++) {
		if ((n + 1) * 4 > avail)
			errx(1, "regs_2059_rev0v1: no terminator");
		if ((r[n * 4] | r[n * 4 + 1] << 8) == INITVAL_END)
			break;
		if (r[n * 4 + 3] != 0)
			nradio++;
	}
	if (nradio == 0 || nradio > BCHT_NRADIOINIT)
		errx(1, "regs_2059_rev0v1: %zu init writes", nradio);
	put32(nradio);
	for (size_t i = 0; i < n; i++)
		if (r[i * 4 + 3] != 0) {
			uint8_t e[4] = { r[i * 4], r[i * 4 + 1], r[i * 4 + 2] };

			put(e, sizeof(e));
		}

	c = symdata("_chan_info_htphyrev1_2059rev0v1",
	    HTPHY_NCHAN * HTPHY_CHAN_LEN);
	put32(HTPHY_NCHAN);
	for (size_t i = 0; i < HTPHY_NCHAN; i++) {
		const uint8_t *e = c + i * HTPHY_CHAN_LEN;

		if (!chan_freq_ok(e[0] | e[1] << 8, e[2] | e[3] << 8))
			errx(1, "chan_info[%zu]: bad channel", i);
		put(e, HTPHY_CHAN_LEN);
		pad4();
	}

	put(symdata("_tpc_txgain_htphy_rev0_2g", BCHT_TXGAIN_LEN * 4),
	    BCHT_TXGAIN_LEN * 4);
	put(symdata("_tpc_txgain_htphy_rev0_5g", BCHT_TXGAIN_LEN * 4),
	    BCHT_TXGAIN_LEN * 4);
	emit("bcm4331_htphy", blob, bloblen);
}

static void
usage(void)
{
	fprintf(stderr, "usage: bcm4331fw [-p] [-r corerev] kext\n");
	exit(1);
}

int
main(int argc, char **argv)
{
	struct stat st;
	char sym[64], out[64];
	const char *rev = "29";
	bool p2p = false;
	int ch, fd;

	while ((ch = getopt(argc, argv, "pr:")) != -1) {
		switch (ch) {
		case 'p':
			p2p = true;
			break;
		case 'r':
			if (strcmp(optarg, "26") != 0 &&
			    strcmp(optarg, "29") != 0)
				errx(1, "corerev must be 26 or 29");
			rev = optarg;
			break;
		default:
			usage();
		}
	}
	argc -= optind;
	argv += optind;
	if (argc != 1)
		usage();

	fd = open(argv[0], O_RDONLY);
	if (fd < 0 || fstat(fd, &st) != 0)
		err(1, "%s", argv[0]);
	imglen = st.st_size;
	if ((img = malloc(imglen)) == NULL)
		err(1, NULL);
	if (read(fd, (void *)(uintptr_t)img, imglen) != (ssize_t)imglen)
		err(1, "%s", argv[0]);
	close(fd);
	select_slice();

	snprintf(sym, sizeof(sym), "_d11ucode%s%s_mimo", p2p ? "_p2p" : "",
	    rev);
	snprintf(out, sizeof(out), "bcm4331_ucode%s", rev);
	ucode(sym, out);
	snprintf(sym, sizeof(sym), "_d11ht0initvals%s", rev);
	snprintf(out, sizeof(out), "bcm4331_initvals%s", rev);
	initvals(sym, out);
	snprintf(sym, sizeof(sym), "_d11ht0bsinitvals%s", rev);
	snprintf(out, sizeof(out), "bcm4331_bsinitvals%s", rev);
	initvals(sym, out);
	htphy();
	return (0);
}
