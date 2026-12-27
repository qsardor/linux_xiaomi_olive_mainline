// SPDX-License-Identifier: GPL-2.0-only
/*
 * camss-csiphy-snps-10-0.c
 *
 * Qualcomm SDM439 Synopsys 12nm MIPI CSIPHY v10.00 driver for qcom-camss.
 */

#include <linux/delay.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/math.h>

#include "camss-csiphy.h"
#include "camss.h"

#define SNPS_INTERPHY_OFFSET		0x800

/* Synopsys CSIPHY v10.00 register offsets */
#define SNPS_RX_SYS_7_00		0x020
#define SNPS_RX_CLK_LANE_3_00		0x0c0
#define SNPS_RX_CLK_LANE_4_00		0x0c4
#define SNPS_RX_CLK_LANE_6_00		0x0c8
#define SNPS_RX_CLK_LANE_7_00		0x0cc
#define SNPS_RX_LANE_0_7_00		0x12c
#define SNPS_RX_LANE0_DDL_2_00		0x1f8
#define SNPS_RX_LANE0_DDL_3_00		0x1fc
#define SNPS_RX_LANE_1_7_00		0x220
#define SNPS_RX_LANE_1_10_00		0x22c
#define SNPS_RX_LANE_1_11_00		0x230
#define SNPS_RX_STARTUP_OBS_2_00	0x324
#define SNPS_RX_STARTUP_OVR_1_00	0x384
#define SNPS_RX_STARTUP_OVR_2_00	0x388
#define SNPS_RX_STARTUP_OVR_3_00	0x38c
#define SNPS_RX_STARTUP_OVR_4_00	0x390
#define SNPS_RX_STARTUP_OVR_5_00	0x394
#define SNPS_RX_DUAL_PHY_0_00		0x4cc
#define SNPS_SYS_CTRL			0x560
#define SNPS_CTRL_1			0x564
#define SNPS_CTRL_2			0x568
#define SNPS_CTRL_3			0x56c
#define SNPS_ENABLE			0x570
#define SNPS_ENABLE_CLK			0x574
#define SNPS_BASEDIR			0x578
#define SNPS_FORCE_MODE			0x57c
#define SNPS_FIFO_CTRL			0x580
#define SNPS_GLBL_IRQ_CMD		0x588
#define SNPS_IRQ_MASK_LANE0		0x58c
#define SNPS_IRQ_CLEAR0			0x59c
#define SNPS_SYS_CTRL_1			0x5ac
#define SNPS_IRQ_STATUS0		0x5b4
#define SNPS_IRQ_MASK_CLK0		0x5c8
#define SNPS_IRQ_CLK_CLEAR0		0x5d0
#define SNPS_IRQ_CLK_STATUS0		0x5d8
#define SNPS_RX_CB_2_00			0x6b0

#define MASK_PHY_ENABLE_A		0x3
#define MASK_PHY_ENABLE_B		0xc
#define MASK_BASE_DIR_A			0x1
#define MASK_BASE_DIR_B			0x2
#define MASK_FORCE_MODE_A		0x3
#define MASK_FORCE_MODE_B		0xc
#define MASK_ENABLE_CLK_A		0x1
#define MASK_ENABLE_CLK_B		0x2
#define MASK_CTRL_1_A			0x5
#define MASK_CTRL_1_B			0xa
#define MASK_RESET_A			0x1
#define MASK_RESET_B			0x7
#define MASK_SHUTDOWN_A			0x3

struct snps_freq_entry {
	u32 mbps;
	u8 hs_freq;
	u16 osc_freq;
};

