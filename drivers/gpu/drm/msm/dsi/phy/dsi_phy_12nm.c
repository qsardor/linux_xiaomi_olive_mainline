// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2018, The Linux Foundation. All rights reserved.
 * Mainline DRM/MSM port for Qualcomm SDM439 12nm DSI PHY & PLL.
 */

#include <linux/clk.h>
#include <linux/clk-provider.h>
#include <linux/delay.h>
#include <linux/iopoll.h>
#include <linux/math64.h>

#include "dsi_phy.h"

/* 12nm DSI PHY lane & timing registers */
#define T_TA_GO_TIM_COUNT			0x014
#define T_TA_SURE_TIM_COUNT			0x018
#define HSTX_DRIV_INDATA_CTRL_CLKLANE		0x0c0
#define HSTX_DATAREV_CTRL_CLKLANE		0x0d4
#define HSTX_DRIV_INDATA_CTRL_LANE0		0x100
#define HSTX_READY_DLY_DATA_REV_CTRL_LANE0	0x114
#define HSTX_DRIV_INDATA_CTRL_LANE1		0x140
#define HSTX_READY_DLY_DATA_REV_CTRL_LANE1	0x154
#define HSTX_CLKLANE_REQSTATE_TIM_CTRL		0x180
#define HSTX_CLKLANE_HS0STATE_TIM_CTRL		0x188
#define HSTX_CLKLANE_TRALSTATE_TIM_CTRL		0x18c
#define HSTX_CLKLANE_EXITSTATE_TIM_CTRL		0x190
#define HSTX_CLKLANE_CLKPOSTSTATE_TIM_CTRL	0x194
#define HSTX_DATALANE_REQSTATE_TIM_CTRL		0x1c0
#define HSTX_DATALANE_HS0STATE_TIM_CTRL		0x1c8
#define HSTX_DATALANE_TRAILSTATE_TIM_CTRL	0x1cc
#define HSTX_DATALANE_EXITSTATE_TIM_CTRL	0x1d0
#define HSTX_DRIV_INDATA_CTRL_LANE2		0x200
#define HSTX_READY_DLY_DATA_REV_CTRL_LANE2	0x214
#define HSTX_DRIV_INDATA_CTRL_LANE3		0x240
#define HSTX_READY_DLY_DATA_REV_CTRL_LANE3	0x254
#define DSIPHY_REQ_DLY				0x3fc

/* 12nm DSI PLL registers (same 0x400 block at 0x1a94400 / 0x1a96400) */
#define DSIPHY_PLL_POWERUP_CTRL			0x034
#define DSIPHY_PLL_PROP_CHRG_PUMP_CTRL		0x038
#define DSIPHY_PLL_INTEG_CHRG_PUMP_CTRL		0x03c
#define DSIPHY_PLL_ANA_TST_LOCK_ST_OVR_CTRL	0x044
#define DSIPHY_PLL_VCO_CTRL			0x048
#define DSIPHY_PLL_GMP_CTRL_DIG_TST		0x04c
#define DSIPHY_PLL_PHA_ERR_CTRL_0		0x050
#define DSIPHY_PLL_LOCK_FILTER			0x054
#define DSIPHY_PLL_UNLOCK_FILTER		0x058
#define DSIPHY_PLL_INPUT_DIV_PLL_OVR		0x05c
#define DSIPHY_PLL_LOOP_DIV_RATIO_0		0x060
#define DSIPHY_PLL_INPUT_LOOP_DIV_RAT_CTRL	0x064
#define DSIPHY_PLL_PRO_DLY_RELOCK		0x06c
#define DSIPHY_PLL_CHAR_PUMP_BIAS_CTRL		0x070
#define DSIPHY_PLL_LOCK_DET_MODE_SEL		0x074
#define DSIPHY_PLL_ANA_PROG_CTRL		0x07c
#define DSIPHY_HS_FREQ_RAN_SEL			0x110
#define DSIPHY_SLEWRATE_FSM_OVR_CTRL		0x280
#define DSIPHY_SLEWRATE_DDL_LOOP_CTRL		0x28c
#define DSIPHY_SLEWRATE_DDL_CYC_FRQ_ADJ_0	0x290
#define DSIPHY_PLL_PHA_ERR_CTRL_1		0x2e4
#define DSIPHY_PLL_LOOP_DIV_RATIO_1		0x2e8
#define DSIPHY_SLEWRATE_DDL_CYC_FRQ_ADJ_1	0x328
#define DSIPHY_SSC0				0x394
#define DSIPHY_SSC1				0x398
#define DSIPHY_SSC2				0x39c
#define DSIPHY_SSC3				0x3a0
#define DSIPHY_SSC4				0x3a4
#define DSIPHY_SSC5				0x3a8
#define DSIPHY_SSC6				0x3ac
#define DSIPHY_SSC7				0x3b0
#define DSIPHY_SSC8				0x3b4
#define DSIPHY_SSC9				0x3b8
#define DSIPHY_SSC10				0x360
#define DSIPHY_SSC11				0x364
#define DSIPHY_SSC12				0x368
#define DSIPHY_SSC13				0x36c
#define DSIPHY_SSC14				0x370
#define DSIPHY_SSC15				0x374
#define DSIPHY_STAT0				0x3e0
#define DSIPHY_CTRL0				0x3e8
#define DSIPHY_SYS_CTRL				0x3f0
#define DSIPHY_PLL_CTRL				0x3f8

