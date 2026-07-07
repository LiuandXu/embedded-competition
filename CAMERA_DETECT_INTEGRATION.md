# 摄像头 & 行人检测模块集成说明

> 基于队友 BSP 组件（引脚/定时器/通信）之上，新增的 Middleware 层模块。

---

## 一、新增文件

```
components/Middlewares/
├── CAMERA_APP/
│   ├── camera_app.h          # 摄像头模块 API（C 头文件）
│   └── camera_app.c          # 摄像头模块实现（C）
├── PEDESTRIAN_DETECT_APP/
│   ├── pedestrian_detect_app.h    # 行人检测 API（C 兼容头文件）
│   └── pedestrian_detect_app.cpp  # 行人检测实现（C++，调用ESP-DL）
```

## 二、修改文件

| 文件 | 修改内容 |
|------|----------|
| `main/main.c` | 添加 `camera_app_start()` 和 `pedestrian_detect_app_start()` 调用 |
| `main/idf_component.yml` | 添加 `espressif/esp32-camera` 和 `espressif/pedestrian_detect` 依赖 |
| `components/Middlewares/CMakeLists.txt` | 添加新源文件、头文件目录、依赖项 |
| `components/Middlewares/TJC_SCREEN/tjc_screen.h` | 添加 `t_people` 控件名和 `tjc_screen_update_people_count()` 声明 |
| `components/Middlewares/TJC_SCREEN/tjc_screen.c` | 添加人数显示实现、初始化默认值 |
| `sdkconfig.defaults` | 新建，配置行人检测模型存储方式 |

---

## 三、系统架构

### 3.1 数据流

```
OV5640(DVP) → PSRAM帧缓冲 → 采集任务(P4) → 帧队列(2) → 检测任务(P5) → ESP-DL推理
                                                                          │
                                                               ┌─────────┼─────────┐
                                                               ▼                   ▼
                                                      ir_aircon_control    tjc_screen_update
                                                      _by_people()         _people_count()
                                                               │                   │
                                                               ▼                   ▼
                                                         红外空调队列          串口屏UART2
```

### 3.2 任务优先级

```
优先级7: ASRPRO 语音识别   ← 最高（语音命令最快响应）
优先级6: 红外空调控制       ← 空调命令优先
优先级5: SHT30 温湿度 + 行人检测  ← 同优先级，FreeRTOS时间片轮转
优先级4: 摄像头采集         ← 最低（采集慢于处理，反压自然形成）
优先级1: 软件定时器服务
```

### 3.3 竞争避免设计

| 资源 | 保护方式 | 说明 |
|------|----------|------|
| 帧缓冲队列 | `xQueue`(长度2) | 生产者(采集) → 消费者(检测)，队列满时生产者阻塞 |
| 检测结果 | `xSemaphoreMutex` | 检测任务写入 vs 外部API读取 |
| 串口屏UART2 | `xSemaphoreMutex` | SHT30更新 vs 人数更新，已有机制 |
| 共享UART1 | `xSemaphoreMutex` | SHT30 vs 红外空调，已有机制 |
| PSRAM帧缓冲池 | 双缓冲(fb_count=2) | esp32-camera内部管理，DMA写入一个时CPU读另一个 |

---

## 四、摄像头引脚映射

使用 **v1 引脚映射**（队友 2026-06-14 实机验证通过，成功出图）。

OV5640 500W自动对焦模组，18pin非标FFC排线，自带24MHz晶振。

| FFC Pin | 信号 | GPIO | 说明 |
|:---:|------|------|------|
| 3 | VSYNC | **14** | 场同步 |
| 4 | SCL | **38** | SCCB/I2C时钟 |
| 5 | HREF | **3** | 行同步（JTAG strap） |
| 6 | SDA | **39** | SCCB/I2C数据 |
| 7 | RESETB | **9** | 低电平复位 |
| 8 | D0 | **4** | 像素数据bit0 |
| 9 | D1 | **5** | 像素数据bit1 |
| 10 | D2 | **6** | 像素数据bit2 |
| 11 | D3 | **7** | 像素数据bit3 |
| 12 | D4 | **15** | 像素数据bit4 |
| 13 | D5 | **16** | 像素数据bit5 |
| 14 | D6 | **17** | 像素数据bit6 |
| 15 | D7 | **18** | 像素数据bit7 |
| 16 | PCLK | **45** | 像素时钟（VDD_SPI strap） |
| 18 | PWDN | **10** | 掉电控制，高电平有效 |
| — | XCLK | NC | 模组自带晶振，ESP32不提供 |

### ⚠️ 与队友当前外设的 GPIO 冲突

摄像头引脚**不可动**（DVP并口时序敏感），队友需修改以下外设引脚：

| 队友外设 | 当前GPIO | 冲突的摄像头信号 | 需改为 |
|----------|:---:|------|:---:|
| LED | **10** | PWDN | **13** |
| TJC UART2 TX | **15** | D4 | **19** |
| TJC UART2 RX | **14** | VSYNC | **20** |
| 共享UART1 TX | **17** | D6 | **12** |
| 共享UART1 RX | **16** | D5 | **2** |
| ASRPRO I2C SCL | **5** | D1 | **⚠️ 需协调** |
| ASRPRO I2C SDA | **6** | D2 | **⚠️ 需协调** |

