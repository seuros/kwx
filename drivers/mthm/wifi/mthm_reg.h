/*
 * SPDX-License-Identifier: BSD-3-Clause-Clear
 *
 * Copyright (C) 2016 Felix Fietkau <nbd@nbd.name>
 * Copyright (C) 2020 MediaTek Inc.
 * Copyright (C) 2023 MediaTek Inc.
 */

#ifndef _MTHM_REG_H_
#define	_MTHM_REG_H_

#define	MTHM_BAR0_DIRECT		0x00200000

#define	MTHM_FIXED_MAP(X)						\
	X(0x830c0000, 0x000000, 0x0001000)				\
	X(0x54000000, 0x002000, 0x0001000)				\
	X(0x55000000, 0x003000, 0x0001000)				\
	X(0x56000000, 0x004000, 0x0001000)				\
	X(0x57000000, 0x005000, 0x0001000)				\
	X(0x58000000, 0x006000, 0x0001000)				\
	X(0x59000000, 0x007000, 0x0001000)				\
	X(0x820c0000, 0x008000, 0x0004000)				\
	X(0x820c8000, 0x00c000, 0x0002000)				\
	X(0x820cc000, 0x00e000, 0x0002000)				\
	X(0x74030000, 0x010000, 0x0001000)				\
	X(0x820e0000, 0x020000, 0x0000400)				\
	X(0x820e1000, 0x020400, 0x0000200)				\
	X(0x820e2000, 0x020800, 0x0000400)				\
	X(0x820e3000, 0x020c00, 0x0000400)				\
	X(0x820e4000, 0x021000, 0x0000400)				\
	X(0x820e5000, 0x021400, 0x0000800)				\
	X(0x820ce000, 0x021c00, 0x0000200)				\
	X(0x820e7000, 0x021e00, 0x0000200)				\
	X(0x820cf000, 0x022000, 0x0001000)				\
	X(0x820e9000, 0x023400, 0x0000200)				\
	X(0x820ea000, 0x024000, 0x0000200)				\
	X(0x820eb000, 0x024200, 0x0000400)				\
	X(0x820ec000, 0x024600, 0x0000200)				\
	X(0x820ed000, 0x024800, 0x0000800)				\
	X(0x820ca000, 0x026000, 0x0002000)				\
	X(0x820d0000, 0x030000, 0x0010000)				\
	X(0x40000000, 0x070000, 0x0010000)				\
	X(0x00400000, 0x080000, 0x0010000)				\
	X(0x00410000, 0x090000, 0x0010000)				\
	X(0x820f0000, 0x0a0000, 0x0000400)				\
	X(0x820f1000, 0x0a0600, 0x0000200)				\
	X(0x820f2000, 0x0a0800, 0x0000400)				\
	X(0x820f3000, 0x0a0c00, 0x0000400)				\
	X(0x820f4000, 0x0a1000, 0x0000400)				\
	X(0x820f5000, 0x0a1400, 0x0000800)				\
	X(0x820f7000, 0x0a1e00, 0x0000200)				\
	X(0x820f9000, 0x0a3400, 0x0000200)				\
	X(0x820fa000, 0x0a4000, 0x0000200)				\
	X(0x820fb000, 0x0a4200, 0x0000400)				\
	X(0x820fc000, 0x0a4600, 0x0000200)				\
	X(0x820fd000, 0x0a4800, 0x0000800)				\
	X(0x820c4000, 0x0a8000, 0x0004000)				\
	X(0x820b0000, 0x0ae000, 0x0001000)				\
	X(0x80020000, 0x0b0000, 0x0010000)				\
	X(0x81020000, 0x0c0000, 0x0010000)				\
	X(0x7c020000, 0x0d0000, 0x0010000)				\
	X(0x7c060000, 0x0e0000, 0x0010000)				\
	X(0x7c000000, 0x0f0000, 0x0010000)				\
	X(0x70020000, 0x1f0000, 0x0010000)				\
	X(0x7c500000, 0x060000, 0x0200000)

#define	MTHM_HIF_REMAP_L1		0x155024
#define	MTHM_HIF_REMAP_L1_MASK		0xffff0000
#define	MTHM_HIF_REMAP_L1_OFFSET	0x0000ffff
#define	MTHM_HIF_REMAP_BASE_L1		0x130000
#define	MTHM_HIF_REMAP_L2		0x000120
#define	MTHM_HIF_REMAP_BASE_L2		0x18500000

#define	MTHM_PCIE_MAC_INT_ENABLE	0x74030188
#define	MTHM_PCIE_MAC_PM		0x74030194
#define	MTHM_PCIE_MAC_PM_L0S_DIS	0x00000100

#define	MTHM_CONN_ON_LPCTL		0x7c060010
#define	MTHM_LPCTL_HOST_SET_OWN		0x00000001
#define	MTHM_LPCTL_HOST_CLR_OWN		0x00000002
#define	MTHM_LPCTL_OWN_SYNC		0x00000004
#define	MTHM_CONN_ON_MISC		0x7c0600f0
#define	MTHM_MISC_FW_STATE		0x00000007
#define	MTHM_MISC_FW_PWR_ON		0x00000001
#define	MTHM_MISC_FW_N9_RDY		0x00000003
#define	MTHM_HW_CHIPID			0x70010200
#define	MTHM_HW_REV			0x70010204
#define	MTHM_HW_EMI_CTL			0x18011100
#define	MTHM_EMI_CTL_SLPPROT_EN		0x00000002

#define	MTHM_WFSYS_SW_RST_B		0x7c000140
#define	MTHM_WFSYS_SW_RST_B_EN		0x00000001
#define	MTHM_WFSYS_SW_INIT_DONE		0x00000010

#define	MTHM_WFDMA0(o)			(0xd4000 + (o))
#define	MTHM_WFDMA0_RST			MTHM_WFDMA0(0x100)
#define	MTHM_WFDMA0_RST_LOGIC		0x00000010
#define	MTHM_WFDMA0_RST_DMASHDL_ALL	0x00000020
#define	MTHM_WFDMA0_GLO_CFG		MTHM_WFDMA0(0x208)
#define	MTHM_GLO_CFG_TX_DMA_EN		0x00000001
#define	MTHM_GLO_CFG_TX_DMA_BUSY	0x00000002
#define	MTHM_GLO_CFG_RX_DMA_EN		0x00000004
#define	MTHM_GLO_CFG_RX_DMA_BUSY	0x00000008
#define	MTHM_GLO_CFG_DMA_SIZE		0x00000030
#define	MTHM_GLO_CFG_TX_WB_DDONE	0x00000040
#define	MTHM_GLO_CFG_FIFO_DIS_CHECK	0x00000800
#define	MTHM_GLO_CFG_FIFO_LITTLE_ENDIAN	0x00001000
#define	MTHM_GLO_CFG_RX_WB_DDONE	0x00002000
#define	MTHM_GLO_CFG_DISP_BASE_PTR_CHAIN_EN	0x00008000
#define	MTHM_GLO_CFG_OMIT_RX_INFO_PFET2	0x00200000
#define	MTHM_GLO_CFG_OMIT_RX_INFO	0x08000000
#define	MTHM_GLO_CFG_OMIT_TX_INFO	0x10000000
#define	MTHM_GLO_CFG_CLK_GAT_DIS	0x40000000
#define	MTHM_GLO_CFG_BUSY						\
	(MTHM_GLO_CFG_TX_DMA_BUSY | MTHM_GLO_CFG_RX_DMA_BUSY)
