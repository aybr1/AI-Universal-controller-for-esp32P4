#include "board.h"

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/ledc.h"
#include "driver/sdmmc_host.h"
#include "esp_check.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_st7701.h"
#include "esp_lcd_touch_gt911.h"
#include "esp_ldo_regulator.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_vfs_fat.h"
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#include "sdmmc_cmd.h"
#include "wear_levelling.h"

static const char *TAG = "board";
extern const char board_agent_text[] asm("_binary_AGENT_BOARD_md_start");
extern const char board_manifest_text[] asm("_binary_resource_manifest_json_start");

const char *board_agent_instructions(void)
{
    return board_agent_text;
}

const char *board_resource_manifest(void)
{
    return board_manifest_text;
}

static esp_lcd_panel_handle_t s_panel;
static esp_lcd_touch_handle_t s_touch;
static i2c_master_bus_handle_t s_i2c;
static lv_display_t *s_display;
static sdmmc_card_t *s_sdcard;
static sd_pwr_ctrl_handle_t s_sd_power;
static bool s_internal_mounted;

static const board_pin_resource_t s_pin_resources[] = {
    {20, "JP1-10", BOARD_PIN_DIGITAL | BOARD_PIN_PWM | BOARD_PIN_ADC, 0, 4, 1},
    {26, "RS485-R", BOARD_PIN_UART, -1, -1, -1},
    {27, "JP1-12 / RS485-T", BOARD_PIN_DIGITAL | BOARD_PIN_UART, -1, -1, -1},
    {28, "JP1-17", BOARD_PIN_DIGITAL | BOARD_PIN_PWM, -1, -1, 2},
    {29, "JP1-14", BOARD_PIN_DIGITAL | BOARD_PIN_PWM, -1, -1, 3},
    {34, "JP1-15", BOARD_PIN_DIGITAL | BOARD_PIN_PWM, -1, -1, 4},
    {49, "JP1-11", BOARD_PIN_DIGITAL | BOARD_PIN_PWM | BOARD_PIN_ADC, 1, 0, 5},
    {50, "JP1-9", BOARD_PIN_DIGITAL | BOARD_PIN_PWM | BOARD_PIN_ADC, 1, 1, 6},
    {51, "JP1-7", BOARD_PIN_DIGITAL | BOARD_PIN_PWM | BOARD_PIN_ADC, 1, 2, 7},
    {52, "JP1-5", BOARD_PIN_DIGITAL | BOARD_PIN_ADC, 1, 3, -1},
};

static const board_peripheral_pins_t s_peripheral_pins = {
    .i2c_sda = 20,
    .i2c_scl = 28,
    .spi_sck = 34,
    .spi_mosi = 29,
    .spi_miso = 28,
};

static const board_uart_config_t s_uart_config = {
    .port = UART_NUM_1,
    .tx = 27,
    .rx = 26,
    .mode = UART_MODE_RS485_HALF_DUPLEX,
};

const board_pin_resource_t *board_pin_resources(size_t *count)
{
    *count = sizeof(s_pin_resources) / sizeof(s_pin_resources[0]);
    return s_pin_resources;
}

const board_pin_resource_t *board_pin_resource(int pin)
{
    for (size_t i = 0; i < sizeof(s_pin_resources) / sizeof(s_pin_resources[0]); ++i) {
        if (s_pin_resources[i].pin == pin) {
            return &s_pin_resources[i];
        }
    }
    return NULL;
}

const board_peripheral_pins_t *board_peripheral_pins(void)
{
    return &s_peripheral_pins;
}

const board_uart_config_t *board_uart_config(void)
{
    return &s_uart_config;
}

