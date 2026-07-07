/**
 * @file lv_conf.h
 * @brief LVGL配置文件 - 针对ESP32-S3和ILI9488 LCD优化
 * 
 * @details 本配置文件为LVGL v9.5.0版本定制，适用于：
 *          - 硬件平台：ESP32-S3
 *          - 显示屏：ILI9488 (320x480, RGB565)
 *          - 操作系统：FreeRTOS
 *          - 颜色深度：16位 (RGB565)
 * 
 * @author Intelligence_QianSai Team
 * @date 2026
 */

#ifndef LV_CONF_H
#define LV_CONF_H

/*====================
   COLOR SETTINGS
 *====================*/

/** 颜色深度: 16位 RGB565格式，适合ILI9488 */
#define LV_COLOR_DEPTH 16

/*=========================
   STDLIB WRAPPER SETTINGS
 *=========================*/

/** 使用LVGL内置的内存管理 */
#define LV_USE_STDLIB_MALLOC    LV_STDLIB_BUILTIN

/** 使用标准C字符串函数 */
#define LV_USE_STDLIB_STRING    LV_STDLIB_BUILTIN

/** 使用标准C sprintf函数 */
#define LV_USE_STDLIB_SPRINTF   LV_STDLIB_BUILTIN

#define LV_STDINT_INCLUDE       <stdint.h>
#define LV_STDDEF_INCLUDE       <stddef.h>
#define LV_STDBOOL_INCLUDE      <stdbool.h>
#define LV_INTTYPES_INCLUDE     <inttypes.h>
#define LV_LIMITS_INCLUDE       <limits.h>
#define LV_STDARG_INCLUDE       <stdarg.h>

#if LV_USE_STDLIB_MALLOC == LV_STDLIB_BUILTIN
    /** LVGL内存池大小: 64KB，适合ESP32-S3的SRAM */
    #define LV_MEM_SIZE (64 * 1024U)

    /** 内存池扩展大小: 0表示不扩展 */
    #define LV_MEM_POOL_EXPAND_SIZE 0

    /** 内存池地址: 0表示使用动态分配 */
    #define LV_MEM_ADR 0
    #if LV_MEM_ADR == 0
        #undef LV_MEM_POOL_INCLUDE
        #undef LV_MEM_POOL_ALLOC
    #endif
#endif

/*====================
   HAL SETTINGS
 *====================*/

/** 默认显示刷新周期: 33ms (约30fps) */
#define LV_DEF_REFR_PERIOD  33

/** 默认DPI: 用于计算默认尺寸 */
#define LV_DPI_DEF 130

/*=================
 * OPERATING SYSTEM
 *=================*/

/** 使用FreeRTOS操作系统 */
#define LV_USE_OS   LV_OS_FREERTOS

#if LV_USE_OS == LV_OS_FREERTOS
    /** 启用FreeRTOS任务通知，性能更优 */
    #define LV_USE_FREERTOS_TASK_NOTIFY 1
#endif

/*========================
 * RENDERING CONFIGURATION
 *========================*/

/** 绘图缓冲区对齐: 4字节对齐 */
#define LV_DRAW_BUF_STRIDE_ALIGN                1
#define LV_DRAW_BUF_ALIGN                       4

/** 不使用矩阵变换 */
#define LV_DRAW_TRANSFORM_USE_MATRIX            0

/** 简单图层缓冲大小: 24KB */
#define LV_DRAW_LAYER_SIMPLE_BUF_SIZE    (24 * 1024)

/** 图层最大内存: 0表示无限制 */
#define LV_DRAW_LAYER_MAX_MEMORY 0

/** 绘图线程栈大小: 8KB */
#define LV_DRAW_THREAD_STACK_SIZE    (8 * 1024)

/** 绘图线程优先级: 高优先级 */
#define LV_DRAW_THREAD_PRIO LV_THREAD_PRIO_HIGH