#define VCO_REF_CLK_RATE			19200000UL
#define VCO_MIN_RATE				1000000000UL
#define VCO_MAX_RATE				2000000000UL

#define DSI_PLL_POLL_DELAY_US			50
#define DSI_PLL_POLL_TIMEOUT_US			5000

struct dsi_pll_12nm_param {
	u32 hsfreqrange;
	u32 vco_cntrl;
	u32 osc_freq_target;
	u32 m_div;
	u32 prop_cntrl;
	u32 int_cntrl;
	u32 gmp_cntrl;
	u32 cpbias_cntrl;
	u32 gp_div_mux;
	u32 post_div_mux;
	u32 pixel_divhf;
	u32 fsm_ovr_ctrl;
};

struct dsi_pll_12nm {
	struct clk_hw vco_hw;
	struct clk_hw postdiv_hw;
	struct clk_hw gpdiv_hw;
	struct clk_hw pixeldiv_hw;
	struct msm_dsi_phy *phy;
	struct dsi_pll_12nm_param param;
	unsigned long vco_rate;
	bool pll_on;
};

#define vco_to_pll_12nm(x)	container_of(x, struct dsi_pll_12nm, vco_hw)
#define postdiv_to_pll_12nm(x)	container_of(x, struct dsi_pll_12nm, postdiv_hw)
#define gpdiv_to_pll_12nm(x)	container_of(x, struct dsi_pll_12nm, gpdiv_hw)
#define pixeldiv_to_pll_12nm(x)	container_of(x, struct dsi_pll_12nm, pixeldiv_hw)

static u32 dsi_12nm_get_hsfreqrange(u64 target_freq)
{
	u64 bitclk_mhz = div_u64(target_freq * 2, 1000000);

	if (bitclk_mhz < 90) return 0x00;
	if (bitclk_mhz < 100) return 0x10;
	if (bitclk_mhz < 110) return 0x20;
	if (bitclk_mhz < 120) return 0x30;
	if (bitclk_mhz < 130) return 0x01;
	if (bitclk_mhz < 140) return 0x11;
	if (bitclk_mhz < 150) return 0x21;
	if (bitclk_mhz < 160) return 0x31;
	if (bitclk_mhz < 170) return 0x02;
	if (bitclk_mhz < 180) return 0x12;
	if (bitclk_mhz < 190) return 0x22;
	if (bitclk_mhz < 205) return 0x32;
	if (bitclk_mhz < 220) return 0x03;
	if (bitclk_mhz < 235) return 0x13;
	if (bitclk_mhz < 250) return 0x23;
	if (bitclk_mhz < 275) return 0x33;
	if (bitclk_mhz < 300) return 0x04;
	if (bitclk_mhz < 325) return 0x14;
	if (bitclk_mhz < 350) return 0x25;
	if (bitclk_mhz < 400) return 0x35;
	if (bitclk_mhz < 450) return 0x05;
	if (bitclk_mhz < 500) return 0x16;
	if (bitclk_mhz < 550) return 0x26;
	if (bitclk_mhz < 600) return 0x37;
	if (bitclk_mhz < 650) return 0x07;
	if (bitclk_mhz < 700) return 0x18;
	if (bitclk_mhz < 750) return 0x28;
	if (bitclk_mhz < 800) return 0x39;
	if (bitclk_mhz < 850) return 0x09;
	if (bitclk_mhz < 900) return 0x19;
	if (bitclk_mhz < 950) return 0x29;
	if (bitclk_mhz < 1000) return 0x3a;
	if (bitclk_mhz < 1050) return 0x0a;
	if (bitclk_mhz < 1100) return 0x1a;
	if (bitclk_mhz < 1150) return 0x2a;
	if (bitclk_mhz < 1200) return 0x3b;
	if (bitclk_mhz < 1250) return 0x0b;
	if (bitclk_mhz < 1300) return 0x1b;
	if (bitclk_mhz < 1350) return 0x2b;
	if (bitclk_mhz < 1400) return 0x3c;
	if (bitclk_mhz < 1450) return 0x0c;
	if (bitclk_mhz < 1500) return 0x1c;
	if (bitclk_mhz < 1550) return 0x2c;
	if (bitclk_mhz < 1600) return 0x3d;
	if (bitclk_mhz < 1650) return 0x0d;
	if (bitclk_mhz < 1700) return 0x1d;
	if (bitclk_mhz < 1750) return 0x2e;
	if (bitclk_mhz < 1800) return 0x3e;
	if (bitclk_mhz < 1850) return 0x0e;
	if (bitclk_mhz < 1900) return 0x1e;
	if (bitclk_mhz < 1950) return 0x2f;
	if (bitclk_mhz < 2000) return 0x3f;
	if (bitclk_mhz < 2050) return 0x0f;
	if (bitclk_mhz < 2100) return 0x40;
	if (bitclk_mhz < 2150) return 0x41;
	if (bitclk_mhz < 2200) return 0x42;
	if (bitclk_mhz < 2250) return 0x43;
	if (bitclk_mhz < 2300) return 0x44;
	if (bitclk_mhz < 2350) return 0x45;
	if (bitclk_mhz < 2400) return 0x46;
	if (bitclk_mhz < 2450) return 0x47;
	if (bitclk_mhz < 2500) return 0x48;
	return 0x49;
}