#define	MTHM_GLO_CFG_DMA_EN						\
	(MTHM_GLO_CFG_TX_DMA_EN | MTHM_GLO_CFG_RX_DMA_EN)
#define	MTHM_GLO_CFG_DISABLE						\
	(MTHM_GLO_CFG_DMA_EN | MTHM_GLO_CFG_DISP_BASE_PTR_CHAIN_EN |	\
	MTHM_GLO_CFG_OMIT_RX_INFO_PFET2 | MTHM_GLO_CFG_OMIT_RX_INFO |	\
	MTHM_GLO_CFG_OMIT_TX_INFO)
#define	MTHM_GLO_CFG_SETUP						\
	(MTHM_GLO_CFG_DMA_SIZE | MTHM_GLO_CFG_TX_WB_DDONE |		\
	MTHM_GLO_CFG_FIFO_DIS_CHECK | MTHM_GLO_CFG_FIFO_LITTLE_ENDIAN |	\
	MTHM_GLO_CFG_RX_WB_DDONE | MTHM_GLO_CFG_DISP_BASE_PTR_CHAIN_EN | \
	MTHM_GLO_CFG_OMIT_RX_INFO_PFET2 | MTHM_GLO_CFG_OMIT_TX_INFO |	\
	MTHM_GLO_CFG_CLK_GAT_DIS)
#define	MTHM_WFDMA0_RST_DTX_PTR		MTHM_WFDMA0(0x20c)
#define	MTHM_WFDMA0_RST_DRX_PTR		MTHM_WFDMA0(0x280)
#define	MTHM_WFDMA0_INT_RX_PRI		MTHM_WFDMA0(0x298)
#define	MTHM_WFDMA0_INT_TX_PRI		MTHM_WFDMA0(0x29c)
#define	MTHM_WFDMA0_GLO_CFG_EXT0	MTHM_WFDMA0(0x2b0)
#define	MTHM_GLO_CFG_EXT0_TX_DMASHDL_EN	0x00000040
#define	MTHM_UWFDMA0_GLO_CFG_EXT1	0x7c0242b4
#define	MTHM_GLO_CFG_EXT1_BIT28		0x10000000
#define	MTHM_WFDMA0_PRI_DLY_INT_CFG0	MTHM_WFDMA0(0x2f0)
#define	MTHM_DMASHDL_SW_CONTROL		0x7c026004
#define	MTHM_DMASHDL_BYPASS		0x10000000
#define	MTHM_WFDMA_DUMMY_CR		0x54000120
#define	MTHM_WFDMA_NEED_REINIT		0x00000002

#define	MTHM_MCU_CMD			MTHM_WFDMA0(0x1f0)
#define	MTHM_MCU_CMD_WAKE_RX_PCIE	0x00000001
#define	MTHM_MCU2HOST_SW_INT_ENA	MTHM_WFDMA0(0x1f4)
#define	MTHM_WFDMA0_HOST_INT_STA	MTHM_WFDMA0(0x200)
#define	MTHM_WFDMA0_HOST_INT_ENA	MTHM_WFDMA0(0x204)
#define	MTHM_INT_RX_MCU			0x00000001
#define	MTHM_INT_RX_DATA		0x00000004
#define	MTHM_INT_TX_DATA		0x0007fff0
#define	MTHM_INT_TX_MCU			0x02000000
#define	MTHM_INT_TX_FWDL		0x04000000
#define	MTHM_INT_TX_RING17		0x08000000
#define	MTHM_INT_MCU_CMD		0x20000000
#define	MTHM_INT_TX_MCU_GROUP						\
	(MTHM_INT_TX_MCU | MTHM_INT_TX_FWDL | MTHM_INT_TX_RING17)
#define	MTHM_INT_RX_ALL			(MTHM_INT_RX_MCU | MTHM_INT_RX_DATA)
#define	MTHM_INT_ALL							\
	(MTHM_INT_RX_ALL | MTHM_INT_TX_DATA | MTHM_INT_TX_MCU_GROUP |	\
	MTHM_INT_MCU_CMD)

#define	MTHM_TX_RING_EXT_CTRL(n)	MTHM_WFDMA0(0x600 + 4 * (n))
#define	MTHM_RX_RING_EXT_CTRL(n)	MTHM_WFDMA0(0x680 + 4 * (n))
#define	MTHM_PREFETCH(base, depth)	((uint32_t)(base) << 16 | (depth))

#define	MTHM_TX_RING_BASE		MTHM_WFDMA0(0x300)
#define	MTHM_RX_RING_BASE		MTHM_WFDMA0(0x500)
#define	MTHM_RING_REGS(base, n)		((base) + 0x10 * (n))
#define	MTHM_RING_DESC_BASE		0x0
#define	MTHM_RING_SIZE			0x4
#define	MTHM_RING_CPU_IDX		0x8
#define	MTHM_RING_DMA_IDX		0xc
#define	MTHM_TXQ_DATA_HW		0
#define	MTHM_TXQ_MCU_HW			15
#define	MTHM_TXQ_FWDL_HW		16
#define	MTHM_RXQ_MCU_HW			0
#define	MTHM_RXQ_DATA_HW		2

struct mthm_desc {
	uint32_t	buf0;
	uint32_t	ctrl;
	uint32_t	buf1;
	uint32_t	info;
} __packed __aligned(4);

#define	MTHM_DMA_CTL_SD_LEN0		0x3fff0000
#define	MTHM_DMA_CTL_SD_LEN0_SHIFT	16
#define	MTHM_DMA_CTL_SD_LEN_MAX		0x3fff
#define	MTHM_DMA_CTL_LAST_SEC0		0x40000000
#define	MTHM_DMA_CTL_DMA_DONE		0x80000000

#define	MTHM_TXD_SIZE			32
#define	MTHM_TXD0_TX_BYTES		0x0000ffff
#define	MTHM_TXD0_PKT_FMT_CMD		0x01000000
#define	MTHM_TXD0_Q_IDX_MCU_RX_Q0	0x40000000
#define	MTHM_TXD1_HDR_FORMAT_CMD	0x00004000