/** 启用软件渲染器 */
#define LV_USE_DRAW_SW 1
#if LV_USE_DRAW_SW == 1
    /** 支持的颜色格式 */
    #define LV_DRAW_SW_SUPPORT_RGB565           1
    #define LV_DRAW_SW_SUPPORT_RGB565_SWAPPED   1
    #define LV_DRAW_SW_SUPPORT_RGB565A8         1
    #define LV_DRAW_SW_SUPPORT_RGB888           1
    #define LV_DRAW_SW_SUPPORT_XRGB8888         1
    #define LV_DRAW_SW_SUPPORT_ARGB8888         1
    #define LV_DRAW_SW_SUPPORT_ARGB8888_PREMULTIPLIED 1
    #define LV_DRAW_SW_SUPPORT_L8               1
    #define LV_DRAW_SW_SUPPORT_AL88             1
    #define LV_DRAW_SW_SUPPORT_A8               1
    #define LV_DRAW_SW_SUPPORT_I1               1

    #define LV_DRAW_SW_I1_LUM_THRESHOLD 127

    /** 绘图单元数量: 1个（单线程渲染） */
    #define LV_DRAW_SW_DRAW_UNIT_CNT    1

    /** 不使用Arm-2D加速 */
    #define LV_USE_DRAW_ARM2D_SYNC      0

    /** 不使用Helium汇编 */
    #define LV_USE_NATIVE_HELIUM_ASM    0

    /** 启用复杂渲染功能（圆角、阴影等） */
    #define LV_DRAW_SW_COMPLEX          1

    #if LV_DRAW_SW_COMPLEX == 1
        /** 阴影缓存大小: 0表示禁用缓存 */
        #define LV_DRAW_SW_SHADOW_CACHE_SIZE 0

        /** 圆形缓存大小: 4个常用半径 */
        #define LV_DRAW_SW_CIRCLE_CACHE_SIZE 4
    #endif

    /** 不使用自定义汇编 */
    #define LV_USE_DRAW_SW_ASM     LV_DRAW_SW_ASM_NONE

    /** 不使用复杂渐变 */
    #define LV_USE_DRAW_SW_COMPLEX_GRADIENTS    0
#endif

/* 不使用硬件加速器 */
#define LV_USE_NEMA_GFX 0
#define LV_USE_PXP 0
#define LV_USE_G2D 0
#define LV_USE_DRAW_DAVE2D 0
#define LV_USE_DRAW_SDL 0
#define LV_USE_DRAW_VG_LITE 0
#define LV_USE_DRAW_DMA2D 0
#define LV_USE_DRAW_OPENGLES 0
#define LV_USE_PPA  0
#define LV_USE_DRAW_EVE 0
#define LV_USE_DRAW_NANOVG 0

/*=======================
 * FEATURE CONFIGURATION
 *=======================*/

/*-------------
 * Logging
 *-----------*/

/** 启用日志，级别设为WARN */
#define LV_USE_LOG 1
#if LV_USE_LOG
    #define LV_LOG_LEVEL LV_LOG_LEVEL_WARN
    #define LV_LOG_PRINTF 1
    #define LV_LOG_USE_TIMESTAMP 1
    #define LV_LOG_USE_FILE_LINE 1
    
    #define LV_LOG_TRACE_MEM        0
    #define LV_LOG_TRACE_TIMER      0
    #define LV_LOG_TRACE_INDEV      0
    #define LV_LOG_TRACE_DISP_REFR  0
    #define LV_LOG_TRACE_EVENT      0
    #define LV_LOG_TRACE_OBJ_CREATE 0
    #define LV_LOG_TRACE_LAYOUT     0
    #define LV_LOG_TRACE_ANIM       0
    #define LV_LOG_TRACE_CACHE      0
#endif

/*-------------
 * Asserts
 *-----------*/

/** 启用断言检查（调试时有用） */
#define LV_USE_ASSERT_NULL          1
#define LV_USE_ASSERT_MALLOC        1
#define LV_USE_ASSERT_MEM_INTEGRITY 0
#define LV_USE_ASSERT_OBJ           0

/*-------------
 * Others
 *-----------*/

/** 启用性能监控 */
#define LV_USE_PERF_MONITOR 0
#define LV_USE_MEM_MONITOR 0