static void dsi_12nm_get_vco_cntrl(u64 target_freq, u32 post_div_mux,
				   u32 *vco_cntrl, u32 *cpbias_cntrl)
{
	u64 freq_mhz = div_u64(target_freq, 1000000);
	u32 p_div = BIT(post_div_mux);

	if (p_div == 1) {
		*vco_cntrl = 0x00; *cpbias_cntrl = 0;
	} else if (p_div == 2) {
		*vco_cntrl = 0x30; *cpbias_cntrl = 1;
	} else if (p_div == 4) {
		*vco_cntrl = 0x10; *cpbias_cntrl = 0;
	} else if (p_div == 8) {
		*vco_cntrl = 0x20; *cpbias_cntrl = 0;
	} else if (p_div == 16) {
		*vco_cntrl = 0x30; *cpbias_cntrl = 0;
	} else {
		*vco_cntrl = 0x00; *cpbias_cntrl = 1;
	}

	if (freq_mhz <= 1250 && freq_mhz >= 1092) *vco_cntrl |= 2;
	else if (freq_mhz >= 950) *vco_cntrl |= 3;
	else if (freq_mhz >= 712) *vco_cntrl |= 1;
	else if (freq_mhz >= 546) *vco_cntrl |= 2;
	else if (freq_mhz >= 475) *vco_cntrl |= 3;
	else if (freq_mhz >= 356) *vco_cntrl |= 1;
	else if (freq_mhz >= 273) *vco_cntrl |= 2;
	else if (freq_mhz >= 237) *vco_cntrl |= 3;
	else if (freq_mhz >= 178) *vco_cntrl |= 1;
	else if (freq_mhz >= 136) *vco_cntrl |= 2;
	else if (freq_mhz >= 118) *vco_cntrl |= 3;
	else if (freq_mhz >= 89)  *vco_cntrl |= 1;
	else if (freq_mhz >= 68)  *vco_cntrl |= 2;
	else if (freq_mhz >= 57)  *vco_cntrl |= 3;
	else if (freq_mhz >= 44)  *vco_cntrl |= 1;
	else *vco_cntrl |= 2;
}

static bool dsi_pll_12nm_is_locked(struct dsi_pll_12nm *pll)
{
	void __iomem *base = pll->phy->base;
	u32 status;

	if (readl_poll_timeout_atomic(base + DSIPHY_STAT0, status,
				      (status & BIT(1)) != 0,
				      DSI_PLL_POLL_DELAY_US,
				      DSI_PLL_POLL_TIMEOUT_US)) {
		DRM_DEV_ERROR(&pll->phy->pdev->dev,
			      "DSI 12nm PLL lock failed, status=0x%x\n", status);
		return false;
	}
	return true;
}

static void dsi_pll_12nm_commit_frac(struct dsi_pll_12nm *pll);