static const struct snps_freq_entry snps_v100_freq_table[] = {
	{ 80,   0x00, 460 }, { 90,   0x10, 460 }, { 100,  0x20, 460 },
	{ 110,  0x30, 460 }, { 120,  0x01, 460 }, { 130,  0x11, 460 },
	{ 140,  0x21, 460 }, { 150,  0x31, 460 }, { 160,  0x02, 460 },
	{ 170,  0x12, 460 }, { 180,  0x22, 460 }, { 190,  0x32, 460 },
	{ 205,  0x03, 460 }, { 220,  0x13, 460 }, { 235,  0x23, 460 },
	{ 250,  0x33, 460 }, { 275,  0x04, 460 }, { 300,  0x14, 460 },
	{ 325,  0x25, 460 }, { 350,  0x35, 460 }, { 400,  0x05, 460 },
	{ 450,  0x16, 460 }, { 500,  0x26, 460 }, { 550,  0x37, 460 },
	{ 600,  0x07, 460 }, { 650,  0x18, 460 }, { 700,  0x28, 460 },
	{ 750,  0x39, 460 }, { 800,  0x09, 460 }, { 850,  0x19, 460 },
	{ 900,  0x29, 460 }, { 950,  0x3a, 460 }, { 1000, 0x0a, 460 },
	{ 1050, 0x1a, 460 }, { 1100, 0x2a, 460 }, { 1150, 0x3b, 460 },
	{ 1200, 0x0b, 460 }, { 1250, 0x1b, 460 }, { 1300, 0x2b, 460 },
	{ 1350, 0x3c, 460 }, { 1400, 0x0c, 460 }, { 1450, 0x1c, 460 },
	{ 1500, 0x2c, 460 }, { 1550, 0x3d, 285 }, { 1600, 0x0d, 295 },
	{ 1650, 0x1d, 304 }, { 1700, 0x2e, 313 }, { 1750, 0x3e, 322 },
	{ 1800, 0x0e, 331 }, { 1850, 0x1e, 341 }, { 1900, 0x2f, 350 },
	{ 1950, 0x3f, 359 }, { 2000, 0x0f, 368 }, { 2050, 0x40, 377 },
	{ 2100, 0x41, 387 }, { 2150, 0x42, 396 }, { 2200, 0x43, 405 },
	{ 2250, 0x44, 414 }, { 2300, 0x45, 423 }, { 2350, 0x46, 432 },
	{ 2400, 0x47, 442 }, { 2450, 0x48, 451 }, { 2500, 0x49, 460 },
};

static const struct snps_freq_entry *snps_lookup_freq(u32 mbps)
{
	int i, best = 0;
	u32 best_diff = abs((int)snps_v100_freq_table[0].mbps - (int)mbps);

	for (i = 1; i < ARRAY_SIZE(snps_v100_freq_table); i++) {
		u32 d = abs((int)snps_v100_freq_table[i].mbps - (int)mbps);
		if (d < best_diff) {
			best_diff = d;
			best = i;
		}
	}
	return &snps_v100_freq_table[best];
}

static u8 csiphy_snps_get_lane_mask(struct csiphy_lanes_cfg *lane_cfg)
{
	u8 mask = 0;
	int i;

	for (i = 0; i < lane_cfg->num_data; i++)
		mask |= BIT(lane_cfg->data[i].pos);

	return mask;
}

static void csiphy_snps_hw_version_read(struct csiphy_device *csiphy,
					struct device *dev)
{
	dev_info(dev, "CSIPHY%u Synopsys 12nm v10.00 initialized\n", csiphy->id);
}

static void csiphy_snps_reset(struct csiphy_device *csiphy)
{
	writel_relaxed(0x1, csiphy->base + SNPS_GLBL_IRQ_CMD);
	usleep_range(5000, 8000);
	writel_relaxed(0x0, csiphy->base + SNPS_GLBL_IRQ_CMD);
}

static void snps_config_half_phy(void __iomem *base, bool is_phy_b,
				 const struct snps_freq_entry *fe, u32 mbps)
{
	u32 off = is_phy_b ? SNPS_INTERPHY_OFFSET : 0;
	u32 val;

	if (!is_phy_b) {
		writel_relaxed(0x9, base + SNPS_SYS_CTRL);
		writel_relaxed(fe->hs_freq & 0x7f, base + SNPS_CTRL_3);
	} else {
		writel_relaxed(0x9, base + SNPS_SYS_CTRL_1);
		writel_relaxed(fe->hs_freq & 0x7f, base + SNPS_CTRL_2);
	}

	val = readl_relaxed(base + SNPS_RX_SYS_7_00 + off);
	writel_relaxed(val | BIT(5), base + SNPS_RX_SYS_7_00 + off);

	val = readl_relaxed(base + SNPS_RX_CLK_LANE_6_00 + off);
	writel_relaxed(val | BIT(7), base + SNPS_RX_CLK_LANE_6_00 + off);

	writel_relaxed(0x1, base + SNPS_RX_STARTUP_OVR_4_00 + off);
	writel_relaxed(fe->osc_freq & 0xff, base + SNPS_RX_STARTUP_OVR_2_00 + off);
	writel_relaxed((fe->osc_freq >> 8) & 0xf, base + SNPS_RX_STARTUP_OVR_3_00 + off);
	writel_relaxed(0x1, base + SNPS_RX_STARTUP_OVR_5_00 + off);

	val = readl_relaxed(base + SNPS_RX_CB_2_00 + off);
	writel_relaxed(val | BIT(6), base + SNPS_RX_CB_2_00 + off);

	if (mbps <= 1500) {
		writel_relaxed(0x20, base + SNPS_RX_LANE0_DDL_2_00 + off);
		writel_relaxed(0x10, base + SNPS_RX_LANE0_DDL_3_00 + off);
		writel_relaxed(0x80, base + SNPS_RX_LANE_1_10_00 + off);
		writel_relaxed(0x10, base + SNPS_RX_LANE_1_11_00 + off);
	}
}