/** 用户数据大小 */
#define LV_OBJ_USER_DATA_SIZE 0
#define LV_IMG_USER_DATA_SIZE 0

/*=====================
 * COMPILER SETTINGS
 *====================*/

/** ESP32是大端序架构 */
#define LV_BIG_ENDIAN_SYSTEM 0

/** 数组大小属性 */
#define LV_ATTRIBUTE_TICK_INC
#define LV_ATTRIBUTE_TIMER_HANDLER
#define LV_ATTRIBUTE_FLUSH_READY

/*=======================
 * THEME USAGE
 *=======================*/

/** 启用默认主题 */
#define LV_USE_THEME_DEFAULT    1
#if LV_USE_THEME_DEFAULT
    #define LV_THEME_DEFAULT_DARK           0
    #define LV_THEME_DEFAULT_GROW           1
    #define LV_THEME_DEFAULT_TRANSITION_TIME 80
#endif

/** 启用简单主题 */
#define LV_USE_THEME_SIMPLE     1

/** 启用 mono 主题 */
#define LV_USE_THEME_MONO       0

/*====================
 * FONT USAGE
 *====================*/

/** Montserrat字体 */
#define LV_FONT_MONTSERRAT_8    0
#define LV_FONT_MONTSERRAT_10   0
#define LV_FONT_MONTSERRAT_12   1
#define LV_FONT_MONTSERRAT_14   1
#define LV_FONT_MONTSERRAT_16   1
#define LV_FONT_MONTSERRAT_18   0
#define LV_FONT_MONTSERRAT_20   0
#define LV_FONT_MONTSERRAT_22   0
#define LV_FONT_MONTSERRAT_24   1
#define LV_FONT_MONTSERRAT_26   0
#define LV_FONT_MONTSERRAT_28   0
#define LV_FONT_MONTSERRAT_30   0
#define LV_FONT_MONTSERRAT_32   0
#define LV_FONT_MONTSERRAT_34   0
#define LV_FONT_MONTSERRAT_36   0
#define LV_FONT_MONTSERRAT_38   0
#define LV_FONT_MONTSERRAT_40   0
#define LV_FONT_MONTSERRAT_42   0
#define LV_FONT_MONTSERRAT_44   0
#define LV_FONT_MONTSERRAT_46   0
#define LV_FONT_MONTSERRAT_48   0

/** 启用ASCII符号字体 */
#define LV_FONT_UNSCII_8        0
#define LV_FONT_UNSCII_16       0

/** 启用默认字体 */
#define LV_FONT_DEFAULT         &lv_font_montserrat_14

/** 字体子像素渲染 */
#define LV_FONT_FMT_TXT_LARGE   0
#define LV_USE_FONT_COMPRESSED  0
#define LV_USE_FONT_PLACEHOLDER 1

/*====================
 * TEXT SETTINGS
 *====================*/

/** 文本编码: UTF-8 */
#define LV_TXT_ENC LV_TXT_ENC_UTF8

/** 文本换行符 */
#define LV_TXT_BREAK_CHARS " ,.;:-_)]}"

/** 文本行间距 */
#define LV_TXT_LINE_SPACE_ENCODED 1

/*====================
 * IMAGE SETTINGS
 *====================*/

/** 图像缓存大小 */
#define LV_IMG_CACHE_DEF_SIZE   0

/** 图像解码器最大线程数 */
#define LV_IMG_DECODER_OPEN_TIMEOUT_MS 1000

/*====================
 * ANIMATION SETTINGS
 *====================*/

/** 动画时间线 */
#define LV_USE_ANIMATION        1
#if LV_USE_ANIMATION
    #define LV_DEF_ANIMATION_TIME   300
#endif

/*====================
 * INPUT DEVICE SETTINGS
 *====================*/

/** 输入设备读取周期: 30ms */
#define LV_INDEV_DEF_READ_PERIOD 30

/*====================
 * WIDGET USAGE
 *====================*/