static const st7701_lcd_init_cmd_t s_lcd_init_cmds[] = {
    {0xFF, (uint8_t[]){0x77, 0x01, 0x00, 0x00, 0x13}, 5, 0},
    {0xEF, (uint8_t[]){0x08}, 1, 0},
    {0xFF, (uint8_t[]){0x77, 0x01, 0x00, 0x00, 0x10}, 5, 0},
    {0xC0, (uint8_t[]){0x63, 0x00}, 2, 0},
    {0xC1, (uint8_t[]){0x0D, 0x02}, 2, 0},
    {0xC2, (uint8_t[]){0x10, 0x08}, 2, 0},
    {0xCC, (uint8_t[]){0x10}, 1, 0},
    {0xB0, (uint8_t[]){0x80, 0x09, 0x53, 0x0C, 0xD0, 0x07, 0x0C, 0x09, 0x09, 0x28, 0x06, 0xD4, 0x13, 0x69, 0x2B, 0x71}, 16, 0},
    {0xB1, (uint8_t[]){0x80, 0x94, 0x5A, 0x10, 0xD3, 0x06, 0x0A, 0x08, 0x08, 0x25, 0x03, 0xD3, 0x12, 0x66, 0x6A, 0x0D}, 16, 0},
    {0xFF, (uint8_t[]){0x77, 0x01, 0x00, 0x00, 0x11}, 5, 0},
    {0xB0, (uint8_t[]){0x5D}, 1, 0},
    {0xB1, (uint8_t[]){0x58}, 1, 0},
    {0xB2, (uint8_t[]){0x87}, 1, 0},
    {0xB3, (uint8_t[]){0x80}, 1, 0},
    {0xB5, (uint8_t[]){0x4E}, 1, 0},
    {0xB7, (uint8_t[]){0x85}, 1, 0},
    {0xB8, (uint8_t[]){0x21}, 1, 0},
    {0xB9, (uint8_t[]){0x10, 0x1F}, 2, 0},
    {0xBB, (uint8_t[]){0x03}, 1, 0},
    {0xBC, (uint8_t[]){0x00}, 1, 0},
    {0xC1, (uint8_t[]){0x78}, 1, 0},
    {0xC2, (uint8_t[]){0x78}, 1, 0},
    {0xD0, (uint8_t[]){0x88}, 1, 0},
    {0xE0, (uint8_t[]){0x00, 0x3A, 0x02}, 3, 0},
    {0xE1, (uint8_t[]){0x04, 0xA0, 0x00, 0xA0, 0x05, 0xA0, 0x00, 0xA0, 0x00, 0x40, 0x40}, 11, 0},
    {0xE2, (uint8_t[]){0x30, 0x00, 0x40, 0x40, 0x32, 0xA0, 0x00, 0xA0, 0x00, 0xA0, 0x00, 0xA0, 0x00}, 13, 0},
    {0xE3, (uint8_t[]){0x00, 0x00, 0x33, 0x33}, 4, 0},
    {0xE4, (uint8_t[]){0x44, 0x44}, 2, 0},
    {0xE5, (uint8_t[]){0x09, 0x2E, 0xA0, 0xA0, 0x0B, 0x30, 0xA0, 0xA0, 0x05, 0x2A, 0xA0, 0xA0, 0x07, 0x2C, 0xA0, 0xA0}, 16, 0},
    {0xE6, (uint8_t[]){0x00, 0x00, 0x33, 0x33}, 4, 0},
    {0xE7, (uint8_t[]){0x44, 0x44}, 2, 0},
    {0xE8, (uint8_t[]){0x08, 0x2D, 0xA0, 0xA0, 0x0A, 0x2F, 0xA0, 0xA0, 0x04, 0x29, 0xA0, 0xA0, 0x06, 0x2B, 0xA0, 0xA0}, 16, 0},
    {0xEB, (uint8_t[]){0x00, 0x00, 0x4E, 0x4E, 0x00, 0x00, 0x00}, 7, 0},
    {0xEC, (uint8_t[]){0x08, 0x01}, 2, 0},
    {0xED, (uint8_t[]){0xB0, 0x2B, 0x98, 0xA4, 0x56, 0x7F, 0xFF, 0xFF, 0xFF, 0xFF, 0xF7, 0x65, 0x4A, 0x89, 0xB2, 0x0B}, 16, 0},
    {0xEF, (uint8_t[]){0x08, 0x08, 0x08, 0x45, 0x3F, 0x54}, 6, 0},
    {0xFF, (uint8_t[]){0x77, 0x01, 0x00, 0x00, 0x00}, 5, 0},
    {0x11, (uint8_t[]){0x00}, 1, 120},
    {0x29, (uint8_t[]){0x00}, 1, 20},
};

static esp_err_t board_backlight_init(void)
{
    const ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = 5000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer), TAG, "backlight timer");
    const ledc_channel_config_t channel = {
        .gpio_num = GPIO_NUM_23,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = LEDC_TIMER_0,
        .duty = 768,
        .hpoint = 0,
    };
    return ledc_channel_config(&channel);
}