static void dsi_pll_12nm_calc_and_commit(struct dsi_pll_12nm *pll)
{
	void __iomem *base = pll->phy->base;
	struct dsi_pll_12nm_param *p = &pll->param;
	u64 target_freq = div_u64(pll->vco_rate, BIT(p->post_div_mux));
	u64 target_mhz = div_u64(target_freq, 1000000);
	u64 bitclk_mhz = div_u64(target_freq * 2, 1000000);

	p->hsfreqrange = dsi_12nm_get_hsfreqrange(target_freq);
	dsi_12nm_get_vco_cntrl(target_freq, p->post_div_mux,
			       &p->vco_cntrl, &p->cpbias_cntrl);
	p->osc_freq_target = (target_mhz <= 1000) ? 1315 :
			     (target_mhz <= 1500) ? 1839 : 0;
	p->m_div = (u32)div_u64(pll->vco_rate * 4, VCO_REF_CLK_RATE);
	p->fsm_ovr_ctrl = (bitclk_mhz > 1500 && bitclk_mhz <= 2500) ? 0 : BIT(6);
	p->prop_cntrl = 0x05;
	p->int_cntrl = 0x00;
	p->gmp_cntrl = 0x01;

	writel(0x01, base + DSIPHY_CTRL0);
	writel(0x05, base + DSIPHY_PLL_CTRL);
	writel(0x01, base + DSIPHY_SLEWRATE_DDL_LOOP_CTRL);
	writel((p->hsfreqrange & 0x7f) | BIT(7), base + DSIPHY_HS_FREQ_RAN_SEL);
	writel((p->vco_cntrl & 0x3f) | BIT(6), base + DSIPHY_PLL_VCO_CTRL);
	writel(p->osc_freq_target & 0x7f, base + DSIPHY_SLEWRATE_DDL_CYC_FRQ_ADJ_0);
	writel((p->osc_freq_target & 0xf80) >> 7, base + DSIPHY_SLEWRATE_DDL_CYC_FRQ_ADJ_1);
	writel(0x30, base + DSIPHY_PLL_INPUT_LOOP_DIV_RAT_CTRL);
	writel(p->m_div & 0x3f, base + DSIPHY_PLL_LOOP_DIV_RATIO_0);
	writel((p->m_div & 0xfc0) >> 6, base + DSIPHY_PLL_LOOP_DIV_RATIO_1);
	writel(0x60, base + DSIPHY_PLL_INPUT_DIV_PLL_OVR);
	writel(p->prop_cntrl & 0x3f, base + DSIPHY_PLL_PROP_CHRG_PUMP_CTRL);
	writel(p->int_cntrl & 0x3f, base + DSIPHY_PLL_INTEG_CHRG_PUMP_CTRL);
	writel((p->gmp_cntrl & 0x3) << 4, base + DSIPHY_PLL_GMP_CTRL_DIG_TST);
	writel(((p->cpbias_cntrl & 0x1) << 6) | BIT(4), base + DSIPHY_PLL_CHAR_PUMP_BIAS_CTRL);
	writel(((p->gp_div_mux & 0x7) << 5) | 0x05, base + DSIPHY_PLL_CTRL);
	writel(p->pixel_divhf & 0x7f, base + DSIPHY_SSC9);
	writel(0x03, base + DSIPHY_PLL_ANA_PROG_CTRL);
	writel(0x50, base + DSIPHY_PLL_ANA_TST_LOCK_ST_OVR_CTRL);
	writel(p->fsm_ovr_ctrl, base + DSIPHY_SLEWRATE_FSM_OVR_CTRL);
	writel(0x01, base + DSIPHY_PLL_PHA_ERR_CTRL_0);
	writel(0x00, base + DSIPHY_PLL_PHA_ERR_CTRL_1);
	writel(0xff, base + DSIPHY_PLL_LOCK_FILTER);
	writel(0x03, base + DSIPHY_PLL_UNLOCK_FILTER);
	writel(0x0c, base + DSIPHY_PLL_PRO_DLY_RELOCK);
	writel(0x02, base + DSIPHY_PLL_LOCK_DET_MODE_SEL);
	dsi_pll_12nm_commit_frac(pll);
	wmb();
}

static u32 dsi_12nm_calc_gcd(u32 a, u32 b)
{
	while (b) {
		u32 t = a % b;
		a = b;
		b = t;
	}
	return a;
}

