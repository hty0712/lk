/*
 * Copyright (c) 2020 XiaoMi, Inc.
 *
 * Use of this source code is governed by a MIT-style
 * license that can be found in the LICENSE file or at
 * https://opensource.org/licenses/MIT
 *
 * Ported from the official xaga kernel panel driver
 * (drivers/gpu/drm/panel/panel-l16-42-02-0a-dsc-vdo.c) and the stock
 * LK l16_42_02_0a_dsc_vdo_lcm_drv so that LK initializes the panel
 * (DSC vdo 1080x2460) the same way the stock bootloader does.
 *
 * The 5.10 Android kernel panel driver assumes the panel was already
 * initialized by LK (ctx->prepared = true in probe), therefore LK must
 * configure power, ktz8863a bias, reset and the DCS init table, and
 * leave the display running at handoff.
 */

#define LOG_TAG "LCM"

#include <debug.h>
#include <platform.h>
#include <gpio_api.h>
#include <mt_i2c.h>
#include <spmi_common.h>

#include "lcm_drv.h"
#include "lcm_util.h"
#include "ktz8863a_bl_remap.h"

#define LCM_LOGI(string, args...)  dprintf(0, "[LK/"LOG_TAG"]"string, ##args)
#define LCM_LOGD(string, args...)  dprintf(1, "[LK/"LOG_TAG"]"string, ##args)

static LCM_UTIL_FUNCS lcm_util;

#define MDELAY(n)        (lcm_util.mdelay(n))
#define UDELAY(n)        (lcm_util.udelay(n))

#define dsi_set_cmdq_V2(cmd, count, ppara, force_update) \
        lcm_util.dsi_set_cmdq_V2(cmd, count, ppara, force_update)
#define dsi_set_cmdq(pdata, queue_size, force_update) \
        lcm_util.dsi_set_cmdq(pdata, queue_size, force_update)
#define read_reg(cmd)    lcm_util.dsi_dcs_read_lcm_reg(cmd)
#define read_reg_v2(cmd, buffer, buffer_size) \
        lcm_util.dsi_dcs_read_lcm_reg_v2(cmd, buffer, buffer_size)

#define FRAME_WIDTH            (1080)
#define FRAME_HEIGHT           (2460)

#define REGFLAG_DELAY            0xFFFC
#define REGFLAG_UDELAY           0xFFFB
#define REGFLAG_END_OF_TABLE     0xFFFD

#define LCM_DRV_NAME  "l16_42_02_0a_dsc_vdo_lcm_drv"

/* GPIOs used by this panel (see xiaomi-mt6895-xaga-display.dtsi) */
#define GPIO_LCM_RST        41
#define GPIO_LCM_DVDD       118
#define GPIO_LCM_CAM        158
#define GPIO_LCM_LEDEN      215
#define GPIO_LCM_ID1        190
#define GPIO_LCM_ID2        191

/* ktz8863a backlight / bias IC on i2c6 addr 0x11 */
#define KTZ8863A_I2C_ID     6
#define KTZ8863A_I2C_ADDR   0x11

#define KTZ8863A_DISP_BC1           0x02
#define KTZ8863A_DISP_BC2           0x03
#define KTZ8863A_DISP_BB_LSB        0x04
#define KTZ8863A_DISP_BB_MSB        0x05
#define KTZ8863A_DISP_BL_ENABLE     0x08
#define KTZ8863A_DISP_BIAS_CONF1    0x09
#define KTZ8863A_DISP_BIAS_BOOST    0x0c
#define KTZ8863A_DISP_BIAS_VPOS     0x0d
#define KTZ8863A_DISP_BIAS_VNEG     0x0e

/* MT6368 VRF18_AIF (panel vddi 1.8V) enable register */
#define MT6368_PMIC_VRF18_AIF_EN_ADDR   0x1c15

struct LCM_setting_table {
    unsigned int cmd;
    unsigned char count;
    unsigned char para_list[128];
};