esp_err_t board_display_init(void)
{
    ESP_RETURN_ON_ERROR(board_backlight_init(), TAG, "backlight init");

    esp_ldo_channel_handle_t phy_power;
    const esp_ldo_channel_config_t ldo = {
        .chan_id = 3,
        .voltage_mv = 2500,
    };
    ESP_RETURN_ON_ERROR(esp_ldo_acquire_channel(&ldo, &phy_power), TAG, "DSI LDO");

    esp_lcd_dsi_bus_handle_t dsi_bus;
    const esp_lcd_dsi_bus_config_t bus = {
        .bus_id = 0,
        .num_data_lanes = 2,
        .phy_clk_src = 0,
        .lane_bit_rate_mbps = 750,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_dsi_bus(&bus, &dsi_bus), TAG, "DSI bus");

    esp_lcd_panel_io_handle_t io;
    const esp_lcd_dbi_io_config_t dbi = {
        .virtual_channel = 0,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_dbi(dsi_bus, &dbi, &io), TAG, "DBI IO");

    esp_lcd_dpi_panel_config_t dpi = {
        .dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_DEFAULT,
        .dpi_clock_freq_mhz = 34,
        .in_color_format = LCD_COLOR_FMT_RGB565,
        .out_color_format = LCD_COLOR_FMT_RGB565,
        .num_fbs = 2,
        .video_timing = {
            .h_size = BOARD_LCD_H_RES,
            .v_size = BOARD_LCD_V_RES,
            .hsync_pulse_width = 12,
            .hsync_back_porch = 42,
            .hsync_front_porch = 42,
            .vsync_pulse_width = 2,
            .vsync_back_porch = 8,
            .vsync_front_porch = 166,
        },
    };
    st7701_vendor_config_t vendor = {
        .init_cmds = s_lcd_init_cmds,
        .init_cmds_size = sizeof(s_lcd_init_cmds) / sizeof(s_lcd_init_cmds[0]),
        .mipi_config = {
            .dsi_bus = dsi_bus,
            .dpi_config = &dpi,
        },
        .flags.use_mipi_interface = 1,
    };
    const esp_lcd_panel_dev_config_t panel = {
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
        .reset_gpio_num = GPIO_NUM_5,
        .vendor_config = &vendor,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_st7701(io, &panel, &s_panel), TAG, "ST7701 panel");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(s_panel), TAG, "panel reset");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(s_panel), TAG, "panel init");
    return ESP_OK;
}

esp_err_t board_touch_init(void)
{
    const i2c_master_bus_config_t bus = {
        .i2c_port = I2C_NUM_1,
        .sda_io_num = GPIO_NUM_7,
        .scl_io_num = GPIO_NUM_8,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = 1,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus, &s_i2c), TAG, "I2C bus");
    for (uint8_t address = 0x08; address < 0x78; ++address) {
        if (i2c_master_probe(s_i2c, address, 5) == ESP_OK) {
            ESP_LOGI(TAG, "I2C device found at 0x%02x", address);
        }
    }

    esp_lcd_panel_io_handle_t io;
    esp_lcd_panel_io_i2c_config_t io_config = ESP_LCD_TOUCH_IO_I2C_GT911_CONFIG();
    io_config.scl_speed_hz = 100000;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i2c(s_i2c, &io_config, &io), TAG, "touch IO");
    static const esp_lcd_touch_io_gt911_config_t driver_config = {
        .dev_addr = ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS,
    };
    const esp_lcd_touch_config_t config = {
        .x_max = BOARD_LCD_H_RES,
        .y_max = BOARD_LCD_V_RES,
        .rst_gpio_num = GPIO_NUM_22,
        .int_gpio_num = GPIO_NUM_21,
        .levels = {
            .reset = 0,
            .interrupt = 0,
        },
        .driver_data = (void *)&driver_config,
    };
    return esp_lcd_touch_new_i2c_gt911(io, &config, &s_touch);
}

esp_err_t board_lvgl_init(void)
{
    const lvgl_port_cfg_t port = ESP_LVGL_PORT_INIT_CONFIG();
    ESP_RETURN_ON_ERROR(lvgl_port_init(&port), TAG, "LVGL port");

    const lvgl_port_display_cfg_t display = {
        .io_handle = NULL,
        .panel_handle = s_panel,
        .buffer_size = BOARD_LCD_H_RES * BOARD_LCD_V_RES,
        .double_buffer = true,
        .hres = BOARD_LCD_H_RES,
        .vres = BOARD_LCD_V_RES,
        .color_format = LV_COLOR_FORMAT_RGB565,
        .flags = {
            .buff_dma = false,
            .buff_spiram = true,
            .swap_bytes = false,
            .sw_rotate = false,
            .direct_mode = false,
            .full_refresh = true,
        },
    };
    const lvgl_port_display_dsi_cfg_t dsi = {
        .flags.avoid_tearing = true,
    };
    s_display = lvgl_port_add_disp_dsi(&display, &dsi);
    ESP_RETURN_ON_FALSE(s_display, ESP_FAIL, TAG, "LVGL display");
    if (s_touch) {
        const lvgl_port_touch_cfg_t touch = {
            .disp = s_display,
            .handle = s_touch,
        };
        ESP_RETURN_ON_FALSE(lvgl_port_add_touch(&touch), ESP_FAIL, TAG, "LVGL touch");
    }
    return ESP_OK;
}

