// SPDX-License-Identifier: GPL-2.0-only
/*
 * Sony IMX486 12MP CMOS Image Sensor V4L2 Subdev Driver
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/pm_runtime.h>
#include <linux/regulator/consumer.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-device.h>
#include <media/v4l2-fwnode.h>
#include <media/v4l2-subdev.h>

#define IMX486_REG_CHIP_ID		0x0016
#define IMX486_CHIP_ID			0x0486
#define IMX486_REG_MODE_SELECT		0x0100
#define IMX486_MODE_STANDBY		0x00
#define IMX486_MODE_STREAMING		0x01
#define IMX486_REG_GROUP_HOLD		0x0104
#define IMX486_REG_EXPOSURE		0x0202
#define IMX486_REG_VTS			0x0340
#define IMX486_REG_ANALOG_GAIN		0x0204
#define IMX486_REG_TEST_PATTERN		0x0600

#define IMX486_XCLK_FREQ		24000000

struct imx486_reg {
	u16 addr;
	u8 val;
};

struct imx486_mode {
	u32 width;
	u32 height;
	u32 hts;
	u32 vts;
	u32 link_freq_idx;
	const struct imx486_reg *regs;
	u32 num_regs;
};

static const s64 imx486_link_freqs[] = {
	252000000, /* 2016x1508 4-lane (504 Mbps/lane) */
	498000000, /* 4032x3016 4-lane (996 Mbps/lane) */
};

static const struct imx486_reg imx486_init_regs[] = {
	{ 0x0136, 0x18 }, { 0x0137, 0x00 }, { 0x3040, 0x02 }, { 0x3041, 0x04 },
	{ 0x4340, 0x01 }, { 0x4341, 0x02 }, { 0x4342, 0x04 }, { 0x4344, 0x00 },
	{ 0x4345, 0x2c }, { 0x4346, 0x00 }, { 0x4347, 0x26 }, { 0x434c, 0x00 },
	{ 0x434d, 0x31 }, { 0x434e, 0x00 }, { 0x434f, 0x2c }, { 0x4350, 0x00 },
	{ 0x4351, 0x0a }, { 0x4354, 0x00 }, { 0x4355, 0x2a }, { 0x4356, 0x00 },
	{ 0x4357, 0x1f }, { 0x435c, 0x00 }, { 0x435d, 0x2f }, { 0x435e, 0x00 },
	{ 0x435f, 0x2a }, { 0x4360, 0x00 }, { 0x4361, 0x0a }, { 0x4600, 0x2a },
	{ 0x4601, 0x30 }, { 0x4920, 0x0a }, { 0x4926, 0x01 }, { 0x4929, 0x01 },
	{ 0x4938, 0x01 }, { 0x4959, 0x15 }, { 0x4a38, 0x0a }, { 0x4a39, 0x05 },
	{ 0x4a3c, 0x0f }, { 0x4a3d, 0x05 }, { 0x4a3e, 0x05 }, { 0x4a40, 0x0f },
	{ 0x4a4a, 0x01 }, { 0x4a4b, 0x01 }, { 0x4a4c, 0x01 }, { 0x4a4d, 0x01 },
	{ 0x4a4e, 0x01 }, { 0x4a4f, 0x01 }, { 0x4a50, 0x01 }, { 0x4a51, 0x01 },
	{ 0x4a76, 0x16 }, { 0x4a77, 0x16 }, { 0x4a78, 0x16 }, { 0x4a79, 0x16 },
	{ 0x4a7a, 0x16 }, { 0x4a7b, 0x16 }, { 0x4a7c, 0x16 }, { 0x4a7d, 0x16 },
	{ 0x555e, 0x01 }, { 0x5563, 0x01 }, { 0x70da, 0x02 },
};