struct mthm_mcu_txd {
	uint32_t	txd[8];
	uint16_t	len;
	uint16_t	pq_id;
	uint8_t		cid;
	uint8_t		pkt_type;
	uint8_t		set_query;
	uint8_t		seq;
	uint8_t		uc_d2b0_rev;
	uint8_t		ext_cid;
	uint8_t		s2d_index;
	uint8_t		ext_cid_ack;
	uint32_t	rsv[5];
} __packed __aligned(4);

#define	MTHM_MCU_PQ_ID			0x8000
#define	MTHM_MCU_PKT_ID			0xa0
#define	MTHM_MCU_Q_NA			3
#define	MTHM_MCU_S2D_H2N		0

struct mthm_mcu_uni_txd {
	uint32_t	txd[8];
	uint16_t	len;
	uint16_t	cid;
	uint8_t		rsv;
	uint8_t		pkt_type;
	uint8_t		frag_n;
	uint8_t		seq;
	uint16_t	checksum;
	uint8_t		s2d_index;
	uint8_t		option;
	uint8_t		rsv1[4];
} __packed __aligned(4);

#define	MTHM_MCU_UNI_OPT_ACK		0x01
#define	MTHM_MCU_UNI_OPT_UNI		0x02
#define	MTHM_MCU_UNI_OPT_SET		0x04

#define	MTHM_MCU_CMD_FIELD_ID		0x000000ff
#define	MTHM_MCU_CMD_FIELD_QUERY	0x00010000
#define	MTHM_MCU_CMD_FIELD_UNI		0x00020000
#define	MTHM_CMD(id)		(id)
#define	MTHM_UNI_CMD(id)		(MTHM_MCU_CMD_FIELD_UNI | (id))

#define	MTHM_MCU_CMD_TARGET_ADDRESS_LEN_REQ	0x01
#define	MTHM_MCU_CMD_FW_START_REQ	0x02
#define	MTHM_MCU_CMD_NIC_POWER_CTRL	0x04
#define	MTHM_MCU_CMD_PATCH_START_REQ	0x05
#define	MTHM_MCU_CMD_PATCH_FINISH_REQ	0x07
#define	MTHM_MCU_CMD_PATCH_SEM_CONTROL	0x10
#define	MTHM_MCU_UNI_CMD_CHIP_CONFIG	0x0e
#define	MTHM_MCU_UNI_CMD_EFUSE_CTRL	0x2d

#define	MTHM_FW_SCATTER_MAX		4096
#define	MTHM_FW_START_OVERRIDE		0x00000001
#define	MTHM_DL_MODE_ENCRYPT		0x00000001
#define	MTHM_DL_MODE_KEY_IDX		0x00000006
#define	MTHM_DL_MODE_KEY_IDX_SHIFT	1
#define	MTHM_DL_MODE_RESET_SEC_IV	0x00000008
#define	MTHM_DL_CONFIG_ENCRY_MODE_SEL	0x00000040
#define	MTHM_DL_MODE_NEED_RSP		0x80000000
#define	MTHM_PATCH_ADDRESS		0x00900000
#define	MTHM_PATCH_ADDRESS2		0xe0002800

struct mthm_patch_hdr {
	char		build_date[16];
	char		platform[4];
	uint32_t	hw_sw_ver;
	uint32_t	patch_ver;
	uint16_t	checksum;
	uint16_t	rsv;
	struct {
		uint32_t	patch_ver;
		uint32_t	subsys;
		uint32_t	feature;
		uint32_t	n_region;
		uint32_t	crc;
		uint32_t	rsv[11];
	} desc;
} __packed;

struct mthm_patch_sec {
	uint32_t	type;
	uint32_t	offs;
	uint32_t	size;
	uint32_t	addr;
	uint32_t	len;
	uint32_t	sec_key_idx;
	uint32_t	align_len;
	uint32_t	rsv[9];
} __packed;

#define	MTHM_PATCH_SEC_TYPE_MASK	0x0000ffff
#define	MTHM_PATCH_SEC_TYPE_INFO	0x2
#define	MTHM_PATCH_SEC_NOT_SUPPORT	0xffffffff
#define	MTHM_PATCH_SEC_ENC_TYPE(i)	((i) >> 24)
#define	MTHM_PATCH_SEC_ENC_PLAIN	0
#define	MTHM_PATCH_SEC_ENC_AES		1
#define	MTHM_PATCH_SEC_ENC_SCRAMBLE	2
#define	MTHM_PATCH_SEC_ENC_AES_KEY	0x000000ff

struct mthm_fw_region {
	uint32_t	decomp_crc;
	uint32_t	decomp_len;
	uint32_t	decomp_blk_sz;
	uint8_t		rsv[4];
	uint32_t	addr;
	uint32_t	len;
	uint8_t		feature_set;
	uint8_t		type;
	uint8_t		rsv1[14];
} __packed;

struct mthm_fw_trailer {
	uint8_t		chip_id;
	uint8_t		eco_code;
	uint8_t		n_region;
	uint8_t		format_ver;
	uint8_t		format_flag;
	uint8_t		rsv[2];
	char		fw_ver[10];
	char		build_date[15];
	uint32_t	crc;
} __packed;

#define	MTHM_FW_FEATURE_ENCRYPT		0x01
#define	MTHM_FW_FEATURE_KEY_IDX		0x06
#define	MTHM_FW_FEATURE_KEY_IDX_SHIFT	1
#define	MTHM_FW_FEATURE_ENCRY_MODE	0x10
#define	MTHM_FW_FEATURE_OVERRIDE_ADDR	0x20
#define	MTHM_FW_FEATURE_NON_DL		0x40

#define	MTHM_UNI_CHIP_CONFIG_CHIP_CFG	2
#define	MTHM_UNI_CHIP_CONFIG_NIC_CAPA	3
#define	MTHM_UNI_EFUSE_BUFFER_MODE	2
#define	MTHM_EE_MODE_EFUSE		0
#define	MTHM_EE_FORMAT_WHOLE		1
#define	MTHM_CHIP_CFG_DATA_SIZE		320

#define	MTHM_NIC_CAP_HW_VER		0x05
#define	MTHM_NIC_CAP_SW_VER		0x06
#define	MTHM_NIC_CAP_MAC_ADDR		0x07
#define	MTHM_NIC_CAP_PHY		0x08
#define	MTHM_NIC_CAP_6G			0x18
#define	MTHM_NIC_CAP_CHIP_CAP		0x20

struct mthm_phy_cap {
	uint8_t		ht;
	uint8_t		vht;
	uint8_t		has_5g;
	uint8_t		max_bw;
	uint8_t		nss;
	uint8_t		dbdc;
	uint8_t		tx_ldpc;
	uint8_t		rx_ldpc;
	uint8_t		tx_stbc;
	uint8_t		rx_stbc;
	uint8_t		hw_path;
	uint8_t		he;
	uint8_t		eht;
} __packed;

