#include <linux/backlight.h>
#include <linux/moduleparam.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/regulator/consumer.h>

#include <video/mipi_display.h>

#include <drm/drm_mipi_dsi.h>
#include <drm/drm_modes.h>
#include <drm/drm_panel.h>

/*
 * ВРЕМЕННАЯ ОТЛАДКА (не для апстрима).
 *
 * Панель светится и слушается команд яркости, но изображения нет. Чтобы
 * разделить причины, не гоняя пересборку на каждый вариант, эти три
 * переключателя меняются во время работы через
 * /sys/module/panel_orisetech_otm1284a/parameters/ и вступают в силу при
 * следующем цикле гашения-включения экрана.
 */
static bool skip_reset;
module_param(skip_reset, bool, 0644);
MODULE_PARM_DESC(skip_reset, "не трогать сброс панели");

static bool skip_init;
module_param(skip_init, bool, 0644);
MODULE_PARM_DESC(skip_init, "не отправлять последовательность инициализации");

static bool skip_power;
module_param(skip_power, bool, 0644);
MODULE_PARM_DESC(skip_power, "не трогать GPIO питания матрицы");

struct otm1284a {
	struct drm_panel panel;
	struct mipi_dsi_device *dsi;
	struct gpio_desc *reset_gpio;
	/*
	 * Питание матрицы. В заводском дереве шесть GPIO сверх reset; без них
	 * панель обесточена, и первая же DSI-команда получает -22.
	 * enp/enn разрешают положительное и отрицательное питание, vsp/vsn —
	 * сами эти напряжения (для ЖК обычно около +-5.5 В).
	 */
	struct gpio_desc *enp_gpio;
	struct gpio_desc *enn_gpio;
	struct gpio_desc *vsp_gpio;
	struct gpio_desc *vsn_gpio;
	struct gpio_desc *backlight_en_gpio;

	struct backlight_device *backlight;
	struct regulator_bulk_data supplies[2];
};


static inline struct otm1284a *panel_to_otm1284a(struct drm_panel *panel)
{
	return container_of(panel, struct otm1284a, panel);
}


/*
 * ВРЕМЕННАЯ ДИАГНОСТИКА (не для апстрима).
 *
 * Спрашивает у панели, что она о себе думает. Если чтение проходит, значит
 * двусторонняя связь есть, и мы видим её внутреннее состояние; если нет —
 * канал односторонний, и это само по себе ответ.
 *
 * Регистр 0x0A (get_power_mode) по стандарту DCS:
 *   бит 2 — display on, бит 3 — normal mode, бит 4 — sleep out,
 *   бит 5 — partial mode, бит 7 — booster on.
 * Для работающей панели ожидаем как минимум sleep out и display on,
 * то есть 0x14 в этих битах.
 */
static void otm1284a_report_state(struct otm1284a *ctx, const char *when)
{
	struct mipi_dsi_device *dsi = ctx->dsi;
	struct device *dev = &dsi->dev;
	u8 mode = 0, diag_res = 0, id[3] = {0};
	int r1, r2, r3;

	r1 = mipi_dsi_dcs_get_power_mode(dsi, &mode);
	r2 = mipi_dsi_dcs_read(dsi, MIPI_DCS_GET_DIAGNOSTIC_RESULT,
			       &diag_res, sizeof(diag_res));
	r3 = mipi_dsi_dcs_read(dsi, MIPI_DCS_GET_DISPLAY_ID, id, sizeof(id));

	if (r1 < 0 && r2 < 0 && r3 < 0) {
		dev_info(dev, "СОСТОЯНИЕ (%s): панель не отвечает на чтение (%d/%d/%d) — канал односторонний\n",
			 when, r1, r2, r3);
		return;
	}

	dev_info(dev, "СОСТОЯНИЕ (%s): power_mode=0x%02x [sleep_out=%d display_on=%d normal=%d booster=%d] diag=0x%02x id=%02x%02x%02x\n",
		 when, mode,
		 !!(mode & BIT(4)), !!(mode & BIT(2)),
		 !!(mode & BIT(3)), !!(mode & BIT(7)),
		 diag_res, id[0], id[1], id[2]);
}