static void dsi_pll_12nm_commit_frac(struct dsi_pll_12nm *pll)
{
	void __iomem *base = pll->phy->base;
	u32 rem = 0, rem2 = 0, q_rem = 0;
	u64 multi_int_x100, temp;
	u32 mint_i, frac_den, frac_quot, frac_rem;
	const u32 ref = VCO_REF_CLK_RATE;

	temp = div_u64_rem(pll->vco_rate, ref, &rem);
	temp *= 100;
	if (rem < ref / 4) {
		q_rem = rem;
		multi_int_x100 = temp;
	} else if (rem < ref / 2) {
		q_rem = rem - ref / 4;
		multi_int_x100 = temp + 25;
	} else if (rem < (3 * ref) / 4) {
		q_rem = rem - ref / 2;
		multi_int_x100 = temp + 50;
	} else {
		q_rem = rem - (3 * ref) / 4;
		multi_int_x100 = temp + 75;
	}

	mint_i = (u32)(div_u64(multi_int_x100 * 4, 100) - 32);
	frac_den = ref / dsi_12nm_calc_gcd((u32)pll->vco_rate, ref);
	frac_quot = (u32)div_u64_rem((u64)q_rem * 131072ULL, ref, &rem2);
	frac_rem = (u32)div_u64((u64)rem2 * frac_den, ref);

	writel(0x27, base + DSIPHY_SSC0);
	writel(mint_i & 0xff, base + DSIPHY_SSC7);
	writel((mint_i >> 8) & 0xff, base + DSIPHY_SSC8);
	writel(0x00, base + DSIPHY_SSC1);
	writel(0x00, base + DSIPHY_SSC2);
	writel(0x00, base + DSIPHY_SSC3);
	writel(0x00, base + DSIPHY_SSC4);
	writel(0x00, base + DSIPHY_SSC5);
	writel(0x00, base + DSIPHY_SSC6);
	writel(frac_quot & 0xff, base + DSIPHY_SSC10);
	writel((frac_quot >> 8) & 0xff, base + DSIPHY_SSC11);
	writel(frac_rem & 0xff, base + DSIPHY_SSC12);
	writel((frac_rem >> 8) & 0xff, base + DSIPHY_SSC13);
	writel(frac_den & 0xff, base + DSIPHY_SSC14);
	writel((frac_den >> 8) & 0xff, base + DSIPHY_SSC15);
}

/* VCO clock ops */
static int dsi_pll_12nm_vco_determine_rate(struct clk_hw *hw,
					   struct clk_rate_request *req)
{
	req->rate = clamp(req->rate, VCO_MIN_RATE, VCO_MAX_RATE);
	return 0;
}

static int dsi_pll_12nm_vco_set_rate(struct clk_hw *hw, unsigned long rate,
				     unsigned long parent_rate)
{
	struct dsi_pll_12nm *pll = vco_to_pll_12nm(hw);

	pll->vco_rate = clamp(rate, VCO_MIN_RATE, VCO_MAX_RATE);
	return 0;
}

static unsigned long dsi_pll_12nm_vco_recalc_rate(struct clk_hw *hw,
						  unsigned long parent_rate)
{
	struct dsi_pll_12nm *pll = vco_to_pll_12nm(hw);
	void __iomem *base = pll->phy->base;
	u32 m0, m1, m_div;

	if (pll->vco_rate)
		return pll->vco_rate;

	m0 = readl(base + DSIPHY_PLL_LOOP_DIV_RATIO_0) & 0x3f;
	m1 = readl(base + DSIPHY_PLL_LOOP_DIV_RATIO_1) & 0x3f;
	m_div = (m1 << 6) | m0;
	if (!m_div)
		return VCO_MIN_RATE;

	return div_u64((u64)VCO_REF_CLK_RATE * m_div, 4);
}

static int dsi_pll_12nm_vco_prepare(struct clk_hw *hw)
{
	struct dsi_pll_12nm *pll = vco_to_pll_12nm(hw);
	void __iomem *base = pll->phy->base;
	u32 data;

	if (!pll->vco_rate)
		pll->vco_rate = dsi_pll_12nm_vco_recalc_rate(hw, VCO_REF_CLK_RATE);

	/* Ensure clean reset state before committing PLL parameters */
	writel(BIT(0) | BIT(3), base + DSIPHY_SYS_CTRL);
	wmb();
	udelay(5);

	dsi_pll_12nm_calc_and_commit(pll);

	writel(0x49, base + DSIPHY_SYS_CTRL);
	wmb();
	udelay(5);
	writel(0xc9, base + DSIPHY_SYS_CTRL);
	wmb();
	udelay(50);

	if (!dsi_pll_12nm_is_locked(pll))
		return -EINVAL;

	/* Enable GP_CLK_EN for pixel clock output */
	data = readl(base + DSIPHY_SSC0);
	data |= BIT(6);
	writel(data, base + DSIPHY_SSC0);
	wmb();

	pll->pll_on = true;
	return 0;
}

