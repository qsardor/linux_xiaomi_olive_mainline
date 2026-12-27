// SPDX-License-Identifier: GPL-2.0-only
/*
 * Awinic AW87519 Class-K Audio Amplifier with Integrated Boost Converter
 *
 * Analog-input smart amplifier modelled as an ASoC auxiliary codec
 * (IN -> DRV -> OUT) with pop-free DAPM power sequencing and REGCACHE_NONE.
 *
 * Register map and speaker init sequence verified against Xiaomi Redmi 8
 * (olive / Mi439) stock vendor driver (aw87519_audio.c / aw87519_audio.h)
 * and live I2C dump on bus 2 address 0x58 (CHIPID 0x00 = 0x59).
 */

#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/regmap.h>
#include <sound/soc.h>

#define AW87519_REG_CHIPID		0x00
#define AW87519_REG_SYSCTRL		0x01
#define AW87519_REG_INIT		0x64

#define AW87519_CHIPID			0x59
#define AW87519_INIT_VALUE		0x2c
#define AW87519_SYSCTRL_DISABLE		0x00

struct aw87519 {
	struct device *dev;
	struct regmap *regmap;
	struct gpio_desc *reset_gpio;
	struct mutex lock;
	bool enabled;
};

/* Stock Xiaomi Redmi 8 (olive) Class-K speaker profile */
static const struct reg_sequence aw87519_spk_cfg[] = {
	/* Exact 42-byte vendor/firmware/aw87519_spk.bin from Stock MIUI V12.5.3.0 */
	{ 0x69, 0xb7 },
	{ 0x69, 0xb7 },
	{ 0x01, 0xf0 },
	{ 0x02, 0x09 },
	{ 0x03, 0xe8 },
	{ 0x04, 0x11 },
	{ 0x05, 0x0c },
	{ 0x06, 0x4e },
	{ 0x07, 0x4e },
	{ 0x08, 0x0b },
	{ 0x09, 0x08 },
	{ 0x0a, 0x4b },
	{ 0x60, 0x16 },
	{ 0x61, 0x20 },
	{ 0x62, 0x01 },
	{ 0x63, 0x0b },
	{ 0x64, 0xc5 },
	{ 0x65, 0xa4 },
	{ 0x66, 0x78 },
	{ 0x67, 0xc4 },
	{ 0x68, 0xd0 },
};

static const struct regmap_config aw87519_regmap_config = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = 0x7f,
	.cache_type = REGCACHE_NONE,
};

static int aw87519_hw_on(struct aw87519 *aw)
{
	int ret;

	if (aw->reset_gpio) {
		gpiod_set_value_cansleep(aw->reset_gpio, 0);
		usleep_range(2000, 2500);
		gpiod_set_value_cansleep(aw->reset_gpio, 1);
		usleep_range(2000, 2500);
	}

	ret = regmap_write(aw->regmap, AW87519_REG_INIT, AW87519_INIT_VALUE);
	if (ret)
		dev_warn(aw->dev, "init reg write failed: %d\n", ret);

	return ret;
}

static void aw87519_hw_off(struct aw87519 *aw)
{
	if (aw->enabled)
		regmap_write(aw->regmap, AW87519_REG_SYSCTRL,
			     AW87519_SYSCTRL_DISABLE);

	if (aw->reset_gpio) {
		gpiod_set_value_cansleep(aw->reset_gpio, 0);
		usleep_range(2000, 2500);
	}
	aw->enabled = false;
}

static int aw87519_power_on(struct aw87519 *aw)
{
	int ret;

	ret = aw87519_hw_on(aw);
	if (ret)
		return ret;

	ret = regmap_multi_reg_write(aw->regmap, aw87519_spk_cfg,
				     ARRAY_SIZE(aw87519_spk_cfg));
	if (ret) {
		dev_err(aw->dev, "speaker profile write failed: %d\n", ret);
		aw87519_hw_off(aw);
		return ret;
	}

	aw->enabled = true;
	return 0;
}

static int aw87519_drv_event(struct snd_soc_dapm_widget *w,
			     struct snd_kcontrol *kcontrol, int event)
{
	struct snd_soc_component *comp = snd_soc_dapm_to_component(w->dapm);
	struct aw87519 *aw = snd_soc_component_get_drvdata(comp);
	int ret = 0;