static int otm1284a_prepare(struct drm_panel *panel)
{
	struct otm1284a *ctx = panel_to_otm1284a(panel);
	struct mipi_dsi_device *dsi = ctx->dsi;
	int ret;

	ret = regulator_bulk_enable(ARRAY_SIZE(ctx->supplies), ctx->supplies);
	if (ret < 0) {
		dev_err(&ctx->dsi->dev, "failed to enable regulators: %d\n", ret);
		return ret;
	}

	/*
	 * Порядок для двухполярного питания: сначала положительное, затем
	 * отрицательное. НЕИЗВЕСТНО, требует ли обвязка именно такого порядка
	 * и таких задержек — значения выбраны с запасом.
	 */
	if (!skip_power) {
		gpiod_set_value_cansleep(ctx->enp_gpio, 1);
		gpiod_set_value_cansleep(ctx->vsp_gpio, 1);
		usleep_range(10000, 11000);
		gpiod_set_value_cansleep(ctx->enn_gpio, 1);
		gpiod_set_value_cansleep(ctx->vsn_gpio, 1);
		usleep_range(10000, 11000);
	}

	/*
	 * Заводская последовательность: high 5 мс -> low 2 мс -> high 10 мс.
	 * В device tree reset объявлен как GPIO_ACTIVE_LOW, поэтому логическая
	 * единица означает УДЕРЖАНИЕ сброса. Отсюда 0 -> 1 -> 0, а не наоборот:
	 * прежний код держал панель в сбросе всё время.
	 */
	if (!skip_reset) {
		gpiod_set_value_cansleep(ctx->reset_gpio, 0);
		usleep_range(5000, 6000);
		gpiod_set_value_cansleep(ctx->reset_gpio, 1);
		usleep_range(2000, 3000);
		gpiod_set_value_cansleep(ctx->reset_gpio, 0);
		usleep_range(10000, 11000);
	}

	otm1284a_report_state(ctx, "после сброса, до инициализации");

	if (skip_init) {
		dev_info(&dsi->dev, "инициализация пропущена (skip_init=1)\n");
		gpiod_set_value_cansleep(ctx->backlight_en_gpio, 1);
		return 0;
	}

	mipi_dsi_generic_write_seq(dsi, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0xff, 0x12, 0x84, 0x01);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x80);
	mipi_dsi_generic_write_seq(dsi, 0xff, 0x12, 0x84);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x91);
	mipi_dsi_generic_write_seq(dsi, 0xb0, 0x92);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x80);
	mipi_dsi_generic_write_seq(dsi, 0xc0, 0x00, 0x64, 0x00, 0x0f, 0x11, 0x00, 0x64, 0x0f, 0x11);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x90);
	mipi_dsi_generic_write_seq(dsi, 0xc0, 0x00, 0x5c, 0x00, 0x01, 0x00, 0x04);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xa4);
	mipi_dsi_generic_write_seq(dsi, 0xc0, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xb3);
	mipi_dsi_generic_write_seq(dsi, 0xc0, 0x00, 0x55);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x81);
	mipi_dsi_generic_write_seq(dsi, 0xc1, 0x55);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x90);
	mipi_dsi_generic_write_seq(dsi, 0xf5, 0x02, 0x11, 0x02, 0x15);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x90);
	mipi_dsi_generic_write_seq(dsi, 0xc5, 0x50);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x94);
	mipi_dsi_generic_write_seq(dsi, 0xc5, 0x66);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xb2);
	mipi_dsi_generic_write_seq(dsi, 0xf5, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xb4);
	mipi_dsi_generic_write_seq(dsi, 0xf5, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xb6);
	mipi_dsi_generic_write_seq(dsi, 0xf5, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xb8);
	mipi_dsi_generic_write_seq(dsi, 0xf5, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x94);
	mipi_dsi_generic_write_seq(dsi, 0xf5, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xd2);
	mipi_dsi_generic_write_seq(dsi, 0xf5, 0x06, 0x15);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xb4);
	mipi_dsi_generic_write_seq(dsi, 0xc5, 0xcc);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xa0);
	mipi_dsi_generic_write_seq(dsi, 0xc4, 0x05, 0x10, 0x06, 0x02, 0x05, 0x15, 0x10, 0x05, 0x10, 0x07, 0x02, 0x05, 0x15, 0x10);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xb0);
	mipi_dsi_generic_write_seq(dsi, 0xc4, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x91);
	mipi_dsi_generic_write_seq(dsi, 0xc5, 0x19, 0x52);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0xd8, 0xbc, 0xbc);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xb3);
	mipi_dsi_generic_write_seq(dsi, 0xc5, 0x84);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xbb);
	mipi_dsi_generic_write_seq(dsi, 0xc5, 0x8a);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x82);
	mipi_dsi_generic_write_seq(dsi, 0xc4, 0x0a);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xb2);
	mipi_dsi_generic_write_seq(dsi, 0xc5, 0x40);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x81);
	mipi_dsi_generic_write_seq(dsi, 0xc4, 0x82, 0x0a);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xc6);
	mipi_dsi_generic_write_seq(dsi, 0xb0, 0x03);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xc2);
	mipi_dsi_generic_write_seq(dsi, 0xf5, 0x40);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xc3);
	mipi_dsi_generic_write_seq(dsi, 0xf5, 0x85);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0xe1, 0x00, 0x09, 0x10, 0x1b, 0x27, 0x36, 0x38, 0x68, 0x59, 0x78, 0x8b, 0x76, 0x85, 0x5d, 0x55, 0x47, 0x35, 0x20, 0x10, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0xe2, 0x00, 0x09, 0x10, 0x1b, 0x27, 0x36, 0x38, 0x68, 0x59, 0x78, 0x8b, 0x76, 0x85, 0x5d, 0x55, 0x47, 0x35, 0x20, 0x10, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x80);
	mipi_dsi_generic_write_seq(dsi, 0xcb, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x90);
	mipi_dsi_generic_write_seq(dsi, 0xcb, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xa0);
	mipi_dsi_generic_write_seq(dsi, 0xcb, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xb0);
	mipi_dsi_generic_write_seq(dsi, 0xcb, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xc0);
	mipi_dsi_generic_write_seq(dsi, 0xcb, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xd0);
	mipi_dsi_generic_write_seq(dsi, 0xcb, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xe0);
	mipi_dsi_generic_write_seq(dsi, 0xcb, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x05);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xf0);
	mipi_dsi_generic_write_seq(dsi, 0xcb, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x80);
	mipi_dsi_generic_write_seq(dsi, 0xcc, 0x0a, 0x0c, 0x0e, 0x10, 0x02, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x90);
	mipi_dsi_generic_write_seq(dsi, 0xcc, 0x00, 0x00, 0x00, 0x00, 0x00, 0x2e, 0x2d, 0x09, 0x0b, 0x0d, 0x0f, 0x01, 0x03, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xa0);
	mipi_dsi_generic_write_seq(dsi, 0xcc, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x2e, 0x2d);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xb0);
	mipi_dsi_generic_write_seq(dsi, 0xcc, 0x0f, 0x0d, 0x0b, 0x09, 0x03, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xc0);
	mipi_dsi_generic_write_seq(dsi, 0xcc, 0x00, 0x00, 0x00, 0x00, 0x00, 0x2d, 0x2e, 0x10, 0x0e, 0x0c, 0x0a, 0x04, 0x02, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xd0);
	mipi_dsi_generic_write_seq(dsi, 0xcc, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x2d, 0x2e);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x80);
	mipi_dsi_generic_write_seq(dsi, 0xce, 0x8d, 0x03, 0x00, 0x8c, 0x03, 0x00, 0x8b, 0x03, 0x00, 0x8a, 0x03, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x90);
	mipi_dsi_generic_write_seq(dsi, 0xce, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xa0);
	mipi_dsi_generic_write_seq(dsi, 0xce, 0x38, 0x0b, 0x85, 0x00, 0x8d, 0x00, 0x00, 0x38, 0x0a, 0x85, 0x01, 0x8d, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xb0);
	mipi_dsi_generic_write_seq(dsi, 0xce, 0x38, 0x09, 0x85, 0x02, 0x8d, 0x00, 0x00, 0x38, 0x08, 0x85, 0x03, 0x8d, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xc0);
	mipi_dsi_generic_write_seq(dsi, 0xce, 0x38, 0x07, 0x85, 0x04, 0x8d, 0x00, 0x00, 0x38, 0x06, 0x85, 0x05, 0x8d, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xd0);
	mipi_dsi_generic_write_seq(dsi, 0xce, 0x38, 0x05, 0x85, 0x06, 0x8d, 0x00, 0x00, 0x38, 0x04, 0x85, 0x07, 0x8d, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x80);
	mipi_dsi_generic_write_seq(dsi, 0xcf, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x90);
	mipi_dsi_generic_write_seq(dsi, 0xcf, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xa0);
	mipi_dsi_generic_write_seq(dsi, 0xcf, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xb0);
	mipi_dsi_generic_write_seq(dsi, 0xcf, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xc0);
	mipi_dsi_generic_write_seq(dsi, 0xcf, 0x01, 0x01, 0x20, 0x20, 0x00, 0x00, 0x01, 0x01, 0x00, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xb5);
	mipi_dsi_generic_write_seq(dsi, 0xc5, 0x33, 0xf1, 0xff, 0x33, 0xf1, 0xff);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xf6);
	mipi_dsi_generic_write_seq(dsi, 0x90, 0x1a);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xb1);
	mipi_dsi_generic_write_seq(dsi, 0xc6, 0x05);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xa0);
	mipi_dsi_generic_write_seq(dsi, 0xd6, 0x01, 0x00, 0x01, 0x00, 0x01, 0x53, 0x01, 0xa6, 0x01, 0xa6, 0x01, 0xa6);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xb0);
	mipi_dsi_generic_write_seq(dsi, 0xd6, 0x01, 0xa6, 0x01, 0xa6, 0x01, 0xa6, 0x01, 0xa6, 0x01, 0xa6, 0x01, 0xa6);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xc0);
	mipi_dsi_generic_write_seq(dsi, 0xd6, 0x37, 0x11, 0x00, 0x6f, 0x11, 0x6f, 0x6f, 0x11, 0x6f, 0x6f, 0x11, 0x6f);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xd0);
	mipi_dsi_generic_write_seq(dsi, 0xd6, 0x6f, 0x11, 0x6f, 0x6f, 0x11, 0x6f);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xe0);
	mipi_dsi_generic_write_seq(dsi, 0xd6, 0x37, 0x11, 0x33, 0x37, 0x11, 0x37, 0x37, 0x11, 0x37, 0x37, 0x11, 0x37);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0xf0);
	mipi_dsi_generic_write_seq(dsi, 0xd6, 0x37, 0x11, 0x37, 0x37, 0x11, 0x37);
	mipi_dsi_generic_write_seq(dsi, 0x81, 0x81);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0xff, 0xff, 0xff, 0xff);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x35, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x80, 0x80, 0x50);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x00);
	/* Команда 141 (0x51 00) штатно выставляет яркость по DSI в ноль — так и задумано
	 * производителем, светом управляет внешний контроллер подсветки. Чёрный экран до
	 * подъёма внешней подсветки — ожидаемое поведение.
	 */
	mipi_dsi_generic_write_seq(dsi, 0x51, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x53, 0x24);
	mipi_dsi_generic_write_seq(dsi, 0x00, 0x00);
	mipi_dsi_generic_write_seq(dsi, 0x55, 0x03);

	/* 146: DCS exit sleep mode */
	mipi_dsi_dcs_exit_sleep_mode(dsi);
	msleep(120);

	/* 147: DCS set display on */
	mipi_dsi_dcs_set_display_on(dsi);

	otm1284a_report_state(ctx, "после всей последовательности");

	/* Разрешение подсветки — после того, как матрица уже выводит */
	gpiod_set_value_cansleep(ctx->backlight_en_gpio, 1);

	dev_info(&dsi->dev, "prepare() завершён успешно: 145 команд + sleep_out + display_on\n");

	return 0;
}