static void dsi_pll_12nm_vco_unprepare(struct clk_hw *hw)
{
	struct dsi_pll_12nm *pll = vco_to_pll_12nm(hw);
	void __iomem *base = pll->phy->base;
	u32 data;

	data = readl(base + DSIPHY_SSC0);
	data &= ~BIT(6);
	writel(data, base + DSIPHY_SSC0);
	ndelay(500);

	data = readl(base + DSIPHY_PLL_CTRL);
	data &= ~0x03;
	writel(data, base + DSIPHY_PLL_CTRL);
	ndelay(500);

	data = readl(base + DSIPHY_PLL_POWERUP_CTRL);
	data &= ~0x1;
	data |= BIT(1);
	writel(data, base + DSIPHY_PLL_POWERUP_CTRL);
	ndelay(500);
	wmb();

	pll->pll_on = false;
}

static const struct clk_ops clk_ops_dsi_pll_12nm_vco = {
	.determine_rate = dsi_pll_12nm_vco_determine_rate,
	.set_rate = dsi_pll_12nm_vco_set_rate,
	.recalc_rate = dsi_pll_12nm_vco_recalc_rate,
	.prepare = dsi_pll_12nm_vco_prepare,
	.unprepare = dsi_pll_12nm_vco_unprepare,
};

/* Post-divider (1, 2, 4, 8, 16, 32) driving byte_clk (/4) */
static int dsi_pll_12nm_postdiv_determine_rate(struct clk_hw *hw,
					       struct clk_rate_request *req)
{
	unsigned int sel;
	unsigned long best_rate = 0, best_parent = 0;

	for (sel = 0; sel <= 5; sel++) {
		unsigned long div = BIT(sel);
		unsigned long vco = req->rate * div;

		if (vco >= VCO_MIN_RATE && vco <= VCO_MAX_RATE) {
			best_parent = vco;
			best_rate = vco / div;
			break;
		}
	}
	if (!best_parent) {
		best_parent = VCO_MIN_RATE;
		best_rate = VCO_MIN_RATE / 32;
	}
	req->best_parent_rate = best_parent;
	req->rate = best_rate;
	return 0;
}

static int dsi_pll_12nm_postdiv_set_rate(struct clk_hw *hw, unsigned long rate,
					 unsigned long parent_rate)
{
	struct dsi_pll_12nm *pll = postdiv_to_pll_12nm(hw);
	unsigned int div = rate ? DIV_ROUND_CLOSEST(parent_rate, rate) : 1;
	unsigned int sel = 0;

	while (sel < 5 && BIT(sel) < div)
		sel++;
	pll->param.post_div_mux = sel;
	return 0;
}

static unsigned long dsi_pll_12nm_postdiv_recalc_rate(struct clk_hw *hw,
						      unsigned long parent_rate)
{
	struct dsi_pll_12nm *pll = postdiv_to_pll_12nm(hw);

	return parent_rate >> pll->param.post_div_mux;
}

static const struct clk_ops clk_ops_dsi_pll_12nm_postdiv = {
	.determine_rate = dsi_pll_12nm_postdiv_determine_rate,
	.set_rate = dsi_pll_12nm_postdiv_set_rate,
	.recalc_rate = dsi_pll_12nm_postdiv_recalc_rate,
};

/* GP divider (1..32) + Pixel divider (1..128) combined cleanly on pixel_clk */
static int dsi_pll_12nm_pixel_determine_rate(struct clk_hw *hw,
					     struct clk_rate_request *req)
{
	unsigned long parent_rate = req->best_parent_rate;
	unsigned int gp, pdiv;
	unsigned long best_rate = 0, best_diff = ULONG_MAX;

	if (!parent_rate)
		parent_rate = VCO_MIN_RATE;

	for (gp = 0; gp <= 5; gp++) {
		unsigned long gp_rate = parent_rate >> gp;

		if (!req->rate)
			continue;
		pdiv = clamp_val(DIV_ROUND_CLOSEST(gp_rate, req->rate), 1, 128);
		unsigned long r = gp_rate / pdiv;
		unsigned long diff = (r > req->rate) ? (r - req->rate) : (req->rate - r);

		if (diff < best_diff) {
			best_diff = diff;
			best_rate = r;
			if (diff == 0)
				break;
		}
	}
	req->rate = best_rate ? best_rate : req->rate;
	return 0;
}

