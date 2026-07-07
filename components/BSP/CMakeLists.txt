set(src_dirs LED KEY EXIT ESPTIM GPTIM IIC SPI UART)
set(include_dirs LED KEY EXIT ESPTIM GPTIM IIC SPI UART)
set(requires driver esp_timer esp_lcd lvgl__lvgl atanisoft__esp_lcd_ili9488)
idf_component_register(SRC_DIRS ${src_dirs}
                      INCLUDE_DIRS ${include_dirs}
                      REQUIRES ${requires}) #注册组件
component_compile_options(-ffast-math -O3 -Wno-error=format -Wno-format) #编译选项