static int otm1284a_unprepare(struct drm_panel *panel)
{
	struct otm1284a *ctx = panel_to_otm1284a(panel);

	mipi_dsi_dcs_set_display_off(ctx->dsi);
	msleep(50);
	mipi_dsi_dcs_enter_sleep_mode(ctx->dsi);
	msleep(120);

	gpiod_set_value_cansleep(ctx->backlight_en_gpio, 0);
	gpiod_set_value_cansleep(ctx->reset_gpio, 1);

	/* Обратный порядок: сначала отрицательное питание, затем положительное */
	gpiod_set_value_cansleep(ctx->vsn_gpio, 0);
	gpiod_set_value_cansleep(ctx->enn_gpio, 0);
	usleep_range(5000, 6000);
	gpiod_set_value_cansleep(ctx->vsp_gpio, 0);
	gpiod_set_value_cansleep(ctx->enp_gpio, 0);

	regulator_bulk_disable(ARRAY_SIZE(ctx->supplies), ctx->supplies);

	return 0;
}

static const struct drm_display_mode otm1284a_mode = {
	/* 1080 x 1322 x 60 Гц */
	.clock = 85665,

	.hdisplay    = 720,
	.hsync_start = 720 + 172,        /* + front porch  = 892  */
	.hsync_end   = 720 + 172 + 16,   /* + pulse width  = 908  */
	.htotal      = 720 + 172 + 16 + 172,  /* + back porch = 1080 */

	.vdisplay    = 1280,
	.vsync_start = 1280 + 20,        /* + front porch  = 1300 */
	.vsync_end   = 1280 + 20 + 2,    /* + pulse width  = 1302 */
	.vtotal      = 1280 + 20 + 2 + 20,    /* + back porch = 1322 */

	.width_mm  = 0, /* НЕИЗВЕСТНО: физические размеры в заводском дереве не заданы */
	.height_mm = 0, /* НЕИЗВЕСТНО */
};