static const struct imx486_reg imx486_mode_2016x1508_regs[] = {
	{ 0x0112, 0x0a }, { 0x0113, 0x0a }, { 0x0114, 0x03 }, { 0x0342, 0x08 },
	{ 0x0343, 0x30 }, { 0x0340, 0x0a }, { 0x0341, 0x6e }, { 0x0344, 0x00 },
	{ 0x0345, 0x00 }, { 0x0346, 0x00 }, { 0x0347, 0x00 }, { 0x0348, 0x0f },
	{ 0x0349, 0xbf }, { 0x034a, 0x0b }, { 0x034b, 0xc7 }, { 0x0220, 0x00 },
	{ 0x0222, 0x01 }, { 0x0900, 0x01 }, { 0x0901, 0x22 }, { 0x0902, 0x00 },
	{ 0x3130, 0x01 }, { 0x034c, 0x07 }, { 0x034d, 0xe0 }, { 0x034e, 0x05 },
	{ 0x034f, 0xe4 }, { 0x0301, 0x06 }, { 0x0303, 0x02 }, { 0x0305, 0x02 },
	{ 0x0306, 0x00 }, { 0x0307, 0x2a }, { 0x030b, 0x01 }, { 0x030d, 0x02 },
	{ 0x030e, 0x00 }, { 0x030f, 0x2a }, { 0x0310, 0x01 }, { 0x0700, 0x01 },
	{ 0x0701, 0x50 }, { 0x0820, 0x07 }, { 0x0821, 0xe0 }, { 0x3100, 0x04 },
	{ 0x7036, 0x02 }, { 0x704e, 0x02 }, { 0x0202, 0x0a }, { 0x0203, 0x64 },
	{ 0x0224, 0x01 }, { 0x0225, 0xf4 }, { 0x0204, 0x00 }, { 0x0205, 0x00 },
	{ 0x020e, 0x01 }, { 0x020f, 0x00 }, { 0x0216, 0x00 }, { 0x0217, 0x00 },
	{ 0x0226, 0x01 }, { 0x0227, 0x00 },
};

static const struct imx486_reg imx486_mode_4032x3016_regs[] = {
	{ 0x0112, 0x0a }, { 0x0113, 0x0a }, { 0x0114, 0x03 }, { 0x0342, 0x10 },
	{ 0x0343, 0x60 }, { 0x0340, 0x0c }, { 0x0341, 0x2a }, { 0x0344, 0x00 },
	{ 0x0345, 0x00 }, { 0x0346, 0x00 }, { 0x0347, 0x00 }, { 0x0348, 0x0f },
	{ 0x0349, 0xbf }, { 0x034a, 0x0b }, { 0x034b, 0xc7 }, { 0x0220, 0x00 },
	{ 0x0222, 0x01 }, { 0x0900, 0x00 }, { 0x0901, 0x11 }, { 0x0902, 0x00 },
	{ 0x3130, 0x01 }, { 0x034c, 0x0f }, { 0x034d, 0xc0 }, { 0x034e, 0x0b },
	{ 0x034f, 0xc8 }, { 0x0301, 0x06 }, { 0x0303, 0x02 }, { 0x0305, 0x02 },
	{ 0x0306, 0x00 }, { 0x0307, 0x62 }, { 0x030b, 0x01 }, { 0x030d, 0x02 },
	{ 0x030e, 0x00 }, { 0x030f, 0x53 }, { 0x0310, 0x01 }, { 0x0700, 0x00 },
	{ 0x0701, 0x48 }, { 0x0820, 0x0f }, { 0x0821, 0x90 }, { 0x3100, 0x04 },
	{ 0x7036, 0x00 }, { 0x704e, 0x00 }, { 0x0202, 0x0c }, { 0x0203, 0x22 },
	{ 0x0224, 0x01 }, { 0x0225, 0xf4 }, { 0x0204, 0x00 }, { 0x0205, 0x00 },
	{ 0x020e, 0x01 }, { 0x020f, 0x00 }, { 0x0216, 0x00 }, { 0x0217, 0x00 },
	{ 0x0226, 0x01 }, { 0x0227, 0x00 },
};

