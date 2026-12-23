/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * FreeBSD MT7925 pre-attach probe.  Build: cc -o mthm-fwstate mthm-fwstate.c
 * Run as root before loading a Wi-Fi driver.  No reset, ownership request,
 * BAR activation, or firmware download.  A snapshot cannot identify the loader.
 */
#include <sys/types.h>
#include <sys/ioctl.h>
#include <sys/pciio.h>
#include <vm/vm.h>

#include <err.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>

/* MT7925 fixed BAR0 window for conn_host_csr_top (chip base 0x7c060000). */
#define	LPCTL	0xe0010
#define	MISC	0xe00f0
#define	N9_RDY	0x3

int
main(void)
{
	struct pci_match_conf match = { .pc_vendor = 0x14c3, .pc_device = 0x7925,
	    .flags = PCI_GETCONF_MATCH_VENDOR | PCI_GETCONF_MATCH_DEVICE };
	struct pci_conf dev;
	struct pci_conf_io scan = { .patterns = &match, .num_patterns = 1,
	    .pat_buf_len = sizeof(match), .matches = &dev,
	    .match_buf_len = sizeof(dev) };
	struct pci_io attached = { 0 };
	struct pci_bar_mmap bar = { .pbm_reg = 0x10,
	    .pbm_memattr = VM_MEMATTR_DEVICE };	/* read-only mapping */
	const volatile uint32_t *regs;
	uint32_t lpctl, misc;
	int fd;

	/* FreeBSD requires FWRITE for BAR mmap, even for read-only mappings. */
	if ((fd = open("/dev/pci", O_RDWR)) < 0)
		err(1, "/dev/pci");
	if (ioctl(fd, PCIOCGETCONF, &scan) < 0)
		err(1, "PCIOCGETCONF");
	if (scan.num_matches != 1)
		errx(1, "MT7925 not found");
	attached.pi_sel = bar.pbm_sel = dev.pc_sel;
	if (ioctl(fd, PCIOCATTACHED, &attached) < 0)
		err(1, "PCIOCATTACHED");
	if (attached.pi_data)
		errx(1, "driver attached; not a pre-attach sample");
	if (ioctl(fd, PCIOCBARMMAP, &bar) < 0)
		err(1, "map BAR0 (must already be enabled)");
	close(fd);
	if (bar.pbm_bar_length < MISC + sizeof(misc))
		errx(1, "BAR0 too small");
	regs = (const volatile uint32_t *)((const char *)bar.pbm_map_base +
	    bar.pbm_bar_off);
	misc = regs[MISC / 4];
	lpctl = regs[LPCTL / 4];
	printf("pci%u:%u:%u:%u 14c3:7925  CONN_ON_MISC=%#010x  LPCTL=%#010x\n",
	    dev.pc_sel.pc_domain, dev.pc_sel.pc_bus, dev.pc_sel.pc_dev,
	    dev.pc_sel.pc_func, misc, lpctl);
	if (misc == UINT32_MAX || lpctl == UINT32_MAX)
		errx(1, "all-ones register read; firmware state unknown");
	printf("N9 firmware ready bits: %u/3 (%s)\n", misc & N9_RDY,
	    (misc & N9_RDY) == N9_RDY ? "ready" : "not ready");
	return (0);
}