/** 基础控件 */
#define LV_USE_ANIMIMG      0
#define LV_USE_ARC          1
#define LV_USE_ARCLABEL     0
#define LV_USE_BAR          1
#define LV_USE_BUTTON       1
#define LV_USE_BUTTONMATRIX 1
#define LV_USE_CALENDAR     0
#define LV_USE_CANVAS       0
#define LV_USE_CHART        0
#define LV_USE_CHECKBOX     1
#define LV_USE_DROPDOWN     1
#define LV_USE_GIF          0
#define LV_USE_IMAGE        1
#define LV_USE_IMAGEBUTTON  0
#define LV_USE_KEYBOARD     0
#define LV_USE_LABEL        1
#define LV_USE_LED          0
#define LV_USE_LINE         1
#define LV_USE_LIST         0
#define LV_USE_LOTTIE       0
#define LV_USE_MENU         0
#define LV_USE_MSGBOX       0
#define LV_USE_ROLLER       0
#define LV_USE_SCALE        0
#define LV_USE_SLIDER       1
#define LV_USE_SPAN         0
#define LV_USE_SPINBOX      0
#define LV_USE_SPINNER      0
#define LV_USE_SWITCH       1
#define LV_USE_TABLE        0
#define LV_USE_TABVIEW      0
#define LV_USE_TEXTAREA     1
#define LV_USE_TILEVIEW     0
#define LV_USE_WIN          0
#define LV_USE_3DTEXTURE    0
#define LV_USE_IME_PINYIN   0

/*====================
 * EXTRA WIDGETS
 *====================*/

#define LV_USE_CALENDAR_HEADER_ARROW 0
#define LV_USE_CALENDAR_HEADER_DROPDOWN 0
#define LV_USE_MSGBOX_BACKDROP 0
#define LV_USE_SPANGROUP 0
#define LV_USE_WIN_HEADER 0

/*====================
 * OTHERS
 *====================*/

/** 启用文件系统接口 */
#define LV_USE_FS_STDIO       0
#define LV_USE_FS_POSIX       0
#define LV_USE_FS_WIN32       0
#define LV_USE_FS_FATFS       0
#define LV_USE_FS_LITTLEFS    0
#define LV_USE_FS_ARDUINO_ESP 0
#define LV_USE_FS_UEFI        0
#define LV_USE_FS_MEMFS       0

/** 启用PNG解码 */
#define LV_USE_PNG            0
#define LV_USE_BMP            0
#define LV_USE_SJPG           0
#define LV_USE_GIF            0
#define LV_USE_QRCODE         0
#define LV_USE_FREETYPE       0
#define LV_USE_TINY_TTF       0
#define LV_USE_RLOTTIE        0
#define LV_USE_VECTOR_GRAPHIC 0
#define LV_USE_THORVG_INTERNAL 0
#define LV_USE_THORVG_EXTERNAL 0
#define LV_USE_LEVINAS        0

/** 启用网格布局 */
#define LV_USE_GRID           1
#define LV_USE_FLEX           1

/** 启用观察者模式 */
#define LV_USE_OBSERVER       1

/** 启用快照功能 */
#define LV_USE_SNAPSHOT       0

/** 启用SVG */
#define LV_USE_SVG            0
#define LV_USE_SVG_ANIMATION  0
#define LV_USE_SVG_DEBUG      0

/*====================
 * LIBRARY INTERFACES
 *====================*/

/** 1: Enable API to take snapshot for object */
#define LV_USE_SNAPSHOT       0

/** 1: Enable system monitor component */
#define LV_USE_SYSMON         0

/** 1: Enable the runtime performance profiler */
#define LV_USE_PROFILER       0

/*====================
 * DEBUG SETTINGS
 *====================*/

/** 1: Draw random colored rectangles over the redrawn areas */
#define LV_USE_REFR_DEBUG     0

/** 1: Log the widget hierarchy changes */
#define LV_USE_OBJ_ID         0
#define LV_USE_OBJ_ID_BUILTIN 0

/** 1: Enable stack usage info */
#define LV_USE_STACK_USAGE    0

/*====================
 * MEMORY SETTINGS
 *====================*/

/** 1: Use custom memory pool allocator */
#define LV_USE_CUSTOM_MEMORY_MANAGER 0

#endif /* LV_CONF_H */