static struct LCM_setting_table init_setting_cmd[] = {
    {0xFF, 1, {0x10} },
    {0xFB, 1, {0x01} },
    {0xB0, 1, {0x00} },
    {0xC1, 16, {0x89, 0x28, 0x00, 0x14, 0x02, 0x00, 0x02, 0x0E,
                0x01, 0xE8, 0x00, 0x07, 0x05, 0x0E, 0x05, 0x16} },
    {0xC2, 2, {0x10, 0xF0} },
    {0xE9, 1, {0x01} },
    {0xFF, 1, {0xE0} },
    {0xFB, 1, {0x01} },
    {0x35, 1, {0x82} },
    {0xFF, 1, {0xF0} },
    {0xFB, 1, {0x01} },
    {0x1C, 1, {0x01} },
    {0x33, 1, {0x01} },
    {0x5A, 1, {0x00} },
    {0x9F, 1, {0x0E} },
    {0xFF, 1, {0xD0} },
    {0xFB, 1, {0x01} },
    {0x53, 1, {0x22} },
    {0x54, 1, {0x02} },
    {0xFF, 1, {0xC0} },
    {0xFB, 1, {0x01} },
    {0x9C, 1, {0x11} },
    {0x9D, 1, {0x11} },
    {0xFF, 1, {0x25} },
    {0xFB, 1, {0x01} },
    {0x18, 1, {0x22} },
    {0xFF, 1, {0x10} },
    {0xFB, 1, {0x01} },
    /* ESD Setting */
    {0xFF, 1, {0x27} },
    {0xFB, 1, {0x01} },
    {0x40, 1, {0x20} },
    {0xFF, 1, {0x10} },
    {0xFB, 1, {0x01} },
    {0xC0, 1, {0x03} },
    {0x53, 1, {0x24} },
    {0xFF, 1, {0x10} },
    {0xFB, 1, {0x01} },
    {0x35, 1, {0x00} },
    {0x11, 0, {} },
    {REGFLAG_DELAY, 70, {} },
    {0x29, 0, {} },
    {0xFF, 1, {0x27} },
    {0xFB, 1, {0x01} },
    {0x3F, 1, {0x01} },
    {0x43, 1, {0x08} },
    {0x40, 1, {0x25} },
    {0xFF, 1, {0x10} },
    {0xFB, 1, {0x01} },
    {REGFLAG_END_OF_TABLE, 0x00, {} }
};

static struct LCM_setting_table suspend_setting_cmd[] = {
    {0x28, 0, {} },
    {REGFLAG_DELAY, 20, {} },
    {0x10, 0, {} },
    {REGFLAG_DELAY, 60, {} },
    {REGFLAG_END_OF_TABLE, 0x00, {} }
};

static int g_ktz8863a_bl_level;

static void lcm_set_util_funcs(const LCM_UTIL_FUNCS *util)
{
    memcpy(&lcm_util, util, sizeof(LCM_UTIL_FUNCS));
}

static void push_table(struct LCM_setting_table *table,
        unsigned int count, unsigned char force_update)
{
    unsigned int i;
    unsigned int cmd;

    for (i = 0; i < count; i++) {
        cmd = table[i].cmd;
        switch (cmd) {
        case REGFLAG_DELAY:
            MDELAY(table[i].count);
            break;
        case REGFLAG_UDELAY:
            UDELAY(table[i].count);
            break;
        case REGFLAG_END_OF_TABLE:
            break;
        default:
            dsi_set_cmdq_V2(cmd, table[i].count, table[i].para_list,
                    force_update);
            break;
        }
    }
}

/* ---------------- GPIO helpers ---------------- */

static void lcm_gpio_output(unsigned int gpio, unsigned int value)
{
    mt_set_gpio_mode(gpio, GPIO_MODE_00);
    mt_set_gpio_dir(gpio, GPIO_DIR_OUT);
    mt_set_gpio_out(gpio, value ? GPIO_OUT_ONE : GPIO_OUT_ZERO);
}

static void lcm_set_reset_pin(unsigned int value)
{
    lcm_gpio_output(GPIO_LCM_RST, value);
}

/* ---------------- MT6368 VRF18_AIF (panel vddi) ---------------- */

static int mt6368_vrf18_aif_enable(unsigned char en)
{
    int ret = 0, val = 0;
    struct spmi_device *mt6368_devs;

    mt6368_devs = get_spmi_device(SPMI_MASTER_1, SPMI_SLAVE_5);
    if (!mt6368_devs) {
        LCM_LOGI("[LCM][ERROR]get mt6368_devs err %s\n", __func__);
        return -1;
    }

    ret = spmi_ext_register_writel_field(mt6368_devs,
            MT6368_PMIC_VRF18_AIF_EN_ADDR, en, 0x1, 0);
    LCM_LOGI("[LCM]%s ret=%d en=%d\n", __func__, ret, en);
    ret = spmi_ext_register_readl_field(mt6368_devs,
            MT6368_PMIC_VRF18_AIF_EN_ADDR, (unsigned char *)&val, 0x1, 0);
    LCM_LOGI("[LCM]%s ret=%d val=%d\n", __func__, ret, val);

    return ret;
}

