/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include "mthm.h"

CTASSERT(sizeof(struct mthm_patch_hdr) == 96);
CTASSERT(sizeof(struct mthm_patch_sec) == 64);
CTASSERT(sizeof(struct mthm_fw_region) == 40);
CTASSERT(sizeof(struct mthm_fw_trailer) == 36);

#define	MTHM_FW_MAX_SECTIONS	32

struct mthm_fw_sec {
	uint32_t	offs;
	uint32_t	addr;
	uint32_t	len;
	uint32_t	mode;
	bool		skip;
};

struct mthm_fw_plan {
	struct mthm_fw_sec	sec[MTHM_FW_MAX_SECTIONS];
	u_int			nsec;
	uint32_t		start;
};

static int
mthm_fw_patch_mode(uint32_t info, uint32_t *modep)
{
	uint32_t mode = MTHM_DL_MODE_NEED_RSP;

	if (info != MTHM_PATCH_SEC_NOT_SUPPORT) {
		switch (MTHM_PATCH_SEC_ENC_TYPE(info)) {
		case MTHM_PATCH_SEC_ENC_PLAIN:
			break;
		case MTHM_PATCH_SEC_ENC_AES:
			mode |= MTHM_DL_MODE_ENCRYPT |
			    MTHM_DL_MODE_RESET_SEC_IV;
			mode |= ((info & MTHM_PATCH_SEC_ENC_AES_KEY) <<
			    MTHM_DL_MODE_KEY_IDX_SHIFT) & MTHM_DL_MODE_KEY_IDX;
			break;
		case MTHM_PATCH_SEC_ENC_SCRAMBLE:
			mode |= MTHM_DL_MODE_ENCRYPT |
			    MTHM_DL_CONFIG_ENCRY_MODE_SEL |
			    MTHM_DL_MODE_RESET_SEC_IV;
			break;
		default:
			return (EINVAL);
		}
	}
	*modep = mode;
	return (0);
}

static uint32_t
mthm_fw_ram_mode(uint8_t feature)
{
	uint32_t mode = MTHM_DL_MODE_NEED_RSP;

	if ((feature & MTHM_FW_FEATURE_ENCRYPT) != 0)
		mode |= MTHM_DL_MODE_ENCRYPT | MTHM_DL_MODE_RESET_SEC_IV;
	if ((feature & MTHM_FW_FEATURE_ENCRY_MODE) != 0)
		mode |= MTHM_DL_CONFIG_ENCRY_MODE_SEL;
	mode |= ((feature & MTHM_FW_FEATURE_KEY_IDX) >>
	    MTHM_FW_FEATURE_KEY_IDX_SHIFT) << MTHM_DL_MODE_KEY_IDX_SHIFT;
	return (mode);
}

static void
mthm_fw_str(char *dst, size_t dstsz, const char *src, size_t srcsz)
{
	size_t i;

	for (i = 0; i < srcsz && i < dstsz - 1 && src[i] >= ' ' &&
	    src[i] <= '~'; i++)
		dst[i] = src[i];
	dst[i] = '\0';
}

static int
mthm_fw_patch_parse(const struct mthm_fwimg *img, struct mthm_fw_plan *plan,
    struct mthm_fwinfo *fi)
{
	const struct mthm_patch_hdr *hdr;
	const struct mthm_patch_sec *sec;
	uint64_t table_end;
	uint32_t n;

	memset(plan, 0, sizeof(*plan));
	if (img->size < sizeof(*hdr) || img->size > INT32_MAX)
		return (EINVAL);
	hdr = (const struct mthm_patch_hdr *)img->data;
	n = be32dec(&hdr->desc.n_region);
	table_end = sizeof(*hdr) + (uint64_t)n * sizeof(*sec);
	if (n == 0 || n > MTHM_FW_MAX_SECTIONS || table_end > img->size)
		return (EINVAL);
	sec = (const struct mthm_patch_sec *)(img->data + sizeof(*hdr));
	for (u_int i = 0; i < n; i++, sec++) {
		struct mthm_fw_sec *s = &plan->sec[i];

		if ((be32dec(&sec->type) & MTHM_PATCH_SEC_TYPE_MASK) !=
		    MTHM_PATCH_SEC_TYPE_INFO)
			return (EINVAL);
		s->offs = be32dec(&sec->offs);
		s->addr = be32dec(&sec->addr);
		s->len = be32dec(&sec->len);
		if (s->len == 0 || s->offs < table_end ||
		    (uint64_t)s->offs + s->len > img->size)
			return (EINVAL);
		if (mthm_fw_patch_mode(be32dec(&sec->sec_key_idx),
		    &s->mode) != 0)
			return (EINVAL);
	}
	plan->nsec = n;
	mthm_fw_str(fi->patch_build, sizeof(fi->patch_build),
	    hdr->build_date, sizeof(hdr->build_date));
	mthm_fw_str(fi->patch_platform, sizeof(fi->patch_platform),
	    hdr->platform, sizeof(hdr->platform));
	fi->patch_hw_sw_ver = be32dec(&hdr->hw_sw_ver);
	return (0);
}