static int dsi_pll_12nm_pixel_set_rate(struct clk_hw *hw, unsigned long rate,
				       unsigned long parent_rate)
{
	struct dsi_pll_12nm *pll = pixeldiv_to_pll_12nm(hw);
	unsigned int gp, pdiv, best_gp = 0, best_pdiv = 1;
	unsigned long best_diff = ULONG_MAX;

	for (gp = 0; gp <= 5; gp++) {
		unsigned long gp_rate = parent_rate >> gp;

		if (!rate)
			continue;
		pdiv = clamp_val(DIV_ROUND_CLOSEST(gp_rate, rate), 1, 128);
		unsigned long r = gp_rate / pdiv;
		unsigned long diff = (r > rate) ? (r - rate) : (rate - r);

		if (diff < best_diff) {
			best_diff = diff;
			best_gp = gp;
			best_pdiv = pdiv;
			if (diff == 0)
				break;
		}
	}
	pll->param.gp_div_mux = best_gp;
	pll->param.pixel_divhf = best_pdiv - 1;
	return 0;
}

static unsigned long dsi_pll_12nm_pixel_recalc_rate(struct clk_hw *hw,
						    unsigned long parent_rate)
{
	struct dsi_pll_12nm *pll = pixeldiv_to_pll_12nm(hw);
	unsigned long gp_rate = parent_rate >> pll->param.gp_div_mux;

	return gp_rate / (pll->param.pixel_divhf + 1);
}

static const struct clk_ops clk_ops_dsi_pll_12nm_pixel = {
	.determine_rate = dsi_pll_12nm_pixel_determine_rate,
	.set_rate = dsi_pll_12nm_pixel_set_rate,
	.recalc_rate = dsi_pll_12nm_pixel_recalc_rate,
};

static int dsi_pll_12nm_init(struct msm_dsi_phy *phy)
{
	struct device *dev = &phy->pdev->dev;
	struct dsi_pll_12nm *pll;
	struct clk_hw *byte_hw;
	char name[32];
	int ret;

	struct clk_init_data vco_init = {
		.parent_data = &(const struct clk_parent_data) { .fw_name = "ref" },
		.num_parents = 1,
		.name = name,
		.flags = CLK_IGNORE_UNUSED,
		.ops = &clk_ops_dsi_pll_12nm_vco,
	};
	struct clk_init_data postdiv_init = {
		.num_parents = 1,
		.name = name,
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_ops_dsi_pll_12nm_postdiv,
	};
	struct clk_init_data pixel_init = {
		.num_parents = 1,
		.name = name,
		.flags = 0,
		.ops = &clk_ops_dsi_pll_12nm_pixel,
	};

	pll = devm_kzalloc(dev, sizeof(*pll), GFP_KERNEL);
	if (!pll)
		return -ENOMEM;

	pll->phy = phy;

	snprintf(name, sizeof(name), "dsi%dvco_clk", phy->id);
	pll->vco_hw.init = &vco_init;
	ret = devm_clk_hw_register(dev, &pll->vco_hw);
	if (ret)
		return ret;

	snprintf(name, sizeof(name), "dsi%dpost_div_clk", phy->id);
	postdiv_init.parent_hws = (const struct clk_hw *[]){ &pll->vco_hw };
	pll->postdiv_hw.init = &postdiv_init;
	ret = devm_clk_hw_register(dev, &pll->postdiv_hw);
	if (ret)
		return ret;

	snprintf(name, sizeof(name), "dsi%dpllbyte", phy->id);
	byte_hw = devm_clk_hw_register_fixed_factor_parent_hw(dev, name,
			&pll->postdiv_hw, CLK_SET_RATE_PARENT, 1, 4);
	if (IS_ERR(byte_hw))
		return PTR_ERR(byte_hw);

	snprintf(name, sizeof(name), "dsi%dpll", phy->id);
	pixel_init.parent_hws = (const struct clk_hw *[]){ &pll->vco_hw };
	pll->pixeldiv_hw.init = &pixel_init;
	ret = devm_clk_hw_register(dev, &pll->pixeldiv_hw);
	if (ret)
		return ret;

	phy->provided_clocks->hws[DSI_BYTE_PLL_CLK] = byte_hw;
	phy->provided_clocks->hws[DSI_PIXEL_PLL_CLK] = &pll->pixeldiv_hw;
	phy->vco_hw = &pll->vco_hw;

	return 0;
}

static int dsi_12nm_phy_enable(struct msm_dsi_phy *phy,
			       struct msm_dsi_phy_clk_request *clk_req)
{
	struct msm_dsi_dphy_timing *timing = &phy->timing;
	void __iomem *base = phy->base;