/* ---------------- ktz8863a backlight / bias ---------------- */

static int ktz8863a_write_byte(unsigned char addr, unsigned char value)
{
    unsigned char write_data[2];
    int ret;

    write_data[0] = addr;
    write_data[1] = value;

    ret = mtk_i2c_write(KTZ8863A_I2C_ID, KTZ8863A_I2C_ADDR,
            write_data, 2, NULL);
    if (ret < 0)
        LCM_LOGI("ktz8863a write data fail !!\n");

    return ret;
}

static void ktz8863a_bl_bias_conf(void)
{
    LCM_LOGI("ktz8863a_bl_bias_conf backlight and bias setting\n");

    ktz8863a_write_byte(KTZ8863A_DISP_BC1, 0x30);        /* disable pwm */
    ktz8863a_write_byte(KTZ8863A_DISP_BC2, 0x85);        /* disable dimming */
    ktz8863a_write_byte(KTZ8863A_DISP_BIAS_BOOST, 0x24); /* set LCM_OUT */
    ktz8863a_write_byte(KTZ8863A_DISP_BIAS_VPOS, 0x1e);  /* vsp +5.5V */
    ktz8863a_write_byte(KTZ8863A_DISP_BIAS_VNEG, 0x1e);  /* vsn -5.5V */
}

static void ktz8863a_bias_enable(int enable)
{
    if (enable) {
        /* enable LCD bias VPOS */
        ktz8863a_write_byte(KTZ8863A_DISP_BIAS_CONF1, 0x9c);
        UDELAY(3 * 1000);
        /* enable LCD bias VNEG */
        ktz8863a_write_byte(KTZ8863A_DISP_BIAS_CONF1, 0x9e);
    } else {
        /* disable LCD bias VNEG */
        ktz8863a_write_byte(KTZ8863A_DISP_BIAS_CONF1, 0x9c);
        UDELAY(3 * 1000);
        /* disable LCD bias VPOS */
        ktz8863a_write_byte(KTZ8863A_DISP_BIAS_CONF1, 0x98);
        UDELAY(6 * 1000);
        /* bias supply off */
        ktz8863a_write_byte(KTZ8863A_DISP_BIAS_CONF1, 0x18);
    }
}

static void ktz8863a_brightness_set(unsigned int level)
{
    unsigned int tmp_bl;

    if (level > KTZ8863A_BL_LEVEL_MAX)
        return;
    if ((int)level == g_ktz8863a_bl_level)
        return;

    /*
     * level is in the 0..4095 UI brightness range (same as stock LK and the
     * leds-ktz8863a kernel driver), map it to the 11-bit hardware register
     * value with the same table. Writing the raw level made low levels (e.g.
     * LK default 102) extremely dim.
     */
    tmp_bl = ktz8863a_bl_level_remap[level];

    ktz8863a_write_byte(KTZ8863A_DISP_BB_LSB, tmp_bl & 0x7);
    ktz8863a_write_byte(KTZ8863A_DISP_BB_MSB, (tmp_bl >> 3) & 0xff);

    if (level == 0 && g_ktz8863a_bl_level != 0) {
        ktz8863a_write_byte(KTZ8863A_DISP_BL_ENABLE, 0x00);
        ktz8863a_write_byte(KTZ8863A_DISP_BC2, 0xcd);
        LCM_LOGI("ktz8863a_brightness_set, close\n");
    } else if (level > 0 && g_ktz8863a_bl_level == 0) {
        ktz8863a_write_byte(KTZ8863A_DISP_BL_ENABLE, 0x17);
        ktz8863a_write_byte(KTZ8863A_DISP_BC2, 0xcd);
        LCM_LOGI("ktz8863a_brightness_set, enable level:%d\n", level);
    }

    g_ktz8863a_bl_level = level;
}

/* ---------------- LCM driver callbacks ---------------- */

