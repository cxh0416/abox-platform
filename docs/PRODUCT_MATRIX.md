# A-Box 产品接入矩阵

## 当前状态

| 产品 | 发布板型 | 运行方式 | 构建基线 | OTA/Boot 状态 | 产品专属边界 |
|---|---|---|---|---|---|
| 中天飞翼、乐聚飞翼 | V1/GD32，V2/STM32 | 裸机 | CMake | 公共 Boot V2，UFS | 顶飞翼 CAN 与安全停止状态机 |
| `LockCtrlBoard_cheweishi` | STM32F105R / LQFP64 | 裸机 | CMake | 公共 Boot V2，UFS | 锁板 RS485 与温度总线 |
| `Meal_Delivery_Vehicle` | V1/GD32，V2/STM32 | 裸机 | CMake | 公共 Boot V2，UFS | 双锁 RS485/MQTT |
| `Patrol_Vehicle_Chassis` | V1/GD32，V2/STM32 | FreeRTOS | CMake | 公共 Boot V2，UFS | 底盘运动、转向与配置恢复页 |
| `Sweeper_VCU` | V1/GD32，V2/STM32，V3/GD32 | FreeRTOS | CMake | 公共 Boot V2，V1/V2 用 UFS，V3 用 NOR | VCU 任务、IWDG、双 CAN |
| `CageDumper` | V2/STM32 | FreeRTOS | CMake | 公共 Boot V2，UFS 台架候选 | 8 路输入与电机 CAN |
| `rolling_door` | V2/STM32 | 裸机 | CMake | 公共 Boot V2，UFS | RS485、卷帘与继电器 |
| `Airport_vehicle` | STM32F105R / LQFP64 | 裸机 | CMake | 旧 Boot 通过 HTTP 下载，待迁移 | 遥控、驱动、CAN、EC800 |

表中的板型取自产品构建目标和已有发布清单。V1、V2、V3 的 MCU 及 App 后缀见[公共发布合同](PLATFORM_CONTRACT.md#61-app-软件版本与板型后缀)。公共 Boot 目标消费相应板型的冻结制品。待迁移的旧 App 和 Boot 按下文处理。

## Boot V2 地址合同

| 区域 | 地址范围 | 合同 |
|---|---|---|
| Boot 代码 | `0x08000000..0x08007EFF` | 不得覆盖描述符 |
| Boot 描述符 | `0x08007F00..0x08007FFF` | 256 字节只读描述符，ABI 1 |
| 公共 Boot App 地址上限 | `0x08008000..0x0803E7FF` | 最大 `0x36800` 字节；产品可收紧，不能直接作为产品 App 链接或发布上限 |
| Boot State A | `0x0803E800..0x0803EFFF` | Boot State V3 A 页 |
| Boot State B | `0x0803F000..0x0803F7FF` | Boot State V3 B 页 |
| 产品配置 | `0x0803F800..0x0803FFFF` | 保持各产品已有数据布局 |

公共 Boot 支持的范围不代表每个产品都可将整个范围用于 App。以下是各产品当前 App 链接脚本声明的范围；发布时还须核对该产品的发布合同、OTA 大小限制及专属保留区，采用适用的收紧限制。

| 产品 | App 链接范围 | 链接容量 | 其他限制与差异 |
|---|---|---:|---|
| `Top_Flying_Wing` | `0x08008000..0x0803E7FF` | 218 KiB | 以产品发布合同为准 |
| `LockCtrlBoard_cheweishi` | `0x08008000..0x0803E7FF` | 218 KiB | 以产品发布合同为准 |
| `Meal_Delivery_Vehicle` | `0x08008000..0x0803DFFF` | 216 KiB | 发布合同限制 216 KiB；App 的 `boot_cfg.h` 大小上限为 218 KiB |
| `Patrol_Vehicle_Chassis` | `0x08008000..0x0803DFFF` | 216 KiB | `0x0803E000..0x0803E7FF` 是产品配置恢复页，不能作为 App 链接空间 |
| `CageDumper` | `0x08008000..0x0803DFFF` | 216 KiB | 发包与 OTA 都采用此上限。公共 Boot 安装时会擦除 `0x0803E000` 配置恢复页，App 在启动 OTA 前先完成配置恢复 |
| `Sweeper_VCU` | `0x08008000..0x0803E7FF` | 218 KiB | App 的 `boot_cfg.h` 和发布合同上限均为 218 KiB |

链接范围不能证明产品专属页在 OTA 或维修过程中保持不变；擦写范围和恢复行为须按实际使用的冻结 Boot 与产品实现核对。

[Flash 布局检查脚本](../tools/validate_flash_layout.ps1)默认检查配置恢复页；没有恢复页的产品须指定 `-NoConfigRecovery`，需要较小 App 上限时还须指定结束边界 `-ExpectedAppEnd`。检查时使用产品固定的平台版本；旧版本脚本可能不支持这些参数。

工厂或维修 Full 包可以包含 Boot、描述符和 App，但不得写入 Boot State A/B 或产品配置页。

## 当前公共 Boot 发布线

| 目标 | 冻结 Boot 版本 | OTA 介质 | 描述符特性 |
|---|---|---|---|
| V1/GD32 | `abox-boot-2.3.0-gd` | EC800 UFS | ABI 1，`0x0000000F` |
| V2/STM32 | `abox-boot-2.3.0` | EC800 UFS | ABI 1，`0x0000000F` |
| 清扫车 V3/GD32 | `abox-boot-2.3.0-gd-v3-nor` | 板载 NOR | ABI 1，`0x0000001D` |

以该产品发布清单冻结的 Boot 版本和摘要为准。平台从 `get_info` 核对板型、`otaScheme`、`otaDownloader=app`、描述符及 `otaReady=true`，再匹配 OTA 制品。

## 旧架构迁移限制

`Airport_vehicle` 以及仍在使用旧私有 Boot 的历史设备，由 Boot 执行 HTTP 下载，App 写旧 OTA 请求页。这些设备切换公共 Boot V2 前必须：

1. 在 App 中接入 CA/UFS 下载、镜像校验、稳定槽初始化和 Boot State V3；
2. 调整内部 OTA 协议和 `get_info` 能力字段；
3. 明确旧设备是否允许一次性线刷 Full 包；
4. 完成真实设备上的安装、断电恢复、试运行确认和回滚测试；
5. 完成后再删除产品私有 `boot/`。