static int
mthm_fw_ram_parse(const struct mthm_fwimg *img, struct mthm_fw_plan *plan,
    struct mthm_fwinfo *fi)
{
	const struct mthm_fw_trailer *tr;
	const struct mthm_fw_region *reg;
	uint64_t offs = 0;
	size_t table;
	u_int n, ndl = 0;

	memset(plan, 0, sizeof(*plan));
	if (img->size < sizeof(*tr) || img->size > INT32_MAX)
		return (EINVAL);
	tr = (const struct mthm_fw_trailer *)(img->data + img->size -
	    sizeof(*tr));
	n = tr->n_region;
	if (n == 0 || n > MTHM_FW_MAX_SECTIONS ||
	    img->size - sizeof(*tr) < n * sizeof(*reg))
		return (EINVAL);
	table = img->size - sizeof(*tr) - n * sizeof(*reg);
	reg = (const struct mthm_fw_region *)(img->data + table);
	for (u_int i = 0; i < n; i++, reg++) {
		struct mthm_fw_sec *s = &plan->sec[i];

		s->offs = offs;
		s->addr = le32dec(&reg->addr);
		s->len = le32dec(&reg->len);
		s->mode = mthm_fw_ram_mode(reg->feature_set);
		s->skip = (reg->feature_set & MTHM_FW_FEATURE_NON_DL) != 0;
		offs += s->len;
		if (offs > table || (!s->skip && s->len == 0))
			return (EINVAL);
		if (!s->skip &&
		    (reg->feature_set & MTHM_FW_FEATURE_OVERRIDE_ADDR) != 0)
			plan->start = s->addr;
		if (!s->skip)
			ndl++;
	}
	if (ndl == 0)
		return (EINVAL);
	plan->nsec = n;
	mthm_fw_str(fi->ram_ver, sizeof(fi->ram_ver), tr->fw_ver,
	    sizeof(tr->fw_ver));
	mthm_fw_str(fi->ram_build, sizeof(fi->ram_build), tr->build_date,
	    sizeof(tr->build_date));
	fi->ram_regions = n;
	return (0);
}

static int
mthm_fw_section(struct mthm_softc *sc, const char *what, u_int idx,
    const struct mthm_fwimg *img, const struct mthm_fw_sec *s)
{
	struct {
		uint32_t	addr;
		uint32_t	len;
		uint32_t	mode;
	} req = {
		.addr = htole32(s->addr),
		.len = htole32(s->len),
		.mode = htole32(s->mode),
	};
	u_int cmd, status;
	int error;

	cmd = s->addr == MTHM_PATCH_ADDRESS || s->addr == MTHM_PATCH_ADDRESS2 ?
	    MTHM_MCU_CMD_PATCH_START_REQ : MTHM_MCU_CMD_TARGET_ADDRESS_LEN_REQ;
	MTHM_DPRINTF(sc, MTHM_DBG_FW, "%s %u: cmd %u addr=%#x, len=%#x, "
	    "mode=%#x, offs %#x, %u chunks\n", what, idx, cmd, s->addr, s->len,
	    s->mode, s->offs, howmany(s->len, MTHM_FW_SCATTER_MAX));
	error = mthm_mcu_send(sc, MTHM_CMD(cmd), &req, sizeof(req), true);
	if (error != 0)
		return (error);
	if ((status = mthm_mcu_status(sc)) != 0)
		mthm_bus_log(sc, "%s %u: cmd %u status %u\n", what, idx, cmd,
		    status);
	return (mthm_mcu_scatter(sc, img->data + s->offs, s->len));
}

static int
mthm_fw_patch_load(struct mthm_softc *sc, const struct mthm_fwimg *img,
    const struct mthm_fw_plan *plan)
{
	static const uint8_t finish[4] = { 0, 0, 0, 0 };
	sbintime_t t0 = sbinuptime();
	u_int status;
	int error, rerror;

	error = mthm_mcu_patch_sem(sc, MTHM_PATCH_SEM_GET, &status);
	if (error != 0)
		return (error);
	if (status == MTHM_PATCH_IS_DL) {
		mthm_bus_log(sc, "patch already downloaded, skipped\n");
		return (0);
	}
	if (status != MTHM_PATCH_NOT_DL_SEM_SUCCESS) {
		mthm_bus_log(sc, "patch semaphore refused, status %u\n",
		    status);
		return (EAGAIN);
	}
	for (u_int i = 0; i < plan->nsec && error == 0; i++)
		error = mthm_fw_section(sc, "patch section", i, img,
		    &plan->sec[i]);
	if (error == 0)
		error = mthm_mcu_send(sc,
		    MTHM_CMD(MTHM_MCU_CMD_PATCH_FINISH_REQ), finish,
		    sizeof(finish), true);
	if (error == 0 && (status = mthm_mcu_status(sc)) != 0) {
		mthm_bus_log(sc, "patch finish status %u\n", status);
		error = EIO;
	}
	if (error == ETIMEDOUT)
		return (error);
	rerror = mthm_mcu_patch_sem(sc, MTHM_PATCH_SEM_RELEASE, &status);
	if (rerror == 0 && status != MTHM_PATCH_REL_SEM_SUCCESS) {
		mthm_bus_log(sc, "patch semaphore release status %u\n",
		    status);
		rerror = EAGAIN;
	}
	if (error == 0)
		error = rerror;
	if (error == 0)
		mthm_bus_log(sc, "patch downloaded in %u ms\n",
		    (u_int)sbttoms(sbinuptime() - t0));
	return (error);
}