static const struct imx486_mode imx486_modes[] = {
	{
		.width = 2016,
		.height = 1508,
		.hts = 0x0830,
		.vts = 0x0a6e,
		.link_freq_idx = 0,
		.regs = imx486_mode_2016x1508_regs,
		.num_regs = ARRAY_SIZE(imx486_mode_2016x1508_regs),
	},
	{
		.width = 4032,
		.height = 3016,
		.hts = 0x1060,
		.vts = 0x0c2a,
		.link_freq_idx = 1,
		.regs = imx486_mode_4032x3016_regs,
		.num_regs = ARRAY_SIZE(imx486_mode_4032x3016_regs),
	},
};

static const char *const imx486_supply_names[] = { "avdd", "dvdd", "dovdd" };
static const char *const imx486_tpg_menu[] = {
	"Disabled", "Solid Color", "Color Bars", "Fade to Gray", "PN9"
};

struct imx486 {
	struct i2c_client *client;
	struct v4l2_subdev sd;
	struct media_pad pad;
	struct clk *xclk;
	struct gpio_desc *reset_gpio;
	struct regulator_bulk_data supplies[ARRAY_SIZE(imx486_supply_names)];
	struct v4l2_ctrl_handler ctrl_handler;
	struct v4l2_ctrl *link_freq;
	struct v4l2_ctrl *pixel_rate;
	struct v4l2_ctrl *hblank;
	struct v4l2_ctrl *vblank;
	struct v4l2_ctrl *exposure;
	struct v4l2_ctrl *gain;
	struct mutex mutex;
	const struct imx486_mode *cur_mode;
	bool streaming;
};

static inline struct imx486 *to_imx486(struct v4l2_subdev *sd)
{
	return container_of(sd, struct imx486, sd);
}

static int imx486_write_reg(struct i2c_client *client, u16 reg, u8 val)
{
	u8 buf[3] = { reg >> 8, reg & 0xff, val };
	int ret = i2c_master_send(client, buf, 3);
	return (ret == 3) ? 0 : (ret < 0 ? ret : -EIO);
}

static int imx486_write_reg16(struct i2c_client *client, u16 reg, u16 val)
{
	u8 buf[4] = { reg >> 8, reg & 0xff, val >> 8, val & 0xff };
	int ret = i2c_master_send(client, buf, 4);
	return (ret == 4) ? 0 : (ret < 0 ? ret : -EIO);
}

static int imx486_read_reg16(struct i2c_client *client, u16 reg, u16 *val)
{
	u8 rbuf[2] = { reg >> 8, reg & 0xff };
	u8 vbuf[2] = { 0 };
	struct i2c_msg msgs[2] = {
		{ .addr = client->addr, .flags = 0, .len = 2, .buf = rbuf },
		{ .addr = client->addr, .flags = I2C_M_RD, .len = 2, .buf = vbuf },
	};
	int ret = i2c_transfer(client->adapter, msgs, 2);
	if (ret != 2)
		return ret < 0 ? ret : -EIO;
	*val = (vbuf[0] << 8) | vbuf[1];
	return 0;
}

static int imx486_write_regs(struct i2c_client *client,
			     const struct imx486_reg *regs, u32 n)
{
	u32 i;
	int ret;

	for (i = 0; i < n; i++) {
		ret = imx486_write_reg(client, regs[i].addr, regs[i].val);
		if (ret)
			return ret;
	}
	return 0;
}

static int imx486_power_on(struct device *dev)
{
	struct v4l2_subdev *sd = dev_get_drvdata(dev);
	struct imx486 *imx486 = to_imx486(sd);
	int ret;

	ret = regulator_bulk_enable(ARRAY_SIZE(imx486_supply_names),
				    imx486->supplies);
	if (ret)
		return ret;

	ret = clk_prepare_enable(imx486->xclk);
	if (ret) {
		regulator_bulk_disable(ARRAY_SIZE(imx486_supply_names),
				       imx486->supplies);
		return ret;
	}

	gpiod_set_value_cansleep(imx486->reset_gpio, 0);
	usleep_range(5000, 6000);
	return 0;
}