> **ASRPRO 冲突说明**：ASRPRO 模块是队友项目后期加入的，不在原始 v4.0 模块架构规划中。GPIO5/6 被摄像头 D1/D2 占用后，ASRPRO 需换用其他空闲 I2C 引脚（如 GPIO19/20 在 TJC 移走后空闲，或使用 I2C_NUM_1 的 GPIO4 但注意 GPIO4 已被 D0 占用）。

---

## 五、编译与部署

### 5.1 首次构建

```bash
cd Intelligence_QianSai

# 拉取托管组件依赖（esp32-camera, pedestrian_detect, esp-dl）
idf.py reconfigure

# 配置菜单（可选，调整模型存储方式等）
idf.py menuconfig
# → Component config → Pedestrian Detect Model Configuration
#   确认 CONFIG_FLASH_PEDESTRIAN_DETECT_PICO_S8_V1=y
#   确认 CONFIG_PEDESTRIAN_DETECT_MODEL_IN_FLASH_RODATA=y

# 编译
idf.py build

# 烧录
idf.py -p COMx flash monitor
```

### 5.2 托管组件依赖

这些依赖在 `main/idf_component.yml` 中声明，`idf.py reconfigure` 自动下载：

| 依赖 | 版本 | 大小 | 用途 |
|------|------|------|------|
| `espressif/esp32-camera` | ^2.0.0 | ~500KB | OV5640驱动、DVP+DMA |
| `espressif/pedestrian_detect` | ^0.3.0 | ~2MB(含模型) | PICO_S8_V1行人检测封装 |
| `espressif/esp-dl` | ~3.3.0 | ~10MB | ESP-DL深度学习推理框架 |

> 模型文件 `pedestrian_detect_pico_s8_v1.espdl` (~1.5MB) 会编译进固件 rodata 段。
> 固件总大小约 4-6MB，需确保 Flash 分区表 `factory` 分区 ≥ 4MB。

### 5.3 串口屏控件

需要在陶晶驰串口屏工程中添加一个文本控件：

| 控件名 | 用途 | 显示格式 |
|--------|------|----------|
| `t_people` | 人数显示 | `P:0` / `P:15` / `P:--`（初始） |

---

## 六、API 参考

### 6.1 CAMERA_APP

```c
// 启动摄像头（创建采集任务+帧队列）
esp_err_t camera_app_start(void);

// 从队列接收一帧（阻塞等待，超时返回 ESP_ERR_TIMEOUT）
esp_err_t camera_app_receive_frame(camera_fb_t **fb, uint32_t timeout_ms);

// 释放帧缓冲（必须在使用完帧后调用）
void camera_app_return_frame(camera_fb_t *fb);

// 获取剩余PSRAM
size_t camera_app_get_free_psram(void);
```

### 6.2 PEDESTRIAN_DETECT_APP

```c
// 启动行人检测（加载模型+创建检测任务）
esp_err_t pedestrian_detect_app_start(void);

// 获取最近检测人数
int pedestrian_detect_get_last_count(void);

// 获取完整检测结果（含置信度、推理耗时等）
esp_err_t pedestrian_detect_get_last_result(ped_detect_result_t *result);

// 动态调参
esp_err_t pedestrian_detect_set_score_threshold(float score_thr);  // 默认0.7
esp_err_t pedestrian_detect_set_nms_threshold(float nms_thr);      // 默认0.5
```

### 6.3 TJC_SCREEN（新增）

```c
// 更新人数显示到 t_people 控件
esp_err_t tjc_screen_update_people_count(int count);
```

---

## 七、调试日志

```
CAMERA_APP: PSRAM available: total=8388608, free=xxx bytes
CAMERA_APP: Camera OV5640 initialized, QVGA JPEG, fb_count=2
CAMERA_APP: Camera task started
CAMERA_APP: skip warmup frame 1: 320x240, xxx bytes
CAMERA_APP: Camera warmup done, start streaming

PED_DETECT: Detect task started, loading model...
PED_DETECT: PICO_S8_V1 model loaded, score_thr=0.70, nms_thr=0.50
PED_DETECT: Detect task entering main loop
PED_DETECT: frame=1, people=3, max_score=0.85, inference=120 ms, free_psram=xxx

IR_AIRCON: people request queued, people=3, level=1
TJC_SCREEN: send cmd: t_people.txt="P:3"
```

---

## 八、改动原则总结

1. **不修改 BSP 层**：摄像头和检测代码只放在 Middleware 层，BSP 保持队友原有设计
2. **引脚零冲突**：新版摄像头引脚完全避开队友外设（仅 GPIO4 共享但 I2C1 未启用）
3. **优先级分层**：采集(4) < 检测(5) < 空调(6) < 语音(7)，自然反压
4. **队列传递**：帧通过 FreeRTOS 队列传递，不共享裸指针，避免竞态
5. **模式兼容**：检测结果通过 `ir_aircon_control_by_people()` 发送，自动兼容 VOICE/AUTO 模式
6. **代码风格一致**：命名、注释、错误处理完全模仿队友现有 Middleware 模式