static int otm1284a_get_modes(struct drm_panel *panel,
			      struct drm_connector *connector)
{
	struct drm_display_mode *mode;

	mode = drm_mode_duplicate(connector->dev, &otm1284a_mode);
	if (!mode) {
		dev_err(panel->dev, "failed to add mode %ux%u@%u\n",
			otm1284a_mode.hdisplay, otm1284a_mode.vdisplay,
			drm_mode_vrefresh(&otm1284a_mode));
		return -ENOMEM;
	}

	drm_mode_set_name(mode);

	mode->type = DRM_MODE_TYPE_DRIVER | DRM_MODE_TYPE_PREFERRED;
	drm_mode_probed_add(connector, mode);

	connector->display_info.width_mm = 0;
	connector->display_info.height_mm = 0;

	return 1;
}

static const struct drm_panel_funcs otm1284a_drm_funcs = {
	.prepare = otm1284a_prepare,
	.unprepare = otm1284a_unprepare,
	.get_modes = otm1284a_get_modes,
};


/*
 * Яркость задаётся по DSI командой 0x51, а не ШИМ: заводское
 * qcom,mdss-dsi-bl-pmic-control-type = "bl_ctrl_dcs", диапазон 1..255.
 * Без регистрации устройства подсветки система не может поднять яркость
 * после старта, и экран остаётся тёмным — команда 141 в последовательности
 * инициализации штатно выставляет ноль.
 */