static bool snps_wait_obs_ready(void __iomem *base, u32 off)
{
	int tries;
	u32 val;

	for (tries = 0; tries < 20; tries++) {
		val = readl_relaxed(base + SNPS_RX_STARTUP_OBS_2_00 + off);
		if (val & BIT(4))
			return true;
		usleep_range(100, 150);
	}
	return false;
}

static void csiphy_snps_lanes_enable(struct csiphy_device *csiphy,
				     struct csiphy_config *cfg,
				     s64 link_freq, u8 lane_mask)
{
	struct csiphy_lanes_cfg *c = &cfg->csi2->lane_cfg;
	void __iomem *base = csiphy->base;
	bool aggr = (c->num_data > 2);
	u32 mbps = (u32)div_u64((u64)link_freq * 2, 1000000ULL);
	const struct snps_freq_entry *fe = snps_lookup_freq(mbps);
	u32 val;

	if (csiphy->base_clk_mux) {
		val = readl_relaxed(csiphy->base_clk_mux);
		if (aggr) {
			val &= ~0xff;
			val |= (cfg->csid_id << 4) | cfg->csid_id;
		} else {
			val &= ~0xf;
			val |= cfg->csid_id;
		}
		writel_relaxed(val, csiphy->base_clk_mux);
		wmb();
	}

	snps_config_half_phy(base, false, fe, mbps);
	if (aggr)
		snps_config_half_phy(base, true, fe, mbps);

	/* Force RX mode while configuring */
	val = MASK_FORCE_MODE_A | (aggr ? MASK_FORCE_MODE_B : 0);
	writel_relaxed(val, base + SNPS_FORCE_MODE);

	if (aggr) {
		/* PHY A master, PHY B slave */
		writel_relaxed(0x1, base + SNPS_RX_DUAL_PHY_0_00);
		writel_relaxed(0x0, base + SNPS_RX_DUAL_PHY_0_00 + SNPS_INTERPHY_OFFSET);

		val = readl_relaxed(base + SNPS_RX_LANE_0_7_00);
		writel_relaxed(val | BIT(5), base + SNPS_RX_LANE_0_7_00);
		val = readl_relaxed(base + SNPS_RX_LANE_0_7_00 + SNPS_INTERPHY_OFFSET);
		writel_relaxed(val | BIT(5), base + SNPS_RX_LANE_0_7_00 + SNPS_INTERPHY_OFFSET);

		val = readl_relaxed(base + SNPS_RX_LANE_1_7_00);
		writel_relaxed(val | BIT(5), base + SNPS_RX_LANE_1_7_00);
		val = readl_relaxed(base + SNPS_RX_LANE_1_7_00 + SNPS_INTERPHY_OFFSET);
		writel_relaxed(val | BIT(5), base + SNPS_RX_LANE_1_7_00 + SNPS_INTERPHY_OFFSET);

		writel_relaxed(0x0, base + SNPS_RX_CLK_LANE_7_00);
		writel_relaxed(BIT(3), base + SNPS_RX_CLK_LANE_7_00 + SNPS_INTERPHY_OFFSET);

		val = readl_relaxed(base + SNPS_RX_STARTUP_OVR_1_00 + SNPS_INTERPHY_OFFSET);
		val = (val & ~BIT(0)) | BIT(1);
		writel_relaxed(val, base + SNPS_RX_STARTUP_OVR_1_00 + SNPS_INTERPHY_OFFSET);

		val = readl_relaxed(base + SNPS_RX_CLK_LANE_6_00);
		val = (val | BIT(2)) & ~BIT(7);
		writel_relaxed(val, base + SNPS_RX_CLK_LANE_6_00);

		val = readl_relaxed(base + SNPS_RX_CLK_LANE_6_00 + SNPS_INTERPHY_OFFSET);
		val = (val | BIT(3)) & ~(BIT(7) | BIT(2));
		writel_relaxed(val, base + SNPS_RX_CLK_LANE_6_00 + SNPS_INTERPHY_OFFSET);

		val = readl_relaxed(base + SNPS_RX_CLK_LANE_3_00 + SNPS_INTERPHY_OFFSET);
		writel_relaxed(val | BIT(7), base + SNPS_RX_CLK_LANE_3_00 + SNPS_INTERPHY_OFFSET);

		writel_relaxed(0xa, base + SNPS_RX_CLK_LANE_4_00 + SNPS_INTERPHY_OFFSET);

		writel_relaxed(0x7e, base + SNPS_FIFO_CTRL);
		writel_relaxed(0x7f, base + SNPS_FIFO_CTRL);
	}

	writel_relaxed(MASK_PHY_ENABLE_A | (aggr ? MASK_PHY_ENABLE_B : 0), base + SNPS_ENABLE);
	writel_relaxed(MASK_BASE_DIR_A | (aggr ? MASK_BASE_DIR_B : 0), base + SNPS_BASEDIR);
	writel_relaxed(MASK_ENABLE_CLK_A | (aggr ? MASK_ENABLE_CLK_B : 0), base + SNPS_ENABLE_CLK);

	if (aggr) {
		writel_relaxed(MASK_SHUTDOWN_A, base + SNPS_CTRL_1);
		writel_relaxed(MASK_RESET_B, base + SNPS_CTRL_1);
		if (!snps_wait_obs_ready(base, 0))
			dev_warn(csiphy->camss->dev, "CSIPHY%u SNPS PHY A obs timeout\n", csiphy->id);

		writel_relaxed(MASK_CTRL_1_A | MASK_CTRL_1_B, base + SNPS_CTRL_1);
		if (!snps_wait_obs_ready(base, SNPS_INTERPHY_OFFSET))
			dev_warn(csiphy->camss->dev, "CSIPHY%u SNPS PHY B obs timeout\n", csiphy->id);
	} else {
		writel_relaxed(MASK_RESET_A, base + SNPS_CTRL_1);
		writel_relaxed(MASK_CTRL_1_A, base + SNPS_CTRL_1);
		if (!snps_wait_obs_ready(base, 0))
			dev_warn(csiphy->camss->dev, "CSIPHY%u SNPS PHY A obs timeout\n", csiphy->id);
	}

	/* Release force mode */
	writel_relaxed(0x0, base + SNPS_FORCE_MODE);
	dev_info(csiphy->camss->dev, "CSIPHY%u SNPS enabled (%u-lane, %u Mbps, hs=0x%02x)\n",
		 csiphy->id, c->num_data, mbps, fe->hs_freq);
}

