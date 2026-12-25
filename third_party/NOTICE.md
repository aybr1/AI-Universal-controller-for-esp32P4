# Third-party components

## Source dependencies

- MicroPython: MIT, pinned to commit `1befe939e149fee32bcdafd8e0a85b7888320817`. The project builds the core, selected ESP32 support files and POSIX VFS. Local configuration disables native machine code, `uctypes`, upstream `machine`, network, Bluetooth and other unrestricted entry points. `_thread` remains enabled with a four-thread limit. See `third_party/micropython/LICENSE`.
- LVGL 9.5.0: MIT, resolved by ESP-IDF Component Manager. See `managed_components/lvgl__lvgl/LICENCE.txt` after dependency resolution.

## Official Espressif dependencies

ESP-IDF 6.1.1 and official Espressif components are used as build and link dependencies under their respective licenses, principally Apache-2.0. These currently include `esp_lcd_st7701`, `esp_lcd_touch_gt911`, `esp_lvgl_port`, and later `esp_hosted` / `esp_wifi_remote`. Their license files are retained in `managed_components/` and the ESP-IDF installation.

Vendor demo source is used only as a reference for hardware parameters. Board integration and runtime code in this project are original MIT-licensed code.

## Assets

The SD resource package must include the license and source URL for every bundled font and icon. Credentials, personal histories and hardware grants are excluded from release resources.