#define	MTHM_PHY_PATH_2G		0x01
#define	MTHM_PHY_PATH_5G		0x02

#define	MTHM_PATCH_SEM_RELEASE		0
#define	MTHM_PATCH_SEM_GET		1
#define	MTHM_PATCH_IS_DL		1
#define	MTHM_PATCH_NOT_DL_SEM_SUCCESS	2
#define	MTHM_PATCH_REL_SEM_SUCCESS	3

#define	MTHM_RXD0_PKT_TYPE(w)		((w) >> 27)
#define	MTHM_RXD0_PKT_FLAG(w)		(((w) >> 16) & 0xf)
#define	MTHM_RXD0_LENGTH(w)		((w) & 0xffff)
#define	MTHM_PKT_FLAG_RX_FRAME		1

struct mthm_mcu_rxd {
	uint32_t	rxd[8];
	uint16_t	len;
	uint16_t	pkt_type_id;
	uint8_t		eid;
	uint8_t		seq;
	uint8_t		option;
	uint8_t		rsv;
	uint8_t		ext_eid;
	uint8_t		rsv1[2];
	uint8_t		s2d_index;
} __packed __aligned(4);

#define	MTHM_MCU_OPT_UNSOLICITED	0x04
#define	MTHM_MCU_EVT_BODY_OFF		44
#define	MTHM_MCU_EVT_STATUS_OFF		40

struct mthm_tlv {
	uint16_t	tag;
	uint16_t	len;
} __packed;

#define	MTHM_MCU_UNI_CMD_DEV_INFO_UPDATE	0x01
#define	MTHM_MCU_UNI_CMD_BSS_INFO_UPDATE	0x02
#define	MTHM_MCU_UNI_CMD_STA_REC_UPDATE	0x03
#define	MTHM_MCU_UNI_CMD_EDCA_UPDATE	0x04
#define	MTHM_MCU_UNI_CMD_BAND_CONFIG	0x08
#define	MTHM_MCU_UNI_CMD_SET_DOMAIN_INFO	0x15
#define	MTHM_MCU_UNI_CMD_SCAN_REQ	0x16
#define	MTHM_MCU_UNI_CMD_ROC		0x27

#define	MTHM_MCU_UNI_EVENT_FW_LOG	0x04
#define	MTHM_MCU_UNI_EVENT_COREDUMP	0x0a
#define	MTHM_MCU_UNI_EVENT_BSS_BEACON_LOSS	0x0c
#define	MTHM_MCU_UNI_EVENT_SCAN_DONE	0x0e
#define	MTHM_MCU_UNI_EVENT_ROC		0x27
#define	MTHM_MCU_UNI_EVENT_TX_DONE	0x2d
#define	MTHM_MCU_EVT_TLV_OFF		48

struct mthm_uni_event {
	uint8_t		cid;
	uint8_t		pad[3];
	uint32_t	status;
} __packed;

#define	MTHM_MCU_STATUS_WLAN_FAILURE	0xc0000001

#define	MTHM_WTBL_SIZE			20
#define	MTHM_WTBL_RESERVED		(MTHM_WTBL_SIZE - 1)
#define	MTHM_WCID_PEER_FIRST		1
#define	MTHM_BAND_IDX_AUTO		0xff
#define	MTHM_BASIC_RATES_TBL		14
#define	MTHM_BASIC_RATES_TBL_OFDM	18

#define	MTHM_MDP_DCR0			0x820cc800
#define	MTHM_MDP_DCR0_DAMSDU_EN		0x00008000
#define	MTHM_MDP_DCR1			0x820cc804
#define	MTHM_MDP_DCR1_MAX_RX_LEN	0x0000fff8
#define	MTHM_MAX_RX_LEN_SHIFT		3
#define	MTHM_MAX_RX_LEN			1536
#define	MTHM_WTBL_UPDATE		0x820d4380
#define	MTHM_WTBL_UPDATE_WLAN_IDX	0x00000fff
#define	MTHM_WTBL_UPDATE_ADM_COUNT_CLEAR 0x00004000
#define	MTHM_WTBL_UPDATE_BUSY		0x80000000
#define	MTHM_WTBL_ITCR			0x820d43b0
#define	MTHM_WTBL_ITCR_WR		0x00010000
#define	MTHM_WTBL_ITCR_EXEC		0x80000000
#define	MTHM_WTBL_ITDR0			0x820d43b8
#define	MTHM_WTBL_ITDR1			0x820d43bc
#define	MTHM_WTBL_SPE_IDX_SEL		0x00000040
#define	MTHM_BAND_REG(b, r)		((b) != 0 ? (r) + 0x10000 : (r))
#define	MTHM_TMAC_CTCR0(b)		MTHM_BAND_REG(b, 0x820e40f4)
#define	MTHM_TMAC_CTCR0_INS_DDLMT_REFTIME 0x0000003f
#define	MTHM_TMAC_CTCR0_INS_DDLMT_EN	0x00020000
#define	MTHM_TMAC_CTCR0_INS_DDLMT_VHT_SMPDU_EN 0x00040000
#define	MTHM_RMAC_MIB_AIRTIME0(b)	MTHM_BAND_REG(b, 0x820e5380)
#define	MTHM_RMAC_MIB_TIME0(b)		MTHM_BAND_REG(b, 0x820e53c4)
#define	MTHM_RMAC_MIB_RXTIME_EN		0x40000000
#define	MTHM_MIB_SCR1(b)		MTHM_BAND_REG(b, 0x820ed004)
#define	MTHM_MIB_TXDUR_EN		0x00000100
#define	MTHM_MIB_RXDUR_EN		0x00000200
#define	MTHM_DMA_DCR0(b)		MTHM_BAND_REG(b, 0x820e7000)
#define	MTHM_DMA_DCR0_MAX_RX_LEN	0x0000fff8
#define	MTHM_DMA_DCR0_RXD_G5_EN		0x00800000
#define	MTHM_WTBLOFF_RSCR(b)		MTHM_BAND_REG(b, 0x820e9008)
#define	MTHM_WTBLOFF_RSCR_RCPI_PARAM	0x03000000
#define	MTHM_WTBLOFF_RSCR_RCPI_MODE	0xc0000000
#define	MTHM_TX_RATE_MODE_OFDM		0x40

#define	MTHM_UNI_BAND_CONFIG_RTS_THRESHOLD	0x08
#define	MTHM_UNI_BAND_CONFIG_RX_FILTER	0x0c
#define	MTHM_RTS_LEN_THRESH		0x92b
#define	MTHM_RTS_PKT_THRESH		2
#define	MTHM_FIF_ENABLE			0x80000000
#define	MTHM_RXFILTER_MODE_BITMAP	1
#define	MTHM_RXFILTER_BIT_SET		1
#define	MTHM_RXFILTER_BIT_CLR		2
#define	MTHM_RFCR_DROP_OTHER_BEACON	0x00000800