static int
mthm_fw_ram_load(struct mthm_softc *sc, const struct mthm_fwimg *img,
    const struct mthm_fw_plan *plan)
{
	struct {
		uint32_t	option;
		uint32_t	addr;
	} req = {
		.option = htole32(plan->start != 0 ?
		    MTHM_FW_START_OVERRIDE : 0),
		.addr = htole32(plan->start),
	};
	sbintime_t t0 = sbinuptime();
	u_int sent = 0, status;
	int error;

	for (u_int i = 0; i < plan->nsec; i++) {
		if (plan->sec[i].skip)
			continue;
		error = mthm_fw_section(sc, "ram region", i, img,
		    &plan->sec[i]);
		if (error != 0)
			return (error);
		sent++;
	}
	MTHM_DPRINTF(sc, MTHM_DBG_FW, "fw start: option %#x addr %#x\n",
	    le32toh(req.option), plan->start);
	error = mthm_mcu_send(sc, MTHM_CMD(MTHM_MCU_CMD_FW_START_REQ),
	    &req, sizeof(req), true);
	if (error != 0)
		return (error);
	if ((status = mthm_mcu_status(sc)) != 0)
		mthm_bus_log(sc, "fw start status %u\n", status);
	mthm_bus_log(sc, "ram downloaded in %u ms (%u regions)\n",
	    (u_int)sbttoms(sbinuptime() - t0), sent);
	return (0);
}

int
mthm_fw_load(struct mthm_softc *sc)
{
	struct mthm_fwinfo info, *fi = &info;
	struct mthm_fw_plan *patch, *ram;
	struct mthm_fwimg pimg, rimg;
	sbintime_t t0;
	uint32_t misc;
	int error;

	MTHM_SX_ASSERT(sc);
	memset(fi, 0, sizeof(*fi));
	MTHM_LOCK(sc);
	sc->sc_fwinfo = info;
	MTHM_UNLOCK(sc);
	if ((error = mthm_bus_fw_get(sc, &pimg, &rimg)) != 0)
		return (error);
	t0 = sbinuptime();
	patch = malloc(2 * sizeof(*patch), M_MTHM, M_WAITOK);
	ram = patch + 1;
	if (mthm_fw_patch_parse(&pimg, patch, fi) != 0) {
		mthm_bus_log(sc, "patch image rejected (%zu bytes)\n",
		    pimg.size);
		error = EINVAL;
		goto out;
	}
	if (mthm_fw_ram_parse(&rimg, ram, fi) != 0) {
		mthm_bus_log(sc, "RAM image rejected (%zu bytes)\n",
		    rimg.size);
		error = EINVAL;
		goto out;
	}
	mthm_bus_log(sc, "firmware %s build %s, patch build %s %s hw/sw "
	    "%#x\n", fi->ram_ver, fi->ram_build, fi->patch_build,
	    fi->patch_platform, fi->patch_hw_sw_ver);

	misc = mthm_rr(sc, MTHM_CONN_ON_MISC);
	if ((misc & MTHM_MISC_FW_N9_RDY) == MTHM_MISC_FW_N9_RDY)
		mthm_bus_log(sc, "firmware already running, CONN_ON_MISC "
		    "%#x; downloading anyway\n", misc);
	sc->sc_fw_dirty = true;
	if ((error = mthm_fw_patch_load(sc, &pimg, patch)) != 0 ||
	    (error = mthm_fw_ram_load(sc, &rimg, ram)) != 0)
		goto out;
	if (!mthm_poll(sc, MTHM_CONN_ON_MISC, MTHM_MISC_FW_N9_RDY,
	    MTHM_MISC_FW_N9_RDY, 1500, 10)) {
		mthm_bus_log(sc, "firmware did not start, CONN_ON_MISC %#x\n",
		    mthm_rr(sc, MTHM_CONN_ON_MISC));
		error = EIO;
		goto out;
	}
	mthm_bus_log(sc, "firmware ready in %u ms\n",
	    (u_int)sbttoms(sbinuptime() - t0));
	MTHM_LOCK(sc);
	sc->sc_fwinfo = info;
	MTHM_UNLOCK(sc);

out:
	free(patch, M_MTHM);
	return (error);
}