	mutex_lock(&aw->lock);
	switch (event) {
	case SND_SOC_DAPM_PRE_PMU:
		ret = aw87519_power_on(aw);
		break;
	case SND_SOC_DAPM_POST_PMD:
		aw87519_hw_off(aw);
		break;
	default:
		break;
	}
	mutex_unlock(&aw->lock);

	return ret;
}

static const struct snd_soc_dapm_widget aw87519_dapm_widgets[] = {
	SND_SOC_DAPM_INPUT("IN"),
	SND_SOC_DAPM_PGA_E("DRV", SND_SOC_NOPM, 0, 0, NULL, 0,
			   aw87519_drv_event,
			   SND_SOC_DAPM_PRE_PMU | SND_SOC_DAPM_POST_PMD),
	SND_SOC_DAPM_OUTPUT("OUT"),
};

static const struct snd_soc_dapm_route aw87519_dapm_routes[] = {
	{ "DRV", NULL, "IN" },
	{ "OUT", NULL, "DRV" },
};

static const struct snd_soc_component_driver aw87519_component_driver = {
	.dapm_widgets = aw87519_dapm_widgets,
	.num_dapm_widgets = ARRAY_SIZE(aw87519_dapm_widgets),
	.dapm_routes = aw87519_dapm_routes,
	.num_dapm_routes = ARRAY_SIZE(aw87519_dapm_routes),
	.idle_bias_on = 1,
	.use_pmdown_time = 1,
	.endianness = 1,
};

static int aw87519_i2c_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct aw87519 *aw;
	unsigned int chipid = 0;
	int ret, i;

	aw = devm_kzalloc(dev, sizeof(*aw), GFP_KERNEL);
	if (!aw)
		return -ENOMEM;

	aw->dev = dev;
	mutex_init(&aw->lock);

	aw->regmap = devm_regmap_init_i2c(client, &aw87519_regmap_config);
	if (IS_ERR(aw->regmap))
		return dev_err_probe(dev, PTR_ERR(aw->regmap),
				     "failed to init regmap\n");

	aw->reset_gpio = devm_gpiod_get_optional(dev, "reset", GPIOD_OUT_LOW);
	if (IS_ERR(aw->reset_gpio))
		return dev_err_probe(dev, PTR_ERR(aw->reset_gpio),
				     "failed to get reset gpio\n");

	aw87519_hw_on(aw);

	for (i = 0; i < 5; i++) {
		ret = regmap_read(aw->regmap, AW87519_REG_CHIPID, &chipid);
		if (!ret && chipid == AW87519_CHIPID)
			break;
		usleep_range(2000, 2500);
	}

	/* Leave amplifier off until DAPM powers the speaker path */
	aw->enabled = true;
	aw87519_hw_off(aw);

	if (ret || chipid != AW87519_CHIPID)
		return dev_err_probe(dev, ret ? ret : -ENODEV,
				     "unexpected chip id 0x%02x (expected 0x%02x)\n",
				     chipid, AW87519_CHIPID);

	dev_info(dev, "AW87519 smart amplifier detected (chipid 0x%02x)\n",
		 chipid);

	i2c_set_clientdata(client, aw);
	return devm_snd_soc_register_component(dev, &aw87519_component_driver,
					       NULL, 0);
}

static void aw87519_i2c_remove(struct i2c_client *client)
{
	struct aw87519 *aw = i2c_get_clientdata(client);

	if (!aw)
		return;

	mutex_lock(&aw->lock);
	aw87519_hw_off(aw);
	mutex_unlock(&aw->lock);
}

static const struct of_device_id aw87519_of_match[] = {
	{ .compatible = "awinic,aw87519" },
	{ }
};
MODULE_DEVICE_TABLE(of, aw87519_of_match);

static const struct i2c_device_id aw87519_i2c_id[] = {
	{ "aw87519" },
	{ }
};
MODULE_DEVICE_TABLE(i2c, aw87519_i2c_id);

static struct i2c_driver aw87519_i2c_driver = {
	.driver = {
		.name = "aw87519",
		.of_match_table = aw87519_of_match,
	},
	.probe = aw87519_i2c_probe,
	.remove = aw87519_i2c_remove,
	.id_table = aw87519_i2c_id,
};
module_i2c_driver(aw87519_i2c_driver);

MODULE_DESCRIPTION("ASoC Awinic AW87519 smart speaker amplifier driver");
MODULE_LICENSE("GPL");