struct mthm_rts_req {
	uint8_t		band_idx;
	uint8_t		rsv[3];
	struct mthm_tlv	tlv;
	uint32_t	len_thresh;
	uint32_t	pkt_thresh;
} __packed;

struct mthm_rxfilter_req {
	uint8_t		band_idx;
	uint8_t		rsv1[3];
	struct mthm_tlv	tlv;
	uint8_t		mode;
	uint8_t		rsv2[3];
	uint32_t	fif;
	uint32_t	bit_map;
	uint8_t		bit_op;
	uint8_t		pad[51];
} __packed;

#define	MTHM_UNI_DOMAIN_CHAN_LIST	2
#define	MTHM_DOMAIN_BW_5G		3
#define	MTHM_DOMAIN_BW_6G		3
#define	MTHM_CHAN_FLAG_NO_IR		0x00000002
#define	MTHM_CHAN_FLAG_RADAR		0x00000008

struct mthm_domain_req {
	uint8_t		alpha2[4];
	uint8_t		bw_2g;
	uint8_t		bw_5g;
	uint8_t		bw_6g;
	uint8_t		pad;
	struct mthm_tlv	tlv;
	uint8_t		n_2ch;
	uint8_t		n_5ch;
	uint8_t		n_6ch;
	uint8_t		pad2;
} __packed;

struct mthm_domain_chan {
	uint16_t	hw_value;
	uint16_t	pad;
	uint32_t	flags;
} __packed;

#define	MTHM_UNI_DEV_INFO_ACTIVE	0
#define	MTHM_UNI_BSS_INFO_BASIC		0
#define	MTHM_CONN_INFRA_STA		0x00010001
#define	MTHM_CONN_INFRA_AP		0x00010002
#define	MTHM_CONN_STATE_CONNECTED	0
#define	MTHM_CONN_STATE_DISCONNECTED	1

struct mthm_dev_info_req {
	uint8_t		omac_idx;
	uint8_t		band_idx;
	uint16_t	pad;
	struct mthm_tlv	tlv;
	uint8_t		active;
	uint8_t		link_idx;
	uint8_t		omac_addr[6];
} __packed;

struct mthm_bss_info_req {
	uint8_t		bss_idx;
	uint8_t		pad[3];
	struct mthm_tlv	tlv;
	uint8_t		active;
	uint8_t		omac_idx;
	uint8_t		hw_bss_idx;
	uint8_t		band_idx;
	uint32_t	conn_type;
	uint8_t		conn_state;
	uint8_t		wmm_idx;
	uint8_t		bssid[6];
	uint16_t	bmc_tx_wlan_idx;
	uint16_t	bcn_interval;
	uint8_t		dtim_period;
	uint8_t		phymode;
	uint16_t	sta_idx;
	uint16_t	nonht_basic_phy;
	uint8_t		phymode_ext;
	uint8_t		link_idx;
} __packed;

#define	MTHM_UNI_EDCA_AC_PARAM		0
#define	MTHM_EDCA_SET_ALL		0x0f
#define	MTHM_EDCA_NQUEUES		4

struct mthm_edca_tlv {
	struct mthm_tlv	tlv;
	uint8_t		queue;
	uint8_t		set;
	uint8_t		cw_min;
	uint8_t		cw_max;
	uint16_t	txop;
	uint8_t		aifs;
	uint8_t		rsv;
} __packed;

#define	MTHM_UNI_SCAN_REQ		1
#define	MTHM_UNI_SCAN_CANCEL		2
#define	MTHM_UNI_SCAN_SSID		10
#define	MTHM_UNI_SCAN_BSSID		11
#define	MTHM_UNI_SCAN_CHANNEL		12
#define	MTHM_UNI_SCAN_IE		13
#define	MTHM_UNI_SCAN_MISC		14
#define	MTHM_UNI_SCAN_DONE_BASIC	0
#define	MTHM_UNI_SCAN_DONE_CHNLINFO	2
#define	MTHM_SCAN_SEQ_MASK		0x7f
#define	MTHM_SCAN_SEQ_BAND_AUTO		0x80
#define	MTHM_SCAN_TYPE_ACTIVE		1
#define	MTHM_SCAN_PROBE_REQ_NUM		2
#define	MTHM_SCAN_FUNC_SPLIT_SCAN	0x20
#define	MTHM_SCAN_SSID_WILDCARD		0x01
#define	MTHM_SCAN_SSID_LISTED		0x04
#define	MTHM_SCAN_CHAN_LISTED		4
#define	MTHM_SCAN_MAX_SSIDS		10
#define	MTHM_SCAN_MAX_CHANS		64

struct mthm_scan_hdr {
	uint8_t		seq_num;
	uint8_t		bss_idx;
	uint8_t		pad[2];
} __packed;

struct mthm_scan_req_tlv {
	struct mthm_tlv	tlv;
	uint8_t		scan_type;
	uint8_t		probe_req_num;
	uint8_t		scan_func;
	uint8_t		src_mask;
	uint16_t	channel_min_dwell_time;
	uint16_t	channel_dwell_time;
	uint16_t	timeout_value;
	uint16_t	probe_delay_time;
	uint32_t	func_mask_ext;
} __packed;

struct mthm_scan_ssid_tlv {
	struct mthm_tlv	tlv;
	uint8_t		ssid_type;
	uint8_t		ssids_num;
	uint8_t		is_short_ssid;
	uint8_t		pad;
	struct {
		uint32_t	ssid_len;
		uint8_t		ssid[32];
	} __packed ssids[MTHM_SCAN_MAX_SSIDS];
} __packed;

struct mthm_scan_bssid_tlv {
	struct mthm_tlv	tlv;
	uint8_t		bssid[6];
	uint8_t		match_ch;
	uint8_t		match_ssid_ind;
	uint8_t		rcpi;
	uint8_t		match_short_ssid_ind;
	uint8_t		pad[2];
} __packed;

struct mthm_scan_chan_tlv {
	struct mthm_tlv	tlv;
	uint8_t		channel_type;
	uint8_t		channels_num;
	uint8_t		pad[2];
	struct {
		uint8_t		band;
		uint8_t		channel_num;
	} __packed channels[MTHM_SCAN_MAX_CHANS];
} __packed;

struct mthm_scan_misc_tlv {
	struct mthm_tlv	tlv;
	uint8_t		random_mac[6];
	uint8_t		rsv[2];
} __packed;

struct mthm_scan_ie_tlv {
	struct mthm_tlv	tlv;
	uint16_t	ies_len;
	uint8_t		band;
	uint8_t		pad;
} __packed;