static unsigned int lcm_compare_id(void *fdt)
{
    unsigned int id1 = 0, id2 = 0;

    LCM_LOGI("%s enter\n", __func__);

    /* module id pins with pull-up: l16 42 02 0a -> id1=0, id2=0 */
    mt_set_gpio_mode(GPIO_LCM_ID1, GPIO_MODE_00);
    mt_set_gpio_dir(GPIO_LCM_ID1, GPIO_DIR_IN);
    mt_set_gpio_pull_enable(GPIO_LCM_ID1, GPIO_PULL_ENABLE);
    mt_set_gpio_pull_select(GPIO_LCM_ID1, GPIO_PULL_UP);

    mt_set_gpio_mode(GPIO_LCM_ID2, GPIO_MODE_00);
    mt_set_gpio_dir(GPIO_LCM_ID2, GPIO_DIR_IN);
    mt_set_gpio_pull_enable(GPIO_LCM_ID2, GPIO_PULL_ENABLE);
    mt_set_gpio_pull_select(GPIO_LCM_ID2, GPIO_PULL_UP);

    id1 = mt_get_gpio_in(GPIO_LCM_ID1);
    id2 = mt_get_gpio_in(GPIO_LCM_ID2);

    LCM_LOGI("[LCM]%s GPIO_PULL_UP, module lcm_id1 = %d,lcm_id2 = %d\n",
            __func__, id1, id2);

    if ((id1 | id2) == 0) {
        LCM_LOGI("[LCM]%s, l16 42 02 0a dsc vdo moudle id compare success\n",
                LCM_DRV_NAME);
        return 1;
    }

    LCM_LOGI("[LCM]%s, l16 42 02 0a dsc vdo moudle compare fail\n",
            LCM_DRV_NAME);
    return 0;
}

static void lcm_get_params(LCM_PARAMS *params)
{
    memset(params, 0, sizeof(LCM_PARAMS));

    params->type = LCM_TYPE_DSI;

    params->width = FRAME_WIDTH;
    params->height = FRAME_HEIGHT;

    params->lcm_if = LCM_INTERFACE_DSI0;

    params->dsi.mode = SYNC_PULSE_VDO_MODE;
    params->dsi.switch_mode = CMD_MODE;
    params->dsi.switch_mode_enable = 0;

    /* DSI */
    params->dsi.LANE_NUM = LCM_FOUR_LANE;
    /* The following defined the format for data coming from LCD engine. */
    params->dsi.data_format.color_order = LCM_COLOR_ORDER_RGB;
    params->dsi.data_format.trans_seq = LCM_DSI_TRANS_SEQ_MSB_FIRST;
    params->dsi.data_format.padding = LCM_DSI_PADDING_ON_LSB;
    params->dsi.data_format.format = LCM_DSI_FORMAT_RGB888;

    /* Highly depends on LCD driver capability. */
    params->dsi.packet_size = 256;
    params->dsi.PS = LCM_PACKED_PS_24BIT_RGB888;

    /* video mode timing: default_mode (60 Hz) of the panel driver */
    params->dsi.vertical_sync_active = 8;
    params->dsi.vertical_backporch = 12;
    params->dsi.vertical_frontporch = 1330;
    params->dsi.vertical_frontporch_for_low_power = 4178;
    params->dsi.vertical_active_line = FRAME_HEIGHT;

    params->dsi.horizontal_sync_active = 10;
    params->dsi.horizontal_backporch = 12;
    params->dsi.horizontal_frontporch = 328;
    params->dsi.horizontal_active_pixel = FRAME_WIDTH;

    params->dsi.ssc_disable = 1;
    params->dsi.cont_clock = 1;

    /* data_rate = PLL_CLOCK x 2 */
    params->dsi.PLL_CLOCK = 550;
    params->dsi.data_rate = 1100;

    params->dsi.clk_lp_per_line_enable = 0;

    /* DSC */
    params->dsi.dsc_enable = 1;
    params->dsi.dsc_params.ver = 17;
    params->dsi.dsc_params.slice_mode = 1;
    params->dsi.dsc_params.rgb_swap = 0;
    params->dsi.dsc_params.dsc_cfg = 34;
    params->dsi.dsc_params.rct_on = 1;
    params->dsi.dsc_params.bit_per_channel = 8;
    params->dsi.dsc_params.dsc_line_buf_depth = 9;
    params->dsi.dsc_params.bp_enable = 1;
    params->dsi.dsc_params.bit_per_pixel = 128;
    params->dsi.dsc_params.pic_height = FRAME_HEIGHT;
    params->dsi.dsc_params.pic_width = FRAME_WIDTH;
    params->dsi.dsc_params.slice_height = 20;
    params->dsi.dsc_params.slice_width = 540;
    params->dsi.dsc_params.chunk_size = 540;
    params->dsi.dsc_params.xmit_delay = 512;
    params->dsi.dsc_params.dec_delay = 526;
    params->dsi.dsc_params.scale_value = 32;
    params->dsi.dsc_params.increment_interval = 488;
    params->dsi.dsc_params.decrement_interval = 7;
    params->dsi.dsc_params.line_bpg_offset = 12;
    params->dsi.dsc_params.nfl_bpg_offset = 1294;
    params->dsi.dsc_params.slice_bpg_offset = 1302;
    params->dsi.dsc_params.initial_offset = 6144;
    params->dsi.dsc_params.final_offset = 4336;
    params->dsi.dsc_params.flatness_minqp = 3;
    params->dsi.dsc_params.flatness_maxqp = 12;
    params->dsi.dsc_params.rc_model_size = 8192;
    params->dsi.dsc_params.rc_edge_factor = 6;
    params->dsi.dsc_params.rc_quant_incr_limit0 = 11;
    params->dsi.dsc_params.rc_quant_incr_limit1 = 11;
    params->dsi.dsc_params.rc_tgt_offset_hi = 3;
    params->dsi.dsc_params.rc_tgt_offset_lo = 3;
}