	if (msm_dsi_dphy_timing_calc_v3(timing, clk_req)) {
		DRM_DEV_ERROR(&phy->pdev->dev,
			      "12nm D-PHY timing calculation failed\n");
		return -EINVAL;
	}

	/* CTRL0: CFG_CLK_EN */
	writel(BIT(0), base + DSIPHY_CTRL0);

	/* Clock lane timings */
	writel((timing->clk_zero & 0x7f) | BIT(7), base + HSTX_CLKLANE_HS0STATE_TIM_CTRL);
	writel((timing->clk_trail & 0x3f) | BIT(6), base + HSTX_CLKLANE_TRALSTATE_TIM_CTRL);
	writel((timing->shared_timings.clk_post & 0x3f) | BIT(6), base + HSTX_CLKLANE_CLKPOSTSTATE_TIM_CTRL);
	memset(&timing->shared_timings, 0, sizeof(timing->shared_timings));
	writel(timing->clk_prepare & 0x7f, base + HSTX_CLKLANE_REQSTATE_TIM_CTRL);
	writel((timing->hs_exit & 0x3f) | BIT(6) | BIT(7), base + HSTX_CLKLANE_EXITSTATE_TIM_CTRL);

	/* Data lane timings */
	writel((timing->hs_zero & 0x7f) | BIT(7), base + HSTX_DATALANE_HS0STATE_TIM_CTRL);
	writel((timing->hs_trail & 0x3f) | BIT(6), base + HSTX_DATALANE_TRAILSTATE_TIM_CTRL);
	writel(timing->hs_prepare & 0x7f, base + HSTX_DATALANE_REQSTATE_TIM_CTRL);
	writel((timing->hs_exit & 0x3f) | BIT(6) | BIT(7), base + HSTX_DATALANE_EXITSTATE_TIM_CTRL);

	writel(0x03, base + T_TA_GO_TIM_COUNT);
	writel(0x01, base + T_TA_SURE_TIM_COUNT);
	writel(0x85, base + DSIPHY_REQ_DLY);

	/* Lane control */
	writel(0x00, base + HSTX_READY_DLY_DATA_REV_CTRL_LANE0);
	writel(0x00, base + HSTX_READY_DLY_DATA_REV_CTRL_LANE1);
	writel(0x00, base + HSTX_READY_DLY_DATA_REV_CTRL_LANE2);
	writel(0x00, base + HSTX_READY_DLY_DATA_REV_CTRL_LANE3);
	writel(0x00, base + HSTX_DATAREV_CTRL_CLKLANE);

	/* Enable HSTX drivers */
	writel(BIT(2) | BIT(3), base + HSTX_DRIV_INDATA_CTRL_CLKLANE);
	writel(BIT(2) | BIT(3), base + HSTX_DRIV_INDATA_CTRL_LANE0);
	writel(BIT(2) | BIT(3), base + HSTX_DRIV_INDATA_CTRL_LANE1);
	writel(BIT(2) | BIT(3), base + HSTX_DRIV_INDATA_CTRL_LANE2);
	writel(BIT(2) | BIT(3), base + HSTX_DRIV_INDATA_CTRL_LANE3);
	wmb();

	return 0;
}

static void dsi_12nm_phy_disable(struct msm_dsi_phy *phy)
{
	void __iomem *base = phy->base;

	writel(0x00, base + HSTX_DRIV_INDATA_CTRL_CLKLANE);
	writel(0x00, base + HSTX_DRIV_INDATA_CTRL_LANE0);
	writel(0x00, base + HSTX_DRIV_INDATA_CTRL_LANE1);
	writel(0x00, base + HSTX_DRIV_INDATA_CTRL_LANE2);
	writel(0x00, base + HSTX_DRIV_INDATA_CTRL_LANE3);
	writel(BIT(0) | BIT(3), base + DSIPHY_SYS_CTRL);
	wmb();
}

const struct msm_dsi_phy_cfg dsi_phy_12nm_cfgs = {
	.has_phy_lane = false,
	.has_phy_regulator = false,
	.ops = {
		.enable = dsi_12nm_phy_enable,
		.disable = dsi_12nm_phy_disable,
		.pll_init = dsi_pll_12nm_init,
	},
	.min_pll_rate = VCO_MIN_RATE,
	.max_pll_rate = VCO_MAX_RATE,
	.io_start = { 0x01a94400, 0x01a96400 },
	.num_dsi_phy = 2,
};