struct mthm_scan_cancel_req {
	struct mthm_scan_hdr	hdr;
	struct mthm_tlv		tlv;
	uint8_t			is_ext_channel;
	uint8_t			rsv[3];
} __packed;

#define	MTHM_UNI_ROC_ACQUIRE		0
#define	MTHM_UNI_ROC_ABORT		1
#define	MTHM_UNI_EVENT_ROC_GRANT	0
#define	MTHM_ROC_REQ_JOIN		0
#define	MTHM_ROC_JOIN_MS		1000

struct mthm_roc_acquire_req {
	uint8_t		rsv[4];
	struct mthm_tlv	tlv;
	uint8_t		bss_idx;
	uint8_t		tokenid;
	uint8_t		control_channel;
	uint8_t		sco;
	uint8_t		band;
	uint8_t		bw;
	uint8_t		center_chan;
	uint8_t		center_chan2;
	uint8_t		bw_from_ap;
	uint8_t		center_chan_from_ap;
	uint8_t		center_chan2_from_ap;
	uint8_t		reqtype;
	uint32_t	maxinterval;
	uint8_t		dbdcband;
	uint8_t		rsv2[3];
} __packed;

struct mthm_roc_abort_req {
	uint8_t		rsv[4];
	struct mthm_tlv	tlv;
	uint8_t		bss_idx;
	uint8_t		tokenid;
	uint8_t		dbdcband;
	uint8_t		rsv2[5];
} __packed;

struct mthm_roc_grant_tlv {
	struct mthm_tlv	tlv;
	uint8_t		bss_idx;
	uint8_t		tokenid;
	uint8_t		status;
	uint8_t		primarychannel;
	uint8_t		rfsco;
	uint8_t		rfband;
	uint8_t		channelwidth;
	uint8_t		centerfreqseg1;
	uint8_t		centerfreqseg2;
	uint8_t		reqtype;
	uint8_t		dbdcband;
	uint8_t		rsv;
	uint32_t	max_interval;
} __packed;

#define	MTHM_UNI_BSS_INFO_RLM		2
#define	MTHM_UNI_BSS_INFO_11V_MBSSID	6
#define	MTHM_UNI_BSS_INFO_RATE		11
#define	MTHM_UNI_BSS_INFO_QBSS		15
#define	MTHM_UNI_BSS_INFO_SEC		16
#define	MTHM_UNI_BSS_INFO_BCNFT		22
#define	MTHM_UNI_BSS_INFO_IFS_TIME	23
#define	MTHM_UNI_BSS_INFO_MLD		26
#define	MTHM_UNI_BSS_INFO_PM_DISABLE	27

#define	MTHM_PHY_MODE_A			0x01
#define	MTHM_PHY_MODE_B			0x02
#define	MTHM_PHY_MODE_G			0x04
#define	MTHM_PHY_MODE_GN		0x08
#define	MTHM_PHY_MODE_AN		0x10
#define	MTHM_PHY_TYPE_ERP_INDEX		1
#define	MTHM_PHY_TYPE_OFDM_INDEX	3
#define	MTHM_BSS_RATE_HR_DSSS_ERP	0x000f
#define	MTHM_BSS_RATE_OFDM		0x0540
#define	MTHM_BSS_SEC_MODE_OPEN		0
#define	MTHM_BSS_SEC_MODE_WPA2_PSK	7
#define	MTHM_BSS_SEC_STATUS_OPEN	1
#define	MTHM_BSS_SEC_STATUS_CCMP	6
#define	MTHM_BSS_MLD_NONE		0xff
#define	MTHM_BSS_MLD_OWN_BASE		32

struct mthm_bss_hdr {
	uint8_t		bss_idx;
	uint8_t		pad[3];
} __packed;

struct mthm_bss_basic_tlv {
	struct mthm_tlv	tlv;
	uint8_t		active;
	uint8_t		omac_idx;
	uint8_t		hw_bss_idx;
	uint8_t		band_idx;
	uint32_t	conn_type;
	uint8_t		conn_state;
	uint8_t		wmm_idx;
	uint8_t		bssid[6];
	uint16_t	bmc_tx_wlan_idx;
	uint16_t	bcn_interval;
	uint8_t		dtim_period;
	uint8_t		phymode;
	uint16_t	sta_idx;
	uint16_t	nonht_basic_phy;
	uint8_t		phymode_ext;
	uint8_t		link_idx;
} __packed;

struct mthm_bss_sec_tlv {
	struct mthm_tlv	tlv;
	uint8_t		mode;
	uint8_t		status;
	uint8_t		cipher;
	uint8_t		rsv;
} __packed;

struct mthm_bss_rate_tlv {
	struct mthm_tlv	tlv;
	uint8_t		rsv1[2];
	uint16_t	basic_rate;
	uint16_t	bc_trans;
	uint16_t	mc_trans;
	uint8_t		short_preamble;
	uint8_t		bc_fixed_rate;
	uint8_t		mc_fixed_rate;
	uint8_t		rsv2;
} __packed;

struct mthm_bss_qos_tlv {
	struct mthm_tlv	tlv;
	uint8_t		qos;
	uint8_t		pad[3];
} __packed;

struct mthm_bss_mld_tlv {
	struct mthm_tlv	tlv;
	uint8_t		group_mld_id;
	uint8_t		own_mld_id;
	uint8_t		mac_addr[6];
	uint8_t		remap_idx;
	uint8_t		link_id;
	uint8_t		eml_enable;
	uint8_t		max_link_num;
	uint8_t		hybrid_mode;
	uint8_t		rsv[3];
} __packed;

struct mthm_bss_ifs_tlv {
	struct mthm_tlv	tlv;
	uint8_t		slot_valid;
	uint8_t		sifs_valid;
	uint8_t		rifs_valid;
	uint8_t		eifs_valid;
	uint16_t	slot_time;
	uint16_t	sifs_time;
	uint16_t	rifs_time;
	uint16_t	eifs_time;
	uint8_t		eifs_cck_valid;
	uint8_t		rsv;
	uint16_t	eifs_cck_time;
} __packed;

struct mthm_bss_rlm_tlv {
	struct mthm_tlv	tlv;
	uint8_t		control_channel;
	uint8_t		center_chan;
	uint8_t		center_chan2;
	uint8_t		bw;
	uint8_t		tx_streams;
	uint8_t		rx_streams;
	uint8_t		ht_op_info;
	uint8_t		sco;
	uint8_t		band;
	uint8_t		pad[3];
} __packed;

struct mthm_bss_mbssid_tlv {
	struct mthm_tlv	tlv;
	uint8_t		max_indicator;
	uint8_t		mbss_idx;
	uint8_t		tx_bss_omac_idx;
	uint8_t		rsv;
} __packed;

