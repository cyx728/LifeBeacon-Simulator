# LifeBeacon HTML 模拟器

[在线打开模拟器](https://cyx728.github.io/LifeBeacon-Simulator/)。在本地双击 `index.html` 可离线运行。单个文件包含界面、模拟外设和 WebAssembly 程序，可离线打开。LCD 上保留消息列表、报文详情、FUNC、测试、设置和触摸校准。触摸屏支持点按和拖动，列表支持滚轮。屏幕下方的 SW1 和 SW2 对应实体键。

## 模拟数据

- 红光与红外以 100 Hz 合成，包含脉搏、呼吸调制、基线漂移与相关噪声。C 固件的 PPG 算法从信号计算心率和血氧。移开手指后显示缺测，恢复接触后重新估计。
- 六轴惯性数据以 50 Hz 合成。静息保留重力和微扰，步行增加周期性运动。合成失重和冲击经过 C 固件的摔倒检测。温度和电池电压随运行时间缓慢变化。
- 随机事件包含收到信标、CQ、应答和疑似摔倒。也可在页面右侧手动触发。收发使用现有 LB v1 编码和 CRC 校验。虚拟设备周期发信标，收到 CQ 后按设备设置的延时应答。应答载荷包含收到 CQ 时的 RSSI。
- 传感信号、报文来源和链路强度均由场景生成。浏览器存储可用时，设置与校准在同一打开位置重启后生效。

## 源码与验证

在完整的 LifeBeacon 工作区中，构建脚本将相邻 ESP-IDF 工程 `../prog_PCB_ESP_IDF/main/` 的界面、设置、传感算法和协议编译为 WebAssembly。`simulator.c` 提供时钟、模拟外设和数据源。`page.html` 与 `client.js` 提供浏览器外壳。`index.html` 是生成的交付文件。

在完整工作区的模拟器目录运行 `python3 build.py` 重新生成单文件，构建环境需在 PATH 中提供 Emscripten 的 `emcc`。使用 `node verify.mjs` 验证页面导航、传感器质量门控、随机事件、报文应答与持久化。打开页面时可附加 `?seed=1729` 复现事件与传感噪声的随机序列。

## 三版并行维护

| 版本 | 工程 |
| --- | --- |
| MicroPython | `Program/prog_PCB_test/` |
| ESP-IDF C | `Program/prog_PCB_ESP_IDF/` |
| HTML 模拟器 | `Program/prog_PCB_HTML/` |

页面导航、交互、设置字段、传感算法与 LB 协议变更都应核对三版。浏览器复用的 C 代码修改后需重建 `index.html`，MicroPython 的对应逻辑同步更新。端口、驱动和部署命令按各自工程维护。