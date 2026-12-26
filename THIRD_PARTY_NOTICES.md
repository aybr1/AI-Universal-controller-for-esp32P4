# 第三方依赖与许可

本工程有权授权的自有代码使用根目录 MIT + NO CLAUDE License（MITNC-1.0）`LICENSE`。第三方代码和字体不重新授权，各自保留原许可。不复制板厂 Demo 的业务实现，只提取硬件参数。

## 直接源码依赖

- MicroPython：MIT。基于上游提交 `1befe939e149fee32bcdafd8e0a85b7888320817`，位于 `third_party/micropython`，包含本项目针对 ESP32-P4、VFS 和线程的修改；许可文件为 `third_party/micropython/LICENSE`。

## 乐鑫及构建链接依赖

这些官方组件作为构建和链接依赖，各自许可和版权声明以组件目录内文件为准：

- ESP-IDF 及驱动：Apache-2.0，由用户安装的 ESP-IDF 提供。
- ESP-Hosted / ESP-Hosted OTA：Apache-2.0。
- esp_wifi_remote、wifi_remote_over_eppp、eppp_link：Apache-2.0。
- esp_lcd_st7701、esp_lcd_touch、esp_lcd_touch_gt911、esp_lvgl_port、esp_codec_dev：Apache-2.0。
- cJSON：MIT，由 `espressif/cjson` 组件管理，构建后许可位于 `managed_components/espressif__cjson/LICENSE`。
- LVGL：MIT，构建后许可位于 `managed_components/lvgl__lvgl/LICENCE.txt`。

精确组件版本记录在 `dependencies.lock`；C6 配套版本见 `c6/dependencies.lock`。组件管理缓存只用于构建，不包含在发布仓库中。

主机字体再生成工具需要用户另行安装 Node.js 和 LVGL `lv_font_conv`。当前开发时使用 Node.js 22.16.0 与 `lv_font_conv` 1.5.3；这些主机工具不随发布仓库附带，也不链接进固件。

## 字体与图标数据

界面默认字体为 `controller_font_mono_16`，由 Noto Sans Mono Regular 生成 ASCII 等宽字形，中文回退到 `controller_font_noto_16`，再回退到 LVGL 随附的 `lv_font_source_han_sans_sc_16_cjk`。Noto Sans CJK 字体包含完整 GB2312 字符集及当前界面、离线资源文字。各项目字体均由 `tools/generate_ui_font.py` 生成，原字体及 OFL 位于 `resources/fonts`；LVGL 字体的生成来源为 Source Han Sans SC 与 Font Awesome 5。上述字体数据使用 SIL Open Font License 1.1；Font Awesome 的非字体代码和 SVG/JS 图标不在本工程复制范围内。

完整说明与许可文本位于：

- `resources/sdcard/resources/LICENSES.md`
- `resources/fonts/OFL.txt`
- `resources/fonts/NOTO_SANS_MONO_OFL.txt`
- `resources/sdcard/resources/SOURCE_HAN_SANS_OFL.txt`
- `resources/sdcard/resources/FONT_AWESOME_LICENSE.txt`

这些许可是字体数据授权，不改变工程自研代码的 MITNC-1.0 许可。