struct mthm_bss_bcnft_tlv {
	struct mthm_tlv	tlv;
	uint16_t	bcn_interval;
	uint8_t		dtim_period;
	uint8_t		bmc_delivered_ac;
	uint8_t		bmc_triggered_ac;
	uint8_t		pad[3];
} __packed;

#define	MTHM_STA_REC_BASIC		0x00
#define	MTHM_STA_REC_RA			0x01
#define	MTHM_STA_REC_STATE		0x07
#define	MTHM_STA_REC_HT			0x09
#define	MTHM_STA_REC_PHY		0x15
#define	MTHM_STA_REC_MLD		0x20
#define	MTHM_STA_REC_MLD_OFF		0x23
#define	MTHM_STA_REC_REMOVE		0x25
#define	MTHM_STA_REC_KEY_V3		0x27
#define	MTHM_STA_REC_HDR_TRANS		0x2b

#define	MTHM_STA_MUAR_SELF		0x0e
#define	MTHM_STA_CONN_STATE_PORT_SECURE	2
#define	MTHM_STA_EXTRA_INFO_VER		0x0001
#define	MTHM_STA_EXTRA_INFO_NEW		0x0002
#define	MTHM_STA_STATE_NONE		0
#define	MTHM_STA_STATE_ASSOC		2
#define	MTHM_PHY_TYPE_BIT_HR_DSSS	0x01
#define	MTHM_PHY_TYPE_BIT_ERP		0x02
#define	MTHM_PHY_TYPE_BIT_OFDM		0x08
#define	MTHM_PHY_TYPE_BIT_HT		0x10
#define	MTHM_RA_LEGACY_CCK		0x000f
#define	MTHM_RA_LEGACY_OFDM_SHIFT	6
#define	MTHM_HT_MCS_MASK_NUM		10

struct mthm_sta_hdr {
	uint8_t		bss_idx;
	uint8_t		wlan_idx_lo;
	uint16_t	tlv_num;
	uint8_t		is_tlv_append;
	uint8_t		muar_idx;
	uint8_t		wlan_idx_hi;
	uint8_t		rsv;
} __packed;

struct mthm_sta_basic_tlv {
	struct mthm_tlv	tlv;
	uint32_t	conn_type;
	uint8_t		conn_state;
	uint8_t		qos;
	uint16_t	aid;
	uint8_t		peer_addr[6];
	uint16_t	extra_info;
} __packed;

struct mthm_sta_phy_tlv {
	struct mthm_tlv	tlv;
	uint16_t	basic_rate;
	uint8_t		phy_type;
	uint8_t		ampdu;
	uint8_t		rts_policy;
	uint8_t		rcpi;
	uint8_t		max_ampdu_len;
	uint8_t		rsv;
} __packed;

struct mthm_sta_ht_tlv {
	struct mthm_tlv	tlv;
	uint16_t	ht_cap;
	uint16_t	rsv;
} __packed;

struct mthm_sta_ra_tlv {
	struct mthm_tlv	tlv;
	uint16_t	legacy;
	uint8_t		rx_mcs_bitmask[MTHM_HT_MCS_MASK_NUM];
} __packed;

struct mthm_sta_state_tlv {
	struct mthm_tlv	tlv;
	uint8_t		state;
	uint8_t		rsv[3];
	uint32_t	flags;
	uint8_t		vht_opmode;
	uint8_t		action;
	uint8_t		rsv2[2];
} __packed;

struct mthm_sta_mld_tlv {
	struct mthm_tlv	tlv;
	uint8_t		mac_addr[6];
	uint16_t	primary_id;
	uint16_t	secondary_id;
	uint16_t	wlan_id;
	uint8_t		link_num;
	uint8_t		rsv[3];
	struct {
		uint16_t	wlan_id;
		uint8_t		bss_idx;
		uint8_t		rsv;
	} __packed link[2];
} __packed;

struct mthm_sta_hdr_trans_tlv {
	struct mthm_tlv	tlv;
	uint8_t		from_ds;
	uint8_t		to_ds;
	uint8_t		dis_rx_hdr_tran;
	uint8_t		rsv;
} __packed;

struct mthm_sta_remove_tlv {
	struct mthm_tlv	tlv;
	uint8_t		action;
	uint8_t		pad[3];
} __packed;

#define	MTHM_CIPHER_NONE		0
#define	MTHM_CIPHER_AES_CCMP		4
#define	MTHM_KEY_MAX_LEN		32

struct mthm_sta_key_tlv {
	struct mthm_tlv	tlv;
	uint8_t		add;
	uint8_t		tx_key;
	uint8_t		key_type;
	uint8_t		is_authenticator;
	uint8_t		peer_addr[6];
	uint8_t		bss_idx;
	uint8_t		cipher_id;
	uint8_t		key_id;
	uint8_t		key_len;
	uint8_t		wlan_idx;
	uint8_t		mgmt_prot;
	uint8_t		key[MTHM_KEY_MAX_LEN];
	uint8_t		key_rsc[16];
} __packed;

struct mthm_bcn_loss_event {
	uint8_t		bss_idx;
	uint8_t		pad[3];
	struct mthm_tlv	tlv;
	uint8_t		reason;
	uint8_t		nr_btolink;
	uint8_t		pad2[2];
} __packed;

#define	MTHM_TXP_SIZE			32
#define	MTHM_TXP_MSDU_ID_VALID		0x8000
#define	MTHM_TXP_LEN_MASK		0x0fff
#define	MTHM_TXP_LEN_LAST		0x8000

struct mthm_txp {
	uint16_t	msdu_id[4];
	struct {
		uint32_t	buf0;
		uint16_t	len0;
		uint16_t	len1;
		uint32_t	buf1;
	} __packed ptr[2];
} __packed __aligned(4);

#define	MTHM_TXD0_PKT_FMT_CT		0x00000000
#define	MTHM_TXD0_Q_IDX_SHIFT		25
#define	MTHM_TXD1_WLAN_IDX		0x00000fff
#define	MTHM_TXD1_TGID_SHIFT		12
#define	MTHM_TXD1_TGID_MAX		3
#define	MTHM_TXD1_HDR_FORMAT_80211	0x00008000
#define	MTHM_TXD1_HDR_INFO_SHIFT	16
#define	MTHM_TXD1_HDR_INFO_MAX		0x1f
#define	MTHM_TXD1_TID_SHIFT		21
#define	MTHM_TXD1_OWN_MAC_SHIFT		25
#define	MTHM_TXD1_OWN_MAC_MAX		0x3f
#define	MTHM_TXD1_FIXED_RATE		0x80000000
#define	MTHM_TXD2_SUB_TYPE_SHIFT	0
#define	MTHM_TXD2_FRAME_TYPE_SHIFT	4
#define	MTHM_TXD3_NO_ACK		0x00000001
#define	MTHM_TXD3_PROTECT_FRAME		0x00000002
#define	MTHM_TXD3_BCM			0x00000010
#define	MTHM_TXD3_REM_TX_COUNT_SHIFT	11
#define	MTHM_TXD3_REM_TX_COUNT		15
#define	MTHM_TXD3_BA_DISABLE		0x10000000
#define	MTHM_TXD5_PID			0x000000ff
#define	MTHM_TXD5_TX_STATUS_HOST	0x00000400
#define	MTHM_TXD6_DAS			0x00000004
#define	MTHM_TXD6_DIS_MAT		0x00000008
#define	MTHM_TXD6_MSDU_CNT_SHIFT	4
#define	MTHM_TXD6_TX_RATE_SHIFT		16
#define	MTHM_TXD6_TX_RATE_MAX		0x3f