static void csiphy_snps_lanes_disable(struct csiphy_device *csiphy,
				      struct csiphy_config *cfg)
{
	writel_relaxed(0x0, csiphy->base + SNPS_ENABLE);
	writel_relaxed(0x0, csiphy->base + SNPS_ENABLE_CLK);
	writel_relaxed(0x0, csiphy->base + SNPS_CTRL_1);
}

static irqreturn_t csiphy_snps_isr(int irq, void *dev)
{
	struct csiphy_device *csiphy = dev;
	int i;

	for (i = 0; i < 4; i++) {
		u32 st = readl_relaxed(csiphy->base + SNPS_IRQ_STATUS0 + 4 * i);
		writel_relaxed(st, csiphy->base + SNPS_IRQ_CLEAR0 + 4 * i);
	}
	for (i = 0; i < 2; i++) {
		u32 st = readl_relaxed(csiphy->base + SNPS_IRQ_CLK_STATUS0 + 4 * i);
		writel_relaxed(st, csiphy->base + SNPS_IRQ_CLK_CLEAR0 + 4 * i);
	}
	writel_relaxed(0x1, csiphy->base + SNPS_GLBL_IRQ_CMD);
	writel_relaxed(0x0, csiphy->base + SNPS_GLBL_IRQ_CMD);

	return IRQ_HANDLED;
}

static int csiphy_snps_init(struct csiphy_device *csiphy)
{
	return 0;
}

const struct csiphy_hw_ops csiphy_ops_snps_10_0 = {
	.get_lane_mask = csiphy_snps_get_lane_mask,
	.hw_version_read = csiphy_snps_hw_version_read,
	.reset = csiphy_snps_reset,
	.lanes_enable = csiphy_snps_lanes_enable,
	.lanes_disable = csiphy_snps_lanes_disable,
	.isr = csiphy_snps_isr,
	.init = csiphy_snps_init,
};