static int imx486_power_off(struct device *dev)
{
	struct v4l2_subdev *sd = dev_get_drvdata(dev);
	struct imx486 *imx486 = to_imx486(sd);

	gpiod_set_value_cansleep(imx486->reset_gpio, 1);
	clk_disable_unprepare(imx486->xclk);
	regulator_bulk_disable(ARRAY_SIZE(imx486_supply_names),
			       imx486->supplies);
	return 0;
}

static int imx486_set_ctrl(struct v4l2_ctrl *ctrl)
{
	struct imx486 *imx486 = container_of(ctrl->handler, struct imx486, ctrl_handler);
	u32 vts;

	if (ctrl->id == V4L2_CID_VBLANK) {
		vts = imx486->cur_mode->height + ctrl->val;
		__v4l2_ctrl_modify_range(imx486->exposure, 4, vts - 4, 1,
					 min_t(s32, imx486->exposure->val, vts - 4));
	}

	if (pm_runtime_get_if_in_use(&imx486->client->dev) == 0)
		return 0;

	switch (ctrl->id) {
	case V4L2_CID_VBLANK:
		vts = imx486->cur_mode->height + ctrl->val;
		imx486_write_reg(imx486->client, IMX486_REG_GROUP_HOLD, 1);
		imx486_write_reg16(imx486->client, IMX486_REG_VTS, vts);
		imx486_write_reg(imx486->client, IMX486_REG_GROUP_HOLD, 0);
		break;
	case V4L2_CID_EXPOSURE:
		imx486_write_reg(imx486->client, IMX486_REG_GROUP_HOLD, 1);
		imx486_write_reg16(imx486->client, IMX486_REG_EXPOSURE, ctrl->val);
		imx486_write_reg(imx486->client, IMX486_REG_GROUP_HOLD, 0);
		break;
	case V4L2_CID_ANALOGUE_GAIN: {
		/* Convert linear gain (100 = 1.00x .. 1600 = 16.00x) to Sony IMX486 reg: 1024 - 102400/gain */
		u32 g = clamp_t(u32, ctrl->val, 100, 1600);
		u16 reg = 1024 - (102400 / g);
		if (reg > 978)
			reg = 978;
		imx486_write_reg(imx486->client, IMX486_REG_GROUP_HOLD, 1);
		imx486_write_reg16(imx486->client, IMX486_REG_ANALOG_GAIN, reg);
		imx486_write_reg(imx486->client, IMX486_REG_GROUP_HOLD, 0);
		break;
	}
	case V4L2_CID_TEST_PATTERN:
		imx486_write_reg16(imx486->client, IMX486_REG_TEST_PATTERN, ctrl->val);
		break;
	}

	pm_runtime_put(&imx486->client->dev);
	return 0;
}

static const struct v4l2_ctrl_ops imx486_ctrl_ops = {
	.s_ctrl = imx486_set_ctrl,
};

static int imx486_enum_mbus_code(struct v4l2_subdev *sd,
				 struct v4l2_subdev_state *sd_state,
				 struct v4l2_subdev_mbus_code_enum *code)
{
	if (code->index > 0)
		return -EINVAL;
	code->code = MEDIA_BUS_FMT_SRGGB10_1X10;
	return 0;
}

static int imx486_enum_frame_size(struct v4l2_subdev *sd,
				  struct v4l2_subdev_state *sd_state,
				  struct v4l2_subdev_frame_size_enum *fse)
{
	if (fse->index >= ARRAY_SIZE(imx486_modes) ||
	    fse->code != MEDIA_BUS_FMT_SRGGB10_1X10)
		return -EINVAL;
	fse->min_width = imx486_modes[fse->index].width;
	fse->max_width = fse->min_width;
	fse->min_height = imx486_modes[fse->index].height;
	fse->max_height = fse->min_height;
	return 0;
}

static void imx486_fill_fmt(const struct imx486_mode *m,
			    struct v4l2_mbus_framefmt *fmt)
{
	fmt->width = m->width;
	fmt->height = m->height;
	fmt->code = MEDIA_BUS_FMT_SRGGB10_1X10;
	fmt->field = V4L2_FIELD_NONE;
	fmt->colorspace = V4L2_COLORSPACE_RAW;
}

