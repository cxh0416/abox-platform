> 内部资料，不作为业务对接协议对外交付

# Boot V2 已知问题

## 1. P0 候选镜像写完后 TRIAL 状态页保存失败

候选镜像刷写返回 `ABOX_BOOT_V2_INSTALL_OK` 后，Boot 保存 `CANDIDATE_TRIAL` 状态才会跳转。若新页短写，旧有效页仍为 `INSTALLING`。后续 `ABoxBootV2Boot_Task()` 轮询再次选择安装分支，已置位的 `g_attempted` 使其提前返回，本次启动既不补写状态页也不跳转。[Boot 启动流程](../../components/boot_v2/src/abox_boot_v2_boot.c)

TLC 遍历 28 个状态、61 条转换，违反 `HealthyPollHasRecovery` 的最短路径为 4 步。已有安装请求 → 保存 `INSTALLING` → 开始擦写 App → 写完并校验候选镜像 → 写 `CANDIDATE_TRIAL` 失败。

主机回放在新页写入 5 个字后注入写失败。恢复写能力后，连续 8 次轮询仍为 `INSTALLING`，安装 1 次、跳转 0 次。保留 Flash 并模拟 MCU 复位后进入 `TRIAL`，累计安装 2 次、跳转 1 次，随后 App 成功确认为 `CONFIRMED`。这条路径在候选镜像可读、状态页写入恢复后可通过复位恢复，未出现不可逆变砖。现场自动复位和恢复仍需台架验证。

现役 STM32 公共 Boot `abox-boot-2.3.0` 已冻结，由产品独立部署，App OTA 仅下发 App。本轮保留 Boot 源码与冻结产物的一致性，修复留待下一次公共 Boot 升版或 GD32 Boot 定型。[公共 Boot 基线](../../README.md#公共-boot)

届时拆分单次启动内禁止重复刷写镜像的门禁与有界重试补写 TRIAL 状态页的逻辑。主机测试覆盖短写、写全但读回失败、持续写失败，核对状态页选举、安装次数和跳转结果，并在匹配的真实台架完成 OTA 验收。[正式 OTA 的台架验收](v4_common_maintenance.md#正式-ota-的台架验收)