static void lcm_init_power(void *fdt)
{
    LCM_LOGI("%s + \n", __func__);

    /* reset pin low while powering up */
    lcm_set_reset_pin(0);
    MDELAY(20);

    /* enable VRF18_AIF 1.8V (panel vddi) */
    mt6368_vrf18_aif_enable(1);
    MDELAY(1);

    /* VCAM_LDO_EN */
    lcm_gpio_output(GPIO_LCM_CAM, 1);
    /* DVDD */
    lcm_gpio_output(GPIO_LCM_DVDD, 1);
    MDELAY(1);

    /* LED EN power on */
    lcm_gpio_output(GPIO_LCM_LEDEN, 1);
    UDELAY(200);

    ktz8863a_bl_bias_conf();
    ktz8863a_bias_enable(1);

    LCM_LOGI("%s - \n", __func__);
}

static void lcm_suspend_power(void)
{
}

static void lcm_resume_power(void)
{
}

static void lcm_init(void *fdt)
{
    LCM_LOGI("%s + \n", __func__);

    /* panel reset sequence */
    lcm_set_reset_pin(1);
    MDELAY(10);
    lcm_set_reset_pin(0);
    MDELAY(1);
    lcm_set_reset_pin(1);
    MDELAY(10);

    push_table(init_setting_cmd,
            sizeof(init_setting_cmd) / sizeof(struct LCM_setting_table), 1);

    LCM_LOGI("%s - \n", __func__);
}

static void lcm_suspend(void)
{
    push_table(suspend_setting_cmd,
            sizeof(suspend_setting_cmd) / sizeof(struct LCM_setting_table), 1);
}

static void lcm_resume(void)
{
    lcm_init(NULL);
}

static void lcm_setbacklight(unsigned int level)
{
    ktz8863a_brightness_set(level);
}

static void lcm_update(unsigned int x, unsigned int y,
        unsigned int width, unsigned int height)
{
    unsigned int x0 = x;
    unsigned int y0 = y;
    unsigned int x1 = x0 + width - 1;
    unsigned int y1 = y0 + height - 1;

    unsigned char x0_MSB = ((x0 >> 8) & 0xFF);
    unsigned char x0_LSB = (x0 & 0xFF);
    unsigned char x1_MSB = ((x1 >> 8) & 0xFF);
    unsigned char x1_LSB = (x1 & 0xFF);
    unsigned char y0_MSB = ((y0 >> 8) & 0xFF);
    unsigned char y0_LSB = (y0 & 0xFF);
    unsigned char y1_MSB = ((y1 >> 8) & 0xFF);
    unsigned char y1_LSB = (y1 & 0xFF);

    unsigned int data_array[16];

    data_array[0] = 0x00053902;
    data_array[1] = (x1_MSB << 24) | (x0_LSB << 16) | (x0_MSB << 8) | 0x2a;
    data_array[2] = (x1_LSB);
    dsi_set_cmdq(data_array, 3, 1);

    data_array[0] = 0x00053902;
    data_array[1] = (y1_MSB << 24) | (y0_LSB << 16) | (y0_MSB << 8) | 0x2b;
    data_array[2] = (y1_LSB);
    dsi_set_cmdq(data_array, 3, 1);

    data_array[0] = 0x002c3909;
    dsi_set_cmdq(data_array, 1, 0);
}

LCM_DRIVER l16_42_02_0a_dsc_vdo_lcm_drv = {
    .name = LCM_DRV_NAME,
    .set_util_funcs = lcm_set_util_funcs,
    .get_params = lcm_get_params,
    .init = lcm_init,
    .suspend = lcm_suspend,
    .resume = lcm_resume,
    .compare_id = lcm_compare_id,
    .init_power = lcm_init_power,
    .resume_power = lcm_resume_power,
    .suspend_power = lcm_suspend_power,
    .set_backlight = lcm_setbacklight,
    .update = lcm_update,
};