static int imx486_get_fmt(struct v4l2_subdev *sd,
			  struct v4l2_subdev_state *sd_state,
			  struct v4l2_subdev_format *fmt)
{
	struct imx486 *imx486 = to_imx486(sd);
	mutex_lock(&imx486->mutex);
	if (fmt->which == V4L2_SUBDEV_FORMAT_TRY)
		fmt->format = *v4l2_subdev_state_get_format(sd_state, fmt->pad);
	else
		imx486_fill_fmt(imx486->cur_mode, &fmt->format);
	mutex_unlock(&imx486->mutex);
	return 0;
}

static int imx486_set_fmt(struct v4l2_subdev *sd,
			  struct v4l2_subdev_state *sd_state,
			  struct v4l2_subdev_format *fmt)
{
	struct imx486 *imx486 = to_imx486(sd);
	const struct imx486_mode *mode;

	mode = v4l2_find_nearest_size(imx486_modes, ARRAY_SIZE(imx486_modes),
				      width, height,
				      fmt->format.width, fmt->format.height);
	imx486_fill_fmt(mode, &fmt->format);

	mutex_lock(&imx486->mutex);
	if (fmt->which == V4L2_SUBDEV_FORMAT_TRY) {
		*v4l2_subdev_state_get_format(sd_state, fmt->pad) = fmt->format;
	} else {
		imx486->cur_mode = mode;
		__v4l2_ctrl_s_ctrl(imx486->link_freq, mode->link_freq_idx);
		__v4l2_ctrl_s_ctrl_int64(imx486->pixel_rate,
					 imx486_link_freqs[mode->link_freq_idx] * 8 / 10);
		__v4l2_ctrl_modify_range(imx486->hblank,
					 mode->hts - mode->width,
					 mode->hts - mode->width, 1,
					 mode->hts - mode->width);
		{
			u32 def_vts = (mode->width == 2016) ? 0x1500 : mode->vts;
			__v4l2_ctrl_modify_range(imx486->vblank,
						 mode->vts - mode->height,
						 0xfff0 - mode->height, 1,
						 def_vts - mode->height);
			__v4l2_ctrl_s_ctrl(imx486->vblank, def_vts - mode->height);
		}
	}
	mutex_unlock(&imx486->mutex);
	return 0;
}

static int imx486_set_stream(struct v4l2_subdev *sd, int enable)
{
	struct imx486 *imx486 = to_imx486(sd);
	int ret = 0;

	mutex_lock(&imx486->mutex);
	if (imx486->streaming == !!enable)
		goto unlock;

	if (enable) {
		ret = pm_runtime_resume_and_get(&imx486->client->dev);
		if (ret < 0)
			goto unlock;

		ret = imx486_write_regs(imx486->client, imx486_init_regs,
					ARRAY_SIZE(imx486_init_regs));
		if (!ret)
			ret = imx486_write_regs(imx486->client,
						imx486->cur_mode->regs,
						imx486->cur_mode->num_regs);
		if (!ret)
			ret = __v4l2_ctrl_handler_setup(&imx486->ctrl_handler);
		if (!ret)
			ret = imx486_write_reg(imx486->client,
					       IMX486_REG_MODE_SELECT,
					       IMX486_MODE_STREAMING);
		if (ret) {
			pm_runtime_put(&imx486->client->dev);
			goto unlock;
		}
	} else {
		imx486_write_reg(imx486->client, IMX486_REG_MODE_SELECT,
				 IMX486_MODE_STANDBY);
		pm_runtime_put(&imx486->client->dev);
	}

	imx486->streaming = !!enable;
unlock:
	mutex_unlock(&imx486->mutex);
	return ret;
}

static const struct v4l2_subdev_video_ops imx486_video_ops = {
	.s_stream = imx486_set_stream,
};

