# 多模块组合功能验证 & 联调方案

> 适用范围：Intelligence_QianSai 全系统（BSP + 6个Middleware + 托管组件）
> 测试对象：摄像头采集 → 行人检测 → 红外空调 → 串口屏 → 语音控制 → 温湿度 → LED

---

## 目录

- [一、测试环境准备](#一测试环境准备)
- [二、分级测试策略](#二分級測試策略)
- [三、L0：编译与上电冒烟](#三l0编译与上电冒烟)
- [四、L1：单模块独立验证](#四l1单模块独立验证)
- [五、L2：双模块联调](#五l2双模块联调)
- [六、L3：三模块管道联调](#六l3三模块管道联调)
- [七、L4：全系统联调](#七l4全系统联调)
- [八、L5：压力与边界测试](#八l5压力与边界测试)
- [九、故障排查速查表](#九故障排查速查表)
- [十、调试工具与技巧](#十调试工具与技巧)
- [十一、联调checklist](#十一联调checklist)

---

## 一、测试环境准备

### 1.1 硬件清单

| 硬件 | 数量 | 用途 | 必选? |
|------|:---:|------|:---:|
| ESP32-S3-DevKitC-1 (N32R16V) | 1 | 主控 | ✅ |
| OV5640 DVP 摄像头模组（自动对焦） | 1 | 图像采集 | ✅ |
| 陶晶驰串口屏 (UART) | 1 | 数据显示 | ✅ |
| SHT30 温湿度传感器 (UART) | 1 | 环境采集 | ✅ |
| ASRPRO 语音识别模块 (I2C从机) | 1 | 语音控制 | ✅ |
| 红外空调控制模块 (UART) | 1 | 空调控制 | ✅ |
| 4路LED灯板 | 1 | 灯光指示 | 可选 |
| USB-TTL 串口工具 | 2 | 监听 UART1/UART2 | 建议 |
| 逻辑分析仪 | 1 | I2C/SPI/UART 时序分析 | 建议 |

### 1.2 软件准备

```bash
# 1. 确保 ESP-IDF 5.4.0 环境正常
idf.py --version

# 2. 拉取所有托管组件
cd Intelligence_QianSai
idf.py reconfigure

# 3. 确认菜单配置
idf.py menuconfig
# → Component config → Pedestrian Detect Model Configuration
#   [*] Flash pedestrian detect PICO_S8_V1
#   [*] Model in flash rodata
# → Serial flasher config → Flash size → 16 MB
# → Partition Table → Custom partition table CSV

# 4. 全量清理编译（首次）
idf.py fullclean
idf.py build
```

### 1.3 串口监听设置

```bash
# 终端1：ESP32 主日志（USB串口）
idf.py -p COMx monitor

# 终端2：监听 UART1（SHT30 + 红外空调，9600bps）
# 需要 USB-TTL 接 GPIO16(RX监听)

# 终端3：监听 UART2（串口屏，115200bps）
# 需要 USB-TTL 接 GPIO14(RX监听)
```

### 1.4 测试用辅助工具

准备以下物品用于模拟测试场景：
- **人物模拟**：打印几张人物照片（全身/半身），或真人走动
- **空调指令模拟**：PC端串口助手向UART1发送 `E3 xx` 帧
- **语音指令模拟**：PC端I2C主机向ESP32(0x28)写入命令字节

---

## 二、分级测试策略

```
L0: 编译冒烟       ← 先确保能编译通过、能烧录、能启动
L1: 单模块独立     ← 每个模块独立验证，隔离问题
L2: 双模块联调     ← 相邻模块两两对接
L3: 三模块管道     ← 核心管道：摄像头→检测→空调
L4: 全系统联调     ← 所有模块同时运行
L5: 压力边界       ← 长时间运行、极端场景
```

**原则：** 下一级测试前，上一级必须全部通过。问题定位从低级到高级回溯。

---

## 三、L0：编译与上电冒烟

### 3.1 编译验证

```bash
idf.py build 2>&1 | tee build.log
```

**检查点：**

| # | 检查项 | 通过标准 |
|:--:|--------|----------|
| 0.1 | 编译无 error | `idf.py build` 返回 0 |
| 0.2 | 编译无 warning（关键类） | 无 `implicit-function-declaration`、`incompatible-pointer-types` |
| 0.3 | 托管组件下载成功 | `managed_components/` 下有 `espressif__esp32-camera/`、`espressif__pedestrian_detect/`、`espressif__esp-dl/` |
| 0.4 | 模型文件打包成功 | `build/espdl_models/pedestrian_detect.espdl` 存在 |
| 0.5 | 固件大小合理 | `build/Intelligence_QianSai.bin` < 4MB（factory分区上限） |

**常见编译错误与处理：**

| 错误 | 原因 | 处理 |
|------|------|------|
| `fatal error: esp_camera.h: No such file` | esp32-camera未下载 | `idf.py reconfigure` |
| `fatal error: pedestrian_detect.hpp: No such file` | pedestrian_detect未下载 | `idf.py reconfigure` |
| `fatal error: dl_detect_base.hpp` | esp-dl未下载（pedestrian_detect的依赖） | `idf.py reconfigure` |
| `undefined reference to esp_camera_init` | CMakeLists REQUIRES名称不匹配 | 检查 `espressif__esp32-camera` 是否在 REQUIRES 中 |
| `section .rodata will not fit` | 模型+固件超过分区大小 | 增大factory分区或使用flash分区模式 |
| `Kconfig option not defined` | sdkconfig.defaults中选项不存在 | 先`idf.py reconfigure`让Kconfig合并 |

### 3.2 烧录验证

```bash
idf.py -p COMx flash
```

**检查点：**

| # | 检查项 | 通过标准 |
|:--:|--------|----------|
| 0.6 | 烧录无错误 | `Hash of data verified` |
| 0.7 | 烧录后自动复位 | 看到 `app_main start` 日志 |

### 3.3 启动冒烟

上电后观察串口日志，确认所有模块初始化：

```
期望日志序列：
[MAIN] app_main start
[MAIN] init LED_CTRL...
[MAIN] LED_CTRL init ok
[MAIN] start IR_AIRCON...
[IR_AIRCON] IR aircon module started
[MAIN] IR_AIRCON start ok
[MAIN] start SHT30_APP...
[SHT30_APP] SHT30 use shared UART1 bus
[TJC_SCREEN] TJC screen init success
[SHT30_APP] SHT30 app start success
[MAIN] SHT30_APP start ok
[MAIN] start ASRPRO_VOICE...
[ASRPRO_VOICE] ASRPRO voice task started
[MAIN] ASRPRO_VOICE start ok
[MAIN] start CAMERA_APP...
[CAMERA_APP] PSRAM available: total=8388608, free=xxxxxxx
[CAMERA_APP] Camera OV5640 initialized, QVGA JPEG, fb_count=2
[CAMERA_APP] Camera app started, task priority=4
[MAIN] CAMERA_APP start ok
[MAIN] start PEDESTRIAN_DETECT_APP...
[PED_DETECT] Detect task started, loading model...
[PED_DETECT] PICO_S8_V1 model loaded, score_thr=0.70, nms_thr=0.50
[PED_DETECT] Detect task entering main loop
[MAIN] PEDESTRIAN_DETECT_APP start ok
[MAIN] system init finished
```

**检查点：**

| # | 检查项 | 通过标准 |
|:--:|--------|----------|
| 0.8 | 所有 6 个模块 `start ok` | 无 `failed` 日志 |
| 0.9 | PSRAM 检测正确 | `total=8388608`（8MB） |
| 0.10 | 摄像头初始化成功 | `Camera OV5640 initialized` |
| 0.11 | 模型加载成功 | `PICO_S8_V1 model loaded` |
| 0.12 | 无 panic/abort/assert | 启动后稳定运行 >10秒 |

---

## 四、L1：单模块独立验证

### 4.1 CAMERA_APP（摄像头采集）

#### 测试用例 C1.1：摄像头初始化

**目的：** 验证 OV5640 SCCB 通信和 DVP 配置

**方法：** 观察启动日志

**通过标准：**
```
[CAMERA_APP] PSRAM available: total=8388608, free=xxxxxxx
[CAMERA_APP] Camera OV5640 initialized, QVGA JPEG, fb_count=2
```
无 `Camera init failed` 或 `ESP_ERR_TIMEOUT`（SCCB通信失败）

**失败排查：**
- SCCB 超时 → 检查 SIOD(GPIO39)/SIOC(GPIO38) 连接
- PSRAM 检测失败 → 检查 `CONFIG_SPIRAM_USE_MALLOC=y`

#### 测试用例 C1.2：帧采集连续性

**目的：** 验证摄像头稳定出帧，无丢帧/断流

**方法：** 观察采集任务日志，统计 30 秒内帧数

**通过标准：**
- 预热后连续采集，帧序号持续递增
- 帧大小稳定在 5-25KB（JPEG QVGA quality=12）
- 帧宽度=320, 高度=240
- 无 `camera capture failed` 日志

**日志示例：**
```
[CAMERA_APP] skip warmup frame 1: 320x240, 12456 bytes
[CAMERA_APP] skip warmup frame 5: 320x240, 11234 bytes
[CAMERA_APP] Camera warmup done, start streaming
```

> **诊断技巧：** 可以先临时在 camera_task 中加一帧日志确认持续出帧：
> ```c
> static int s_frame_count = 0;
> s_frame_count++;
> if (s_frame_count % 100 == 0) {
>     ESP_LOGI(TAG, "frame #%d, free_psram=%u", s_frame_count, ...);
> }
> ```

#### 测试用例 C1.3：PSRAM 内存稳定性

**目的：** 验证帧缓冲无泄漏

**方法：** 运行 5 分钟，每 30 秒记录 `free_psram`

**通过标准：**
- free_psram 波动 < 500KB（允许 JPEG 帧大小自然波动）
- 无持续下降趋势（排除内存泄漏）
- 无 `frame queue full, dropping frame`

| 时间 | free_psram | 判断 |
|------|------------|------|
| 0min | 7,200,000 | 基准 |
| 1min | 7,150,000 | ✅ 正常波动 |
| 2min | 7,180,000 | ✅ |
| 3min | 6,800,000 | ⚠️ 下降过大，检查 |
| 5min | 5,200,000 | ❌ 泄漏，检查 frame_return |

#### 测试用例 C1.4：队列反压机制

**目的：** 验证队列满时生产者正确阻塞（而非丢帧后崩溃）

**方法：** 临时注释掉 `pedestrian_detect_app_start()`（无消费者），观察 camera_task 行为

**通过标准：**
- 队列满后，camera_task 阻塞在 `xQueueSendToBack`（1秒超时）
- 超时后打印 `frame queue full, dropping frame`
- 不崩溃、不 panic
- 恢复消费者后立即恢复正常

> **注意：** 此测试后需恢复代码。

---

### 4.2 PEDESTRIAN_DETECT_APP（行人检测）

#### 测试用例 D1.1：模型加载

**目的：** 验证 PICO_S8_V1 模型文件完整且可解析

**方法：** 观察启动日志

**通过标准：**
```
[PED_DETECT] PICO_S8_V1 model loaded, score_thr=0.70, nms_thr=0.50
[PED_DETECT] Detect task entering main loop
```
无 `model load failed`、无 panic

**失败排查：**
- ESP-DL 解析失败 → 模型文件损坏，重新 `idf.py reconfigure`
- 内存不足 → 检查 PSRAM 可用量

#### 测试用例 D1.2：静态场景检测（无人）

**目的：** 验证空场景无误检

**方法：** 摄像头对着空墙壁/天花板，运行 1 分钟

**通过标准：**
```
[PED_DETECT] frame=N, people=0, max_score=0.00, inference=XX ms
```
- people=0 占比 > 95%
- 偶尔误检（people=1）可接受，但需 max_score 较低（< 0.75）

#### 测试用例 D1.3：单人检测

**目的：** 验证基本检测能力

**方法：** 一个人在摄像头前正常走动，持续 1 分钟

**通过标准：**
- people=1 占比 > 80%
- max_score > 0.70（置信度合理）
- 无 people > 2 的明显误检

#### 测试用例 D1.4：多人检测

**目的：** 验证多人计数准确性

**方法：** 2-5 人依次进入画面，记录检测结果

| 实际人数 | 期望检测范围 | 通过标准 |
|:---:|:---:|------|
| 0 | 0 | 误检 < 5% |
| 1 | 0-1 | 漏检 < 20% |
| 2 | 1-3 | 误差 ≤ 1 |
| 3 | 2-4 | 误差 ≤ 1 |
| 5 | 3-6 | 能区分"有人"vs"无人" |

> **注意：** 教室场景有人群遮挡，精确计数困难。主要验证"无人/少人/多人"三档区分度。

#### 测试用例 D1.5：推理性能

**目的：** 验证检测帧率满足实时需求

**方法：** 记录 100 帧的 `inference_time_ms`

**通过标准：**
- 平均推理时间 < 300ms（即 > 3fps）
- 最大推理时间 < 500ms（单帧不卡死）
- PSRAM 无持续下降

**日志示例：**
```
[PED_DETECT] frame=50, people=3, max_score=0.85, inference=120 ms, free_psram=7234567
```

#### 测试用例 D1.6：阈值调节

**目的：** 验证动态调参API

**方法：** 通过命令行/代码调用：

```c
// 降低阈值（检出更多，可能误检增加）
pedestrian_detect_set_score_threshold(0.5f);

// 恢复默认
pedestrian_detect_set_score_threshold(0.7f);
```

**通过标准：**
- 降低阈值后检出数 ≥ 原检出数（不会更少）
- 升高阈值后检出数 ≤ 原检出数（不会更多）
- 日志确认 `score threshold set to 0.50`

---

### 4.3 IR_AIRCON（红外空调控制）

#### 测试用例 I1.1：直接控制（队友已有，回归验证）

**目的：** 确保新增模块不影响现有功能

**方法：** 通过 `ir_aircon_control_by_string("1")` 等方式控制

**通过标准：**
- UART1 输出 `E3 01`、`E3 02` 等正确帧
- 串口屏 t2 更新为 `AC:L1` 等
- 互斥锁正常工作

#### 测试用例 I1.2：人数→空调档位映射

**目的：** 验证人数到档位的映射逻辑

**方法：** 直接调用 API，检查队列中的请求：

```c
ir_aircon_control_by_people(0);   // → IR_AIRCON_LEVEL_OFF (E3 05)
ir_aircon_control_by_people(5);   // → IR_AIRCON_LEVEL_1  (E3 01)
ir_aircon_control_by_people(15);  // → IR_AIRCON_LEVEL_2  (E3 02)
ir_aircon_control_by_people(25);  // → IR_AIRCON_LEVEL_3  (E3 03)
ir_aircon_control_by_people(35);  // → IR_AIRCON_LEVEL_4  (E3 04)
```

**通过标准：**

| 人数 | 期望档位 | UART1输出 |
|:---:|:---:|------|
| 0 | OFF | `E3 05` |
| 1-10 | L1 | `E3 01` |
| 11-20 | L2 | `E3 02` |
| 21-30 | L3 | `E3 03` |
| >30 | L4 | `E3 04` |

---

### 4.4 TJC_SCREEN（串口屏）

#### 测试用例 T1.1：人数控件显示

**目的：** 验证新控件 `t_people` 正常显示

**方法：** 在串口屏工程中添加 `t_people` 文本控件后上电

**通过标准：**
- 上电后显示 `P:--`（初始值）
- 调用 `tjc_screen_update_people_count(3)` 后显示 `P:3`
- 日志中有 `send cmd: t_people.txt="P:3"`

#### 测试用例 T1.2：多人更新不冲突

**目的：** 验证人数更新与温湿度更新不互相干扰

**方法：** 同时运行 SHT30（每秒更新一次温湿度）和人数更新（每秒N次检测）

**通过标准：**
- 屏幕显示正常，无乱码/卡死
- 无 `take TJC mutex timeout` 日志
- 两个数据独立变化

---

### 4.5 SHT30_APP + ASRPRO_VOICE + LED_CTRL（回归验证）

**目的：** 确保新增模块不影响队友已有的三个模块

**方法：** 正常运行，观察日志

**通过标准：**
- SHT30 每秒正常上报温湿度 → `Temperature: XX.X C, Humidity: XX.X %RH`
- ASRPRO I2C 从机正常等待命令 → 无异常
- LED 正常工作

---

## 五、L2：双模块联调

### 5.1 摄像头 → 行人检测

**测试场景：** 仅 CAMERA_APP + PEDESTRIAN_DETECT_APP

**方法：** 临时注释 main.c 中空调和屏幕的输出调用（或保持运行但不检查），只关注采集→检测管道。

**检查点：**

| # | 检查项 | 通过标准 |
|:--:|--------|----------|
| 2.1 | 帧传递连续性 | 检测任务的 frame_id 与摄像头帧序号一致（差异 ≤ 2） |
| 2.2 | 无反压死锁 | 无 `frame queue full` + 同时 `no frame received` 的循环等待 |
| 2.3 | 帧缓冲正确释放 | PSRAM 无泄漏（同 C1.3） |
| 2.4 | 异常帧处理 | OV5640 偶尔产生 0 字节帧 → `invalid frame, skip` → 不崩溃 |
| 2.5 | 超时恢复 | 临时遮挡摄像头镜头（全黑）→ 检测继续 → 不崩溃 |

**诊断命令：** 在检测任务中临时添加详细日志：
```cpp
ESP_LOGI(TAG, "recv frame id=%lu, len=%u, addr=0x%08x",
         frame_id, fb->len, (uint32_t)fb->buf);
```

### 5.2 行人检测 → 红外空调

**测试场景：** PEDESTRIAN_DETECT_APP + IR_AIRCON

**方法：** 用日志或断点验证检测结果是否正确传递到空调队列。

**检查点：**

| # | 检查项 | 通过标准 |
|:--:|--------|----------|
| 2.6 | 人数→队列 | 每帧检测后能看到 `IR_AIRCON: people request queued` |
| 2.7 | 队列→发送 | 能看到 `IR command sent: E3 XX` |
| 2.8 | VOICE模式屏蔽 | 语音控制后 `people request ignored in VOICE mode` |
| 2.9 | AUTO恢复 | 语音结束后人数控制恢复生效 |

**测试序列：**

```
1. 摄像头无人 → 空调 OFF (E3 05)
2. 1人进入   → 空调 L1  (E3 01)
3. 语音"开三档" → VOICE模式，人数忽略
4. 语音"自动"   → AUTO恢复，按当前人数重新控制
```

### 5.3 行人检测 → 串口屏

**测试场景：** PEDESTRIAN_DETECT_APP + TJC_SCREEN

**方法：** 观察串口屏人数控件变化

**检查点：**

| # | 检查项 | 通过标准 |
|:--:|--------|----------|
| 2.10 | 人数更新 | 串口屏 t_people 随检测结果变化 |
| 2.11 | 不阻塞SHT30更新 | 温湿度每秒正常刷新 |
| 2.12 | 互斥锁无死锁 | 无 `take TJC mutex timeout` 持续出现 |

### 5.4 摄像头 + SPI 总线安全

**测试场景：** CAMERA_APP + BSP/SPI（如果将来启用 LCD）

**当前状态：** LCD 未集成，SPI2 已初始化但无设备使用。

**检查点：**

| # | 检查项 | 通过标准 |
|:--:|--------|----------|
| 2.13 | DVP 与 SPI 引脚不冲突 | 无 GPIO 冲突日志 |

> 如果将来启用 LCD，需要验证 DVP DMA 和 SPI DMA 不争抢同一 DMA 通道。

---

## 六、L3：三模块管道联调

### 6.1 核心管道：摄像头→检测→空调

**测试场景：** CAMERA_APP + PEDESTRIAN_DETECT_APP + IR_AIRCON 全链路

**方法：** 真人进出教室，观察空调档位自动变化

**测试序列：**

| 步骤 | 场景 | 期望空调状态 | 期望UART1输出 |
|:--:|------|:---:|------|
| 1 | 空教室 | OFF | E3 05 |
| 2 | 5人进入 | L1 | E3 01 |
| 3 | 15人 | L2 | E3 02 |
| 4 | 25人 | L3 | E3 03 |
| 5 | 40人(满员) | L4 | E3 04 |
| 6 | 全部离开 | OFF | E3 05 |

**检查点：**

| # | 检查项 | 通过标准 |
|:--:|--------|----------|
| 3.1 | 空→有人的响应时间 | < 5 秒（含检测延迟 + 队列延迟） |
| 3.2 | 有人→空的响应时间 | < 10 秒（需连续多帧无人确认，避免短暂离开误关） |
| 3.3 | 档位切换不抖动 | 人数边界值附近不频繁切换（如10↔11人不反复跳L1/L2） |

> **改进建议：** 若出现抖动，可在检测任务中添加去抖逻辑：
> ```cpp
> // 连续 N 帧人数变化超过阈值才更新空调
> static int last_count = 0;
> static int stable_count = 0;
> if (abs(people_count - last_count) <= 1) {
>     stable_count++;
>     if (stable_count >= 3) { /* 确认稳定后再更新 */ }
> }
> ```

### 6.2 管道：摄像头→检测→串口屏

**测试场景：** CAMERA_APP + PEDESTRIAN_DETECT_APP + TJC_SCREEN

**检查点：**

| # | 检查项 | 通过标准 |
|:--:|--------|----------|
| 3.4 | 人数与屏幕一致 | 日志中的 people=N 与屏幕显示 P:N 一致 |
| 3.5 | 更新频率合理 | 屏幕人数每帧更新，但不闪烁 |

---

## 七、L4：全系统联调

### 7.1 全模块并发运行

**测试目标：** 6个Middleware + 3个BSP模块同时运行，系统稳定

**方法：** 所有模块正常启动，运行 30 分钟以上

**监控项：**

| 监控指标 | 采集方式 | 正常范围 |
|----------|----------|----------|
| FreeRTOS 堆栈高水位 | `uxTaskGetStackHighWaterMark()` | > 512 bytes 余量 |
| PSRAM 可用量 | 日志中 `free_psram` | > 4MB（共8MB） |
| 任务运行状态 | 每个任务的周期日志 | 无任务饿死/阻塞 |
| 检测帧率 | `frame_id` 递增速度 | > 1 fps |
| 互斥锁超时次数 | 日志中 `mutex timeout` | < 1次/分钟 |

### 7.2 端到端场景测试

#### 场景 S1：空教室自动关空调

```
条件：摄像头画面无人
期望：
  [PED_DETECT] people=0
  [IR_AIRCON] people request queued, people=0, level=5
  [IR_AIRCON] IR command sent: E3 05
  串口屏: t_people="P:0", t2="AC:OFF"
```

#### 场景 S2：多人进教室自动开空调

```
条件：5-10人进入画面
期望：
  [PED_DETECT] people=5~10
  [IR_AIRCON] people request queued, people=X, level=1
  [IR_AIRCON] IR command sent: E3 01
  串口屏: t_people="P:X", t2="AC:L1"
```

#### 场景 S3：语音覆盖自动控制

```
条件：已有自动控制(AC:L1)，语音说"开三档"
期望：
  [ASRPRO_VOICE] 收到 0x03
  [IR_AIRCON] voice aircon request queued
  [IR_AIRCON] IR command sent: E3 03
  [PED_DETECT] people request ignored in VOICE mode (人数被忽略)
  串口屏: t2="AC:L3"
```

#### 场景 S4：语音恢复自动

```
条件：语音模式中(AC:L3)，语音说"自动"
期望：
  [IR_AIRCON] auto control resumed, last_people=X
  [IR_AIRCON] IR command sent: E3 0X (按最近人数档位)
  后续人数变化恢复控制
```

#### 场景 S5：SHT30 温湿度持续上报

```
条件：全系统运行中
期望：
  [SHT30_APP] Temperature: XX.X C, Humidity: XX.X %RH (每秒一条)
  串口屏: t_temp="T:XX.XC", t_humi="H:XX.X%"
  温湿度与人数独立更新，无卡顿
```

#### 场景 S6：同时更新屏幕多控件

```
条件：检测、温湿度同时更新串口屏
期望：
  无 take TJC mutex timeout
  所有控件正确显示最新值
```

### 7.3 任务健康检查

在全系统运行时，添加以下诊断代码（可临时添加或通过 JTAG 调试）：

```c
// 在任何任务中调用，打印所有关键任务的堆栈高水位
void system_health_check(void)
{
    ESP_LOGI("HEALTH", "=== Task Stack High Water Marks ===");
    
    // 注意：需要保存各任务句柄为全局变量
    // printf("camera_task:     %d bytes free\n", 
    //        uxTaskGetStackHighWaterMark(s_camera_task_handle));
    // printf("ped_detect_task: %d bytes free\n", 
    //        uxTaskGetStackHighWaterMark(s_detect_task_handle));
    // printf("ir_aircon_task:  %d bytes free\n", 
    //        uxTaskGetStackHighWaterMark(s_ir_aircon_task_handle));
    // printf("sht30_task:      %d bytes free\n", 
    //        uxTaskGetStackHighWaterMark(s_sht30_task_handle));
    // printf("asrpro_task:     %d bytes free\n",
    //        uxTaskGetStackHighWaterMark(s_asrpro_task_handle));
    
    ESP_LOGI("HEALTH", "free PSRAM: %u bytes", 
             heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    ESP_LOGI("HEALTH", "free DRAM:  %u bytes", 
             heap_caps_get_free_size(MALLOC_CAP_8BIT));
}
```

---

## 八、L5：压力与边界测试

### 8.1 长时间稳定性

**方法：** 全系统运行 **2小时**（模拟真实课堂）

**检查点：**

| # | 检查项 | 通过标准 |
|:--:|--------|----------|
| 5.1 | 无崩溃/重启 | 运行时间 = 2h |
| 5.2 | PSRAM 无显著泄漏 | free_psram 最终值 > 初始值 * 0.7 |
| 5.3 | 帧序号连续 | frame_id ≈ 运行秒数 * 帧率 |
| 5.4 | 空调命令正常 | 人数变化时空调响应 |

### 8.2 快速场景切换

**方法：** 5秒内：空场景→10人→空场景→20人→空场景

**检查点：**

| # | 检查项 | 通过标准 |
|:--:|--------|----------|
| 5.5 | 空调正确跟随 | 档位变化滞后 < 3帧 |
| 5.6 | 无队列溢出 | 无 `queue full, request dropped` |
| 5.7 | 屏幕不卡死 | 控件持续更新 |

### 8.3 摄像头异常恢复

**方法：** 运行中插拔摄像头排线（模拟硬件接触不良）

**检查点：**

| # | 检查项 | 通过标准 |
|:--:|--------|----------|
| 5.8 | 不 panic | 打印 `camera capture failed` 后继续重试 |
| 5.9 | 恢复后自动继续 | 排线重新连接后自动恢复出帧和检测 |

### 8.4 内存极限

**方法：** 在 menuconfig 中临时将 fb_count 改为 4

**检查点：**

| # | 检查项 | 通过标准 |
|:--:|--------|----------|
| 5.10 | 不出 OOM | 无 `Failed to allocate` panic |
| 5.11 | 帧缓冲够用 | 队列不频繁溢出 |

### 8.5 WiFi/BLE 干扰（如启用）

**方法：** 启用 WiFi STA 模式，ping 大包

**检查点：**

| # | 检查项 | 通过标准 |
|:--:|--------|----------|
| 5.12 | 检测不中断 | 帧率无明显下降 |
| 5.13 | PSRAM 带宽够用 | 无 DMA 冲突 panic |

---

## 九、故障排查速查表

### 9.1 摄像头相关

| 现象 | 可能原因 | 排查步骤 |
|------|----------|----------|
| `Camera init failed: 0x20001` | SCCB 通信失败 | ①检查SIOD(39)/SIOC(38)接线 ②测I2C上拉电阻 ③OV5640供电正常? |
| `Camera init failed: 0x20002` | 传感器ID读取错误 | ①确认是OV5640而非OV2640 ②XCLK频率正确? |
| `Camera capture failed` | DMA/PSRAM 问题 | ①检查PSRAM初始化 ②`CONFIG_SPIRAM_USE_MALLOC=y`? |
| 帧全是绿色/粉色 | 数据线接触不良 | 逐根检查D0-D7排线 |
| 帧有时正常有时花屏 | PCLK/HREF时序 | 检查PCLK(45)和HREF(3)是否为Strapping脚冲突 |
| `frame queue full, dropping frame` 频繁出现 | 检测任务处理太慢 | ①降低图片质量(quality=20) ②检查模型推理时间 |

### 9.2 行人检测相关

| 现象 | 可能原因 | 排查步骤 |
|------|----------|----------|
| `model load failed` | 模型文件问题 | ①检查 `build/espdl_models/` ②Flash分区是否够大 |
| 一直 people=0 | 阈值太高 | 降低 score_thr 到 0.5 测试 |
| 误检太多(假阳性) | 阈值太低/NMS太松 | 升高 score_thr 到 0.8 |
| 推理时间 > 500ms | 模型未量化/CPU限速 | ①检查CONFIG_ESP_DL_DEFAULT_CPU_ID ②检查240MHz |
| 推理后 panic | 栈溢出 | 增大 `PED_DETECT_TASK_STACK_SIZE` (当前8192) |
| `pedestrian_detect_s8_v1 is not selected` | Kconfig选项未使能 | `idf.py menuconfig` 检查模型选择 |

### 9.3 空调/屏幕相关

| 现象 | 可能原因 | 排查步骤 |
|------|----------|----------|
| 空调不响应人数变化 | VOICE模式未退出 | 检查 `ir_aircon_get_control_mode()` |
| 屏幕人数不更新 | 控件名不匹配 | 确认串口屏工程中有 `t_people` 控件 |
| `take TJC mutex timeout` | 锁持有时间过长 | 检查是否有任务长时间持锁 |
| 屏幕显示乱码 | 波特率不匹配 | 确认 UART2=115200 |

### 9.4 系统级

| 现象 | 可能原因 | 排查步骤 |
|------|----------|----------|
| 上电 panic | 引脚冲突 | 检查GPIO4是否被I2C1初始化（不应被初始化） |
| 运行几分钟后重启 | 看门狗超时 | ①检查是否有任务长时间阻塞 ②增加 `configASSERT` |
| PSRAM 持续下降 | 帧未归还 | 检查每次 `camera_app_receive_frame` 后是否有 `camera_app_return_frame` |
| 任务饿死 | 优先级倒置 | 检查互斥锁持有时间，考虑使用优先级继承 |

---

## 十、调试工具与技巧

### 10.1 临时调试日志开关

在每个模块中添加编译时日志开关，方便按需开启：

```c
// 在 camera_app.c 顶部
#define CAMERA_DEBUG_VERBOSE  0  // 设为 1 打印每帧详情

#if CAMERA_DEBUG_VERBOSE
#define CAMERA_LOGV(...) ESP_LOGI(__VA_ARGS__)
#else
#define CAMERA_LOGV(...) ((void)0)
#endif
```

### 10.2 实时性能监控命令

通过串口CLI（可集成 ESP-IDF console 组件）实现运行时诊断：

```
esp32> stats
=== System Stats ===
Uptime: 1250s
Camera frames: 3750
Detect frames: 3748
Avg inference: 125ms
Free PSRAM: 6.2MB
Free DRAM: 280KB

esp32> tasks
Name            Prio    StackFree   State
camera_task     4       2048        Blocked(queue)
ped_detect      5       4096        Ready
ir_aircon_task  6       1024        Blocked(queue)
sht30_task      5       2048        Blocked(notify)
asrpro_task     7       3072        Blocked(i2c)

esp32> detect
=== Detection Stats ===
Total frames: 3748
Avg people: 3.2
Max people: 12
Score thr: 0.70
NMS thr: 0.50
```

### 10.3 逻辑分析仪抓取

关键信号的时序验证（当出现硬件层故障时使用）：

| 信号 | GPIO | 预期 |
|------|------|------|
| PCLK | 45 | 20MHz 持续 |
| HREF | 3 | 行有效时高 |
| VSYNC | 21 | 每帧一个脉冲（~30Hz） |
| SIOC | 38 | 初始化时有I2C时钟 |
| SIOD | 39 | 初始化时有I2C数据 |
| UART1 TX | 17 | E3 XX 帧（空调控制时） |
| UART2 TX | 15 | TJC 命令字符串 |

### 10.4 分步验证脚本

如果需要脱离真实摄像头调试检测逻辑，可以使用预录图像：

```cpp
// 在 detect_task 中临时替换为静态图片测试
#ifdef USE_STATIC_TEST_IMAGE
    // 跳过 camera_app_receive_frame
    // 使用预编译的 JPEG 数据测试检测
    extern const uint8_t test_jpg_start[] asm("_binary_test_jpg_start");
    // ...
#endif
```

---

## 十一、联调 checklist

### 准备阶段

- [ ] 硬件全部连接（摄像头、串口屏、SHT30、ASRPRO、红外模块、LED）
- [ ] 串口屏工程已添加 `t_people` 文本控件
- [ ] `idf.py reconfigure` 成功拉取所有托管组件
- [ ] menuconfig 确认模型存储方式、PSRAM、Flash 大小
- [ ] `idf.py fullclean && idf.py build` 编译通过
- [ ] 烧录成功，启动日志完整

### L0 冒烟

- [ ] 6个模块全部 `start ok`
- [ ] PSRAM 检测 8MB
- [ ] 模型加载成功
- [ ] 稳定运行 >30 秒无崩溃

### L1 单模块

- [ ] 摄像头预热完成，帧尺寸正确
- [ ] PSRAM 5分钟无泄漏
- [ ] 检测模型正确加载，平均推理 < 300ms
- [ ] 空场景 people=0（误检率 < 5%）
- [ ] 单人 people=1（检出率 > 80%）
- [ ] 人数→空调档位映射正确
- [ ] 串口屏所有控件正常显示
- [ ] 队友模块（SHT30/ASRPRO/LED）功能不受影响

### L2 双模块

- [ ] 摄像头→检测：帧传递连续、无死锁
- [ ] 检测→空调：队列传递正确、模式切换正常
- [ ] 检测→屏幕：人数更新与温湿度不冲突
- [ ] 摄像头+SPI：引脚无冲突

### L3 三模块

- [ ] 核心管道端到端响应 < 5秒
- [ ] 人数边界值不抖动
- [ ] 屏幕数据与日志一致

### L4 全系统

- [ ] 场景 S1-S6 全部通过
- [ ] 30分钟无崩溃
- [ ] 任务堆栈余量 > 512 bytes
- [ ] PSRAM 余量 > 4MB

### L5 压力

- [ ] 2小时长稳无崩溃
- [ ] 快速切换场景不丢命令
- [ ] 摄像头插拔恢复正常

---

## 附录A：快速诊断脚本

将此代码临时添加到 main.c 末尾，通过 LED 指示系统状态：

```c
// GPIO10 = 系统心跳灯
// 正常：1Hz闪烁
// 摄像头故障：快闪(5Hz)
// 检测故障：双闪
// PSRAM不足：三闪

void system_heartbeat_task(void *arg) {
    static int last_frame_id = 0;
    while (1) {
        // 检查帧是否在更新
        int current_frame = pedestrian_detect_get_last_count();
        
        if (current_frame < 0) {
            // 检测未开始 → 快闪
            for (int i = 0; i < 5; i++) {
                gpio_set_level(GPIO_NUM_10, 1); vTaskDelay(100);
                gpio_set_level(GPIO_NUM_10, 0); vTaskDelay(100);
            }
        } else if (camera_app_get_free_psram() < 1024*1024) {
            // PSRAM不足 → 三闪
            for (int i = 0; i < 3; i++) {
                gpio_set_level(GPIO_NUM_10, 1); vTaskDelay(200);
                gpio_set_level(GPIO_NUM_10, 0); vTaskDelay(200);
            }
            vTaskDelay(1000);
        } else {
            // 正常 → 1Hz心跳
            gpio_set_level(GPIO_NUM_10, 1); vTaskDelay(500);
            gpio_set_level(GPIO_NUM_10, 0); vTaskDelay(500);
        }
    }
}
```

## 附录B：与队友的对接确认清单

| 确认项 | 我方 | 队友 | 状态 |
|--------|:---:|:---:|:---:|
| GPIO4 确认为摄像头 RESET（I2C1未使用） | ✅ | ⬜ | 需确认 |
| 串口屏添加 `t_people` 控件 | ✅ | ⬜ | 需队友操作 |
| `ir_aircon_control_by_people()` API正常工作 | ✅ | ⬜ | 需回归测试 |
| UART1 共享总线无新增冲突 | ✅ | ⬜ | 需确认 |
| 整体任务优先级无饥饿 | ✅ | ⬜ | 需实际运行验证 |