static int otm1284a_bl_update(struct backlight_device *bl)
{
	struct otm1284a *ctx = bl_get_data(bl);
	u16 brightness = backlight_get_brightness(bl);

	if (!ctx->panel.enabled)
		return 0;

	return mipi_dsi_dcs_set_display_brightness(ctx->dsi, brightness);
}

static const struct backlight_ops otm1284a_bl_ops = {
	.update_status = otm1284a_bl_update,
};

static int otm1284a_probe(struct mipi_dsi_device *dsi)
{
	struct device *dev = &dsi->dev;
	struct otm1284a *ctx;
	int ret;

	ctx = devm_kzalloc(dev, sizeof(*ctx), GFP_KERNEL);
	if (!ctx)
		return -ENOMEM;

	/* НЕИЗВЕСТНО: имена и напряжения регуляторов требуют проверки */
	ctx->supplies[0].supply = "vdd";
	ctx->supplies[1].supply = "vddio";
	ret = devm_regulator_bulk_get(dev, ARRAY_SIZE(ctx->supplies),
				      ctx->supplies);
	if (ret < 0) {
		dev_err(dev, "failed to get regulators: %d\n", ret);
		return ret;
	}

	ctx->reset_gpio = devm_gpiod_get_optional(dev, "reset", GPIOD_ASIS);
	if (IS_ERR(ctx->reset_gpio)) {
		ret = PTR_ERR(ctx->reset_gpio);
		dev_err(dev, "cannot get reset gpio: %d\n", ret);
		return ret;
	}

	/*
	 * ВАЖНО: GPIOD_ASIS, а не GPIOD_OUT_*. Флаги OUT_LOW/OUT_HIGH выставляют
	 * ножку немедленно при запросе, то есть ещё в probe — и мы обесточивали
	 * матрицу и удерживали сброс задолго до prepare(). Панель гасла раньше,
	 * чем начиналась любая проверяемая логика.
	 * Состоянием управляет только prepare()/unprepare().
	 */
	ctx->enp_gpio = devm_gpiod_get_optional(dev, "enp", GPIOD_ASIS);
	if (IS_ERR(ctx->enp_gpio))
		return dev_err_probe(dev, PTR_ERR(ctx->enp_gpio), "enp gpio\n");
	ctx->enn_gpio = devm_gpiod_get_optional(dev, "enn", GPIOD_ASIS);
	if (IS_ERR(ctx->enn_gpio))
		return dev_err_probe(dev, PTR_ERR(ctx->enn_gpio), "enn gpio\n");
	ctx->vsp_gpio = devm_gpiod_get_optional(dev, "vsp", GPIOD_ASIS);
	if (IS_ERR(ctx->vsp_gpio))
		return dev_err_probe(dev, PTR_ERR(ctx->vsp_gpio), "vsp gpio\n");
	ctx->vsn_gpio = devm_gpiod_get_optional(dev, "vsn", GPIOD_ASIS);
	if (IS_ERR(ctx->vsn_gpio))
		return dev_err_probe(dev, PTR_ERR(ctx->vsn_gpio), "vsn gpio\n");
	ctx->backlight_en_gpio = devm_gpiod_get_optional(dev, "backlight-en",
							 GPIOD_ASIS);
	if (IS_ERR(ctx->backlight_en_gpio))
		return dev_err_probe(dev, PTR_ERR(ctx->backlight_en_gpio),
				     "backlight-en gpio\n");

	mipi_dsi_set_drvdata(dsi, ctx);

	ctx->dsi = dsi;

	drm_panel_init(&ctx->panel, dev, &otm1284a_drm_funcs,
		       DRM_MODE_CONNECTOR_DSI);

	/*
	 * Без этого prepare() панели вызывается РАНЬШЕ, чем запитывается хост
	 * DSI, и любая команда получает -EINVAL:
	 *   dsi_host_transfer(): if (!msg || !msm_host->power_on) return -EINVAL;
	 * Признак требует, чтобы предыдущий мост в цепочке подготовился первым.
	 * Так же поступает родственный драйвер panel-wingtech-ebbg-otm1285a.c
	 * из каталога msm8916-generated.
	 */
	ctx->panel.prepare_prev_first = true;

	{
		struct backlight_properties props = {
			.type = BACKLIGHT_RAW,
			.scale = BACKLIGHT_SCALE_NON_LINEAR,
			.brightness = 128,
			.max_brightness = 255,	/* заводское bl-max-level */
		};

		ctx->backlight = devm_backlight_device_register(dev,
				dev_name(dev), dev, ctx, &otm1284a_bl_ops, &props);
		if (IS_ERR(ctx->backlight))
			return dev_err_probe(dev, PTR_ERR(ctx->backlight),
					     "failed to register backlight\n");
		ctx->panel.backlight = ctx->backlight;
	}

	drm_panel_add(&ctx->panel);

	dsi->lanes = 4;
	dsi->format = MIPI_DSI_FMT_RGB888;
	/*
	 * BURST — заводское qcom,mdss-dsi-traffic-mode = "burst_mode".
	 * HSE   — заводское qcom,mdss-dsi-h-sync-pulse = 1. В msm-хосте именно
	 *         MIPI_DSI_MODE_VIDEO_HSE выставляет регистровый бит
	 *         DSI_VID_CFG0_PULSE_MODE_HSA_HE (dsi_host.c:814), который и есть
	 *         downstream-овский pulse_mode_hsa_he. Флаг SYNC_PULSE тут НЕ подходит:
	 *         он проверяется через else-if после BURST (dsi_host.c:749-751) и при
	 *         включённом BURST не сработает вовсе.
	 */
	/*
	 * Один в один с panel-asus-z00l-otm1284a.c из msm8916-generated — это
	 * ТОТ ЖЕ контроллер OTM1284A на той же платформе, и его первые четыре
	 * команды совпадают с нашими байт в байт.
	 *
	 * Ранее не хватало NO_EOT_PACKET и CLOCK_NON_CONTINUOUS. Оба относятся
	 * к высокоскоростному тракту и не влияют на низкоскоростные команды —
	 * что и объясняет наблюдавшуюся картину: команды доходили и панель
	 * рапортовала готовность, а видео до матрицы не добиралось.
	 */
	dsi->mode_flags = MIPI_DSI_MODE_VIDEO | MIPI_DSI_MODE_VIDEO_BURST |
			  MIPI_DSI_MODE_VIDEO_HSE | MIPI_DSI_MODE_NO_EOT_PACKET |
			  MIPI_DSI_CLOCK_NON_CONTINUOUS | MIPI_DSI_MODE_LPM;

	ret = mipi_dsi_attach(dsi);
	if (ret < 0) {
		drm_panel_remove(&ctx->panel);
		return ret;
	}

	return 0;
}

static void otm1284a_remove(struct mipi_dsi_device *dsi)
{
	struct otm1284a *ctx = mipi_dsi_get_drvdata(dsi);

	mipi_dsi_detach(dsi);
	drm_panel_remove(&ctx->panel);
}

static const struct of_device_id otm1284a_of_match[] = {
	{ .compatible = "orisetech,otm1284a" },
	{ }
};
MODULE_DEVICE_TABLE(of, otm1284a_of_match);

static struct mipi_dsi_driver otm1284a_driver = {
	.probe = otm1284a_probe,
	.remove = otm1284a_remove,
	.driver = {
		.name = "panel-orisetech-otm1284a",
		.of_match_table = otm1284a_of_match,
	},
};
module_mipi_dsi_driver(otm1284a_driver);

MODULE_AUTHOR("Antigravity <antigravity@google.com>");
MODULE_DESCRIPTION("DRM driver for Orise Technology OTM1284A MIPI DSI panel");
MODULE_LICENSE("GPL v2");