#define	MTHM_LMAC_AC_BK			0
#define	MTHM_LMAC_AC_BE			1
#define	MTHM_LMAC_AC_VI			2
#define	MTHM_LMAC_AC_VO			3
#define	MTHM_LMAC_ALTX0			0x10
#define	MTHM_WMM_SETS			4

#define	MTHM_PID_NO_ACK			0
#define	MTHM_PID_NO_STATUS		1
#define	MTHM_PID_FIRST			3
#define	MTHM_PID_LAST			127

#define	MTHM_TXFREE_HDR_SIZE		8
#define	MTHM_TXFREE0_RX_BYTE(w)		((w) & 0xffff)
#define	MTHM_TXFREE0_MSDU_CNT(w)	(((w) >> 16) & 0x3ff)
#define	MTHM_TXFREE1_VER(w)		(((w) >> 16) & 0xf)
#define	MTHM_TXFREE_VER_MIN		4
#define	MTHM_TXFREE_INFO_PAIR		0x80000000
#define	MTHM_TXFREE_INFO_HEADER		0x40000000
#define	MTHM_TXFREE_INFO_WLAN_ID(w)	(((w) >> 12) & 0xfff)
#define	MTHM_TXFREE_INFO_COUNT(w)	(((w) >> 24) & 0xf)
#define	MTHM_TXFREE_INFO_STAT(w)	(((w) >> 28) & 0x3)
#define	MTHM_TXFREE_INFO_MSDU_ID	0x7fff
#define	MTHM_TXFREE_INFO_MSDU_SHIFT	15

#define	MTHM_TXS_HDR_SIZE		16
#define	MTHM_TXS_SIZE			48
#define	MTHM_TXS_ALT_HDR_SIZE		8
#define	MTHM_TXS_ALT_SIZE		32
#define	MTHM_TXS_MIN_SIZE		16
#define	MTHM_TXS0_TX_RATE(w)		((w) & 0x3fff)
#define	MTHM_TXS0_ACK_TIMEOUT		0x00010000
#define	MTHM_TXS0_RTS_TIMEOUT		0x00020000
#define	MTHM_TXS0_QUEUE_TIMEOUT		0x00040000
#define	MTHM_TXS0_ACK_ERROR_MASK	0x00070000
#define	MTHM_TXS0_TXS_FORMAT(w)		(((w) >> 23) & 0x3)
#define	MTHM_TXS0_TID(w)		(((w) >> 26) & 0x7)
#define	MTHM_TXS2_WCID(w)		(((w) >> 16) & 0xfff)
#define	MTHM_TXS3_PID(w)		((w) >> 24)
#define	MTHM_UNI_EVENT_TX_DONE_RAW	1
#define	MTHM_TX_DONE_RAW_HDR		4

#define	MTHM_PKT_TYPE_TXS		0
#define	MTHM_PKT_TYPE_NORMAL		2
#define	MTHM_PKT_TYPE_TXRX_NOTIFY	6
#define	MTHM_PKT_TYPE_RX_EVENT		7
#define	MTHM_PKT_TYPE_NORMAL_MCU	8
#define	MTHM_PKT_NTYPES			32
#define	MTHM_RXD0_SW_TYPE(w)		(((w) >> 16) & 0x380f)
#define	MTHM_RXD0_SW_TYPE_FRAME		0x3801

#define	MTHM_RXD_SIZE			32
#define	MTHM_RXD1_WLAN_IDX		0x00000fff
#define	MTHM_RXD1_GROUP_1		0x00010000
#define	MTHM_RXD1_GROUP_2		0x00020000
#define	MTHM_RXD1_GROUP_3		0x00040000
#define	MTHM_RXD1_GROUP_4		0x00080000
#define	MTHM_RXD1_GROUP_5		0x00100000
#define	MTHM_RXD1_KEY_ID(w)		(((w) >> 21) & 0x3)
#define	MTHM_RXD1_CM			0x00800000
#define	MTHM_RXD1_CLM			0x01000000
#define	MTHM_RXD1_ICV_ERR		0x02000000
#define	MTHM_RXD1_TKIP_MIC_ERR		0x04000000
#define	MTHM_RXD2_HDR_TRANS		0x00000080
#define	MTHM_RXD2_HDR_OFFSET(w)		(((w) >> 13) & 0x7)
#define	MTHM_RXD2_SEC_MODE(w)		(((w) >> 16) & 0x1f)
#define	MTHM_RXD2_AMSDU_ERR		0x00800000
#define	MTHM_RXD2_MAX_LEN_ERROR		0x01000000
#define	MTHM_RXD2_FRAG			0x08000000
#define	MTHM_RXD3_CH_FREQ(w)		(((w) >> 8) & 0xff)
#define	MTHM_RXD3_ADDR_TYPE(w)		(((w) >> 16) & 0x3)
#define	MTHM_RXD3_ADDR_U2M		1
#define	MTHM_RXD3_FCS_ERR		0x01000000
#define	MTHM_RXD4_PAYLOAD_FORMAT(w)	((w) & 0x3)
#define	MTHM_RXD4_MSDU			0
#define	MTHM_RXD4_LAST_AMSDU		1
#define	MTHM_RXD4_MID_AMSDU		2
#define	MTHM_RXD4_FIRST_AMSDU		3

#define	MTHM_RXD_GROUP_SIZE		16
#define	MTHM_RXD_GROUP_5_SIZE		96
#define	MTHM_PRXV0_TX_RATE(w)		((w) & 0x7f)
#define	MTHM_PRXV0_NSTS(w)		(((w) >> 7) & 0xf)
#define	MTHM_PRXV2_FRAME_MODE(w)	((w) & 0x7)
#define	MTHM_PRXV2_TX_MODE(w)		(((w) >> 11) & 0xf)
#define	MTHM_PRXV3_RCPI(w, c)		(((w) >> (8 * (c))) & 0xff)
#define	MTHM_RCPI_ZERO_DBM		220

#define	MTHM_CH_FREQ_6G_BASE		181

#endif