lv_display_t *board_lvgl_display(void)
{
    return s_display;
}

static esp_err_t board_sdcard_mount_with_format(bool format)
{
    if (s_sdcard) {
        return ESP_OK;
    }
    const esp_vfs_fat_sdmmc_mount_config_t mount = {
        .format_if_mount_failed = format,
        .max_files = 8,
        .allocation_unit_size = 64 * 1024,
    };
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;
    host.max_freq_khz = SDMMC_FREQ_HIGHSPEED;

    const sd_pwr_ctrl_ldo_config_t ldo = {.ldo_chan_id = 4};
    ESP_RETURN_ON_ERROR(sd_pwr_ctrl_new_on_chip_ldo(&ldo, &s_sd_power), TAG, "SD power");
    host.pwr_ctrl_handle = s_sd_power;

    const sdmmc_slot_config_t slot = {
        .cd = SDMMC_SLOT_NO_CD,
        .wp = SDMMC_SLOT_NO_WP,
        .width = 4,
    };
    esp_err_t ret = esp_vfs_fat_sdmmc_mount(BOARD_SD_MOUNT_POINT, &host, &slot, &mount, &s_sdcard);
    if (ret != ESP_OK) {
        sd_pwr_ctrl_del_on_chip_ldo(s_sd_power);
        s_sd_power = NULL;
        s_sdcard = NULL;
    }
    return ret;
}

esp_err_t board_sdcard_mount(void)
{
    return board_sdcard_mount_with_format(false);
}

esp_err_t board_sdcard_recover(void)
{
    if (s_sdcard) {
        esp_err_t ret = esp_vfs_fat_sdcard_unmount(BOARD_SD_MOUNT_POINT, s_sdcard);
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "SD unmount returned %s", esp_err_to_name(ret));
        }
        s_sdcard = NULL;
    }
    if (s_sd_power) {
        sd_pwr_ctrl_del_on_chip_ldo(s_sd_power);
        s_sd_power = NULL;
    }
    return board_sdcard_mount_with_format(false);
}

esp_err_t board_sdcard_prepare(void)
{
    if (!s_sdcard) {
        return board_sdcard_mount_with_format(false);
    }
    esp_err_t ret = sdmmc_get_status(s_sdcard);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "SD status %s; attempting remount", esp_err_to_name(ret));
        return board_sdcard_recover();
    }
    return ESP_OK;
}

esp_err_t board_sdcard_format(void)
{
    return board_sdcard_mount_with_format(true);
}

bool board_sdcard_mounted(void)
{
    return s_sdcard != NULL;
}

bool board_maintenance_button_pressed(void)
{
    static bool initialized;
    if (!initialized) {
        const gpio_config_t config = {
            .pin_bit_mask = 1ULL << GPIO_NUM_35,
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_ENABLE,
        };
        if (gpio_config(&config) != ESP_OK) {
            return false;
        }
        initialized = true;
    }
    return gpio_get_level(GPIO_NUM_35) == 0;
}

i2c_master_bus_handle_t board_i2c_handle(void)
{
    return s_i2c;
}

esp_err_t board_internal_mount(void)
{
    if (s_internal_mounted) {
        return ESP_OK;
    }
    const esp_vfs_fat_mount_config_t config = {
        .format_if_mount_failed = true,
        .max_files = 8,
        .allocation_unit_size = 4096,
    };
    wl_handle_t wear_level;
    esp_err_t ret = esp_vfs_fat_spiflash_mount_rw_wl("/internal", "storage", &config, &wear_level);
    s_internal_mounted = ret == ESP_OK;
    return ret;
}

esp_err_t board_sdcard_info(uint64_t *total_bytes, uint64_t *free_bytes)
{
    if (!board_sdcard_mounted()) {
        return ESP_ERR_INVALID_STATE;
    }
    return esp_vfs_fat_info(BOARD_SD_MOUNT_POINT, total_bytes, free_bytes);
}

const char *board_workspace_root(void)
{
    return s_sdcard ? "/sdcard/workspaces/selftest/project" : "/internal/workspaces/selftest/project";
}