static int imx486_get_selection(struct v4l2_subdev *sd,
				struct v4l2_subdev_state *sd_state,
				struct v4l2_subdev_selection *sel)
{
	switch (sel->target) {
	case V4L2_SEL_TGT_CROP_BOUNDS:
	case V4L2_SEL_TGT_NATIVE_SIZE:
	case V4L2_SEL_TGT_CROP_DEFAULT:
	case V4L2_SEL_TGT_CROP:
		sel->r.left = 0;
		sel->r.top = 0;
		sel->r.width = 4032;
		sel->r.height = 3016;
		return 0;
	default:
		return -EINVAL;
	}
}

static const struct v4l2_subdev_pad_ops imx486_pad_ops = {
	.enum_mbus_code = imx486_enum_mbus_code,
	.enum_frame_size = imx486_enum_frame_size,
	.get_fmt = imx486_get_fmt,
	.set_fmt = imx486_set_fmt,
	.get_selection = imx486_get_selection,
};

static const struct v4l2_subdev_ops imx486_subdev_ops = {
	.video = &imx486_video_ops,
	.pad = &imx486_pad_ops,
};

static int imx486_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct imx486 *imx486;
	u16 chip_id = 0;
	int i, ret;

	imx486 = devm_kzalloc(dev, sizeof(*imx486), GFP_KERNEL);
	if (!imx486)
		return -ENOMEM;

	imx486->client = client;
	imx486->cur_mode = &imx486_modes[0];
	mutex_init(&imx486->mutex);

	imx486->xclk = devm_clk_get(dev, NULL);
	if (IS_ERR(imx486->xclk))
		return dev_err_probe(dev, PTR_ERR(imx486->xclk), "failed to get xclk\n");
	clk_set_rate(imx486->xclk, IMX486_XCLK_FREQ);

	for (i = 0; i < ARRAY_SIZE(imx486_supply_names); i++)
		imx486->supplies[i].supply = imx486_supply_names[i];
	ret = devm_regulator_bulk_get(dev, ARRAY_SIZE(imx486_supply_names),
				      imx486->supplies);
	if (ret)
		return dev_err_probe(dev, ret, "failed to get regulators\n");

	imx486->reset_gpio = devm_gpiod_get_optional(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(imx486->reset_gpio))
		return PTR_ERR(imx486->reset_gpio);

	v4l2_i2c_subdev_init(&imx486->sd, client, &imx486_subdev_ops);

	ret = imx486_power_on(dev);
	if (ret)
		return ret;

	ret = imx486_read_reg16(client, IMX486_REG_CHIP_ID, &chip_id);
	if (ret || chip_id != IMX486_CHIP_ID) {
		dev_err(dev, "IMX486 chip ID mismatch: 0x%04x (ret=%d)\n", chip_id, ret);
		imx486_power_off(dev);
		return ret ? ret : -ENODEV;
	}
	dev_info(dev, "Sony IMX486 detected (chip_id=0x%04x)\n", chip_id);

	struct v4l2_fwnode_device_properties props;

	v4l2_ctrl_handler_init(&imx486->ctrl_handler, 12);
	imx486->link_freq = v4l2_ctrl_new_int_menu(&imx486->ctrl_handler, NULL,
						   V4L2_CID_LINK_FREQ,
						   ARRAY_SIZE(imx486_link_freqs) - 1,
						   0, imx486_link_freqs);
	if (imx486->link_freq)
		imx486->link_freq->flags |= V4L2_CTRL_FLAG_READ_ONLY;
	imx486->pixel_rate = v4l2_ctrl_new_std(&imx486->ctrl_handler, NULL,
					       V4L2_CID_PIXEL_RATE,
					       1, 500000000, 1,
					       imx486_link_freqs[0] * 8 / 10);
	imx486->hblank = v4l2_ctrl_new_std(&imx486->ctrl_handler, NULL,
					   V4L2_CID_HBLANK,
					   imx486_modes[0].hts - imx486_modes[0].width,
					   imx486_modes[0].hts - imx486_modes[0].width, 1,
					   imx486_modes[0].hts - imx486_modes[0].width);
	if (imx486->hblank)
		imx486->hblank->flags |= V4L2_CTRL_FLAG_READ_ONLY;
	imx486->vblank = v4l2_ctrl_new_std(&imx486->ctrl_handler, &imx486_ctrl_ops,
					   V4L2_CID_VBLANK,
					   imx486_modes[0].vts - imx486_modes[0].height,
					   0xfff0 - imx486_modes[0].height, 1,
					   0x1500 - imx486_modes[0].height);
	imx486->exposure = v4l2_ctrl_new_std(&imx486->ctrl_handler, &imx486_ctrl_ops,
					     V4L2_CID_EXPOSURE, 4,
					     imx486_modes[0].vts - 4, 1, 1500);
	imx486->gain = v4l2_ctrl_new_std(&imx486->ctrl_handler, &imx486_ctrl_ops,
					 V4L2_CID_ANALOGUE_GAIN, 100, 1600, 1, 200);
	v4l2_ctrl_new_std_menu_items(&imx486->ctrl_handler, &imx486_ctrl_ops,
				     V4L2_CID_TEST_PATTERN,
				     ARRAY_SIZE(imx486_tpg_menu) - 1, 0, 0,
				     imx486_tpg_menu);
	if (!v4l2_fwnode_device_parse(dev, &props))
		v4l2_ctrl_new_fwnode_properties(&imx486->ctrl_handler,
						&imx486_ctrl_ops, &props);

	imx486->sd.ctrl_handler = &imx486->ctrl_handler;
	if (imx486->ctrl_handler.error) {
		ret = imx486->ctrl_handler.error;
		goto err_ctrl;
	}

	imx486->sd.flags |= V4L2_SUBDEV_FL_HAS_DEVNODE;
	imx486->sd.entity.function = MEDIA_ENT_F_CAM_SENSOR;
	imx486->pad.flags = MEDIA_PAD_FL_SOURCE;
	ret = media_entity_pads_init(&imx486->sd.entity, 1, &imx486->pad);
	if (ret)
		goto err_ctrl;

	pm_runtime_set_active(dev);
	pm_runtime_enable(dev);
	pm_runtime_idle(dev);

	ret = v4l2_async_register_subdev_sensor(&imx486->sd);
	if (ret)
		goto err_entity;

	return 0;

