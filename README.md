# A-Box 公共固件平台

当前平台版本为 `0.3.0`。平台提供可复用固件组件、ABox 硬件接口及对应 MCU 的厂商库和 Boot 工程。

公共组件、硬件接口、公共 MQTT 规则和 Boot 在本仓库维护；各产品仓库维护业务 Profile、产品配置和交付脚本，并固定平台提交。[内部协议文档中心](https://github.com/cxh0416/protocol-docs) 同步登记的源协议，不取代本仓库的协议维护入口。

## 目录说明

- `components/core/include/`、`components/core/src/`：产品配置校验、硬件回调端口和平台版本接口。
- `components/board_io/`：可选的通用板载 I/O 状态组件；板型映射见 [内部说明](docs/internal/board_io.md)。
- `components/boot_v2/`：Boot State V3、描述符、故障邮箱、App 下载端和 Boot 安装端。
- `hardware/api/`：平台自有串口、EC800 串口、CAN 和 MCU 标识接口；Flash、时基和板载 I/O 复用既有平台 Port。
- `hardware/mcu/`、`hardware/boards/`：MCU 驱动适配与板卡初始化、引脚配置；接入方式见[硬件库说明](hardware/README.md)。
- `vendor/`：固定版本的 STM32F1 HAL 1.1.10 和 GD32F10x 固件库 2.7.0 及其来源、许可说明。
- `components/ota/`：当前 HTTPS/UFS 下载器；旧架构 EC800 AT 与直接写 Flash 组件位于 `components/legacy/ota/`。
- `components/ec_power/`：EC800 上电、关机和重启时序。
- `components/cjson/`：平台统一使用的 cJSON。
- `components/rtt/`：仅显式接入的 SEGGER RTT 调试输出，使用方法见 [RTT 内部说明](docs/internal/rtt_debugging.md)。
- `cmake/`：产品 App、旧 Boot 和 Boot V2 的 CMake 接入函数。
- `targets/stm32f105_abox_boot/`：完整、可独立构建的公共 Boot 工程。
- `targets/gd32f105_abox_boot/`：独立的 GD32 Boot 工程；当前验证范围和 OTA 限制见[目标说明](targets/gd32f105_abox_boot/README.md)。
- `examples/f105_app/`：F105 板级硬件的一次接入及双 MCU 最小构建示例。
- `tests/`：公共组件主机测试。
- `tools/`：Flash 布局、产品矩阵、基线和产品发布校验工具。
- [底层 SWD 调试工具](docs/internal/jlink_swd_debugging.md)：常规 J-Link/GDB 连续读取失败时使用公共脚本切换到 CoreSight AP/DP 访问。
- `docs/`：平台合同、公共 MQTT V3/V4 协议、V4 Registry、产品迁移矩阵和基线记录。

编译缓存统一放在根目录的 `build/` 下：主机测试复用 `build/host/`，公共 Boot 复用 `build/boot/Release/`（或 `Debug/`）。这些目录不属于平台源码。

## 公共 Boot

公共 Boot 目标适用于 `STM32F105RCT6 + EC800` 的 `abox_stm32f105_ec800_v1` 硬件合同。当前冻结版本为 `abox-boot-2.3.0`：

- Boot：`0x08000000..0x08007FFF`；
- 描述符：`0x08007F00..0x08007FFF`；
- 公共 Boot 支持的 App 上限：`0x08008000..0x0803E7FF`；各产品实际链接和发布上限可能更小，见[产品接入矩阵](docs/PRODUCT_MATRIX.md)；
- Boot State A/B：`0x0803E800`、`0x0803F000`；
- 产品配置页：`0x0803F800`；
- 冻结产物：`targets/stm32f105_abox_boot/dist/ABox_Boot.bin`；
- SHA-256：`981409ef107d5f5c56a1a80fce107c0292e2c1165668c0279ba6158f24a61c63`。

Boot 不连接业务平台，也不下载网络固件。产品 App 负责 HTTPS、CA、EC800 UFS 和 OTA Topic；Boot 只负责安装、试运行确认和回滚。

## 产品接入

产品 App 通过 Git 子模块固定平台提交，并在自身 CMake 中调用：

```cmake
add_subdirectory("${CMAKE_SOURCE_DIR}/../platform" abox_platform_build)
abox_platform_attach(Product_App)
abox_platform_attach_boot_v2_app(Product_App)
abox_platform_attach_standard_port(Product_App HARDWARE stm32f105_ec800_v1)
```

标准 Port 接入为可选项，仅适用于引脚和 EC800 电源接线符合 `stm32f105_ec800_v1` 的 App；其他板卡提供自己的 Hardware Contract/Port。它使用产品 `boot_cfg.h` 的 Flash 布局，不定义输出的业务含义。当前 Platform 已有 MQTT V4 Registry、transport/runtime、Enrollment 和 Boot V2 基础组件；Cloud 编排、产品 Profile/状态/业务及发布包装仍有产品侧代码。新项目接入与迁移门槛见[内部实施说明](docs/internal/new_product_onboarding.md)。产品仓库不得复制公共 MQTT 协议，也不得复制或局部修改公共 Boot。

正式公共基线为 [MQTT V4](https://github.com/cxh0416/abox-mqtt-contracts/blob/release/docs/protocols/A-BOX设备公共MQTT协议-V4.0.md)；[MQTT V3](docs/protocols/A-BOX设备公共MQTT协议-V3.0.md) 仅供尚未整批迁移的存量项目使用。V4 设备单版本运行，跨项目迁移期间由平台同时保留 V3/V4 Handler。

公共规范、产品业务协议及 [V4 Registry](https://github.com/cxh0416/abox-mqtt-contracts/blob/release/docs/protocols/v4/registry.json) 在 [A-BOX MQTT V4 协议仓](https://github.com/cxh0416/abox-mqtt-contracts) 维护。本平台引用[协议基线 `v4-2026.11.20`](https://github.com/cxh0416/abox-mqtt-contracts/tree/becfe62778b77a50737fa3e2d2964edc7d0e07b4)。在平台根目录运行 `python tools/validate_mqtt_v4.py` 可离线校验随平台维护的 Core 和固定向量副本。用 `--contracts ../ABox_MQTT_Contracts` 可进一步核对同一基线的原始字节。

V4 App 公共组件提供请求准入、参数级操作分类、持久幂等、EC800 UFS 双副本日志、Manifest/Report 编码、同步集合、重连退避及内部授时适配。接口、资源和旧存储格式迁移边界见[内部组件接入说明](docs/internal/mqtt_v4_components.md)。各产品通过显式接入采用这些组件，既有控制和存储格式保持产品合同。

新操作表、C 描述符和 JSON Registry 可通过统一[主机校验入口](docs/internal/mqtt_v4_registry_validation.md)核对完整合同；旧 Schema 1 描述符继续兼容，并明确标注有限校验范围。

`Top_Flying_Wing`、`LockCtrlBoard_cheweishi`、`Meal_Delivery_Vehicle`、`Patrol_Vehicle_Chassis`、`Sweeper_VCU`、翻笼车 V2 和卷帘货柜 V2 使用公共 Boot。`Airport_vehicle` 和仍运行私有 Boot 的历史设备按[产品接入矩阵](docs/PRODUCT_MATRIX.md#旧架构迁移限制)迁移。

## 构建与验证

```powershell
cmake -S . -B build/host -G Ninja -DBUILD_TESTING=ON
cmake --build build/host
ctest --test-dir build/host --output-on-failure

powershell -ExecutionPolicy Bypass -File .\targets\stm32f105_abox_boot\tools\build_release.ps1
python .\targets\stm32f105_abox_boot\tools\verify_boot_artifact.py `
  .\targets\stm32f105_abox_boot\dist\ABox_Boot.bin
```

构建、主机测试和 MQTT 确认都不能替代真实设备上的 Boot 跳转、UFS 安装、断电恢复、试运行确认和回滚验收。