err_entity:
	pm_runtime_disable(dev);
	media_entity_cleanup(&imx486->sd.entity);
err_ctrl:
	v4l2_ctrl_handler_free(&imx486->ctrl_handler);
	imx486_power_off(dev);
	return ret;
}

static void imx486_remove(struct i2c_client *client)
{
	struct v4l2_subdev *sd = i2c_get_clientdata(client);
	struct imx486 *imx486 = to_imx486(sd);

	v4l2_async_unregister_subdev(sd);
	media_entity_cleanup(&sd->entity);
	v4l2_ctrl_handler_free(&imx486->ctrl_handler);
	pm_runtime_disable(&client->dev);
	if (!pm_runtime_status_suspended(&client->dev))
		imx486_power_off(&client->dev);
	pm_runtime_set_suspended(&client->dev);
}

static DEFINE_RUNTIME_DEV_PM_OPS(imx486_pm_ops, imx486_power_off,
				 imx486_power_on, NULL);

static const struct of_device_id imx486_of_match[] = {
	{ .compatible = "sony,imx486" },
	{ }
};
MODULE_DEVICE_TABLE(of, imx486_of_match);

static struct i2c_driver imx486_i2c_driver = {
	.driver = {
		.name = "imx486",
		.of_match_table = imx486_of_match,
		.pm = pm_ptr(&imx486_pm_ops),
	},
	.probe = imx486_probe,
	.remove = imx486_remove,
};
module_i2c_driver(imx486_i2c_driver);

MODULE_DESCRIPTION("Sony IMX486 12MP CMOS Image Sensor Driver");
MODULE_LICENSE("GPL");
