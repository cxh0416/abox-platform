> 内部资料，不作为业务对接协议对外交付

# UFS 日志恢复验证

## 1. 主机回归

2026-12-08 在 Windows 原生环境复用 `build/host`。先注册四组 CTest 并运行原实现，首写槽 0 的 0 字节残片使冷启后的 `Status == 1` 断言失败。修复后四组通过。

| 场景 | 修前 | 修后 |
| --- | --- | --- |
| 首写槽 0 残片、槽 1 缺失 | 冷启未进入 READY | 0–599 字节的 600 个前缀均恢复，两份写入并读回后持久化标记，进入 READY |
| 槽 0 有效、首写槽 1 截断 | 600 个前缀均恢复 | 600 个前缀均从槽 0 的序号继续恢复，进入 READY |
| 已用或未知标记，0、1 或 2 个槽缺失且其余槽截断 | FAILED | FAILED，0 次覆盖，0 次标记写入 |
| virgin 标记且两槽均截断 | FAILED | FAILED，0 次覆盖，0 次标记写入 |

原有 2,464 个重启与写入前缀切点继续通过。全量 CTest 输出 `100% tests passed, 0 tests failed out of 175`。MQTT V4 校验默认模式和 `--contracts ../ABox_MQTT_Contracts` 模式均通过。MQTT V4 有效和无效向量各 5 条，Number 有效 7 条、无效 6 条，Core Registry 有 0 个产品 profile。

## 2. TLC 结果

使用系统默认 Node `v24.22.3`、OpenJDK `22.0.2` 和 TLC `2026.12.06.053005`。两个配置均返回 0，TLC 均报告 `Model checking completed. No error has been found.`，待探索队列为空。

| 配置 | 不同状态 | 状态图转换 | 反例 | 通过规则 |
| --- | ---: | ---: | ---: | --- |
| [主模型](UfsJournal.cfg) | 216 | 479 | 0 | `TypeOK`、`RetainVisibleRecord`、`ReadyHasTwoVerifiedCopies`、`FreshLoadCanRecover`、`NoDeadlock` |
| [健康恢复](recovery.cfg) | 78 | 78 | 0 | `TypeOK`、`RetainVisibleRecord`、`ReadyHasTwoVerifiedCopies`、`NoDeadlock`、`EventuallyReady` |

[模型](UfsJournal.tla)使用一个未过期请求、非回绕序号的抽象和一次可能留下短前缀的写入，允许步骤间冷启。恢复配置从 22 个不同初态验证健康 I/O 和标记写入成功时最终进入 READY。主机用例验证两槽同时截断和标记不可判定时拒绝重建。真实 EC800 断电行为和 OTA 验收需匹配台架记录。[台架验收](../../v4_common_maintenance.md#正式-ota-的台架验收)

## 3. 复跑与状态图

在平台根目录按用户级 `verify-abox-platform` Skill 验证 `JAVA` 和 `TLA2TOOLS`，解析已安装的 `$statechart`，使用默认 `node >= 22.18`。将 `$out` 设为 `build/` 下的新输出路径。

```powershell
$journal = (Resolve-Path docs/internal/verification/ufs_journal).Path
node --disable-warning=ExperimentalWarning $statechart "$journal/UfsJournal.tla" --view "$journal/view.mjs" --out "$out/main"
node --disable-warning=ExperimentalWarning $statechart "$journal/UfsJournal.tla" --config "$journal/recovery.cfg" --view "$journal/view.mjs" --out "$out/recovery"
```

主模型图由 `statechart.ts` 生成，同一图节点内的 64 条转换折叠，`view.mjs` 未主动隐藏转换。恢复配置的图可用第二条命令重建。

```mermaid
---
title: "EC800 UFS 双副本提交与恢复"
---
stateDiagram-v2
  s0: 冷启扫描双文件
  s1: 写第一份
  s2: 读回第一份
  s3: 冷启读到首次残片
  s4: 写第二份
  s5: 读回第二份
  s6: 空表可用
  s7: 预留已持久化
  s8: 最终响应可重放
  [*] --> s0
  s0 --> s1: 标记为初次使用且至少一份缺失 or 选择最新有效副本
  s1 --> s0: 冷启动 or 写入中掉电
  s1 --> s2: 完整上传
  s1 --> s3: 写入中掉电 or 冷启动
  s2 --> s0: 冷启动
  s2 --> s4: 长度与 CRC 通过
  s3 --> s1: 标记为初次使用且至少一份缺失
  s4 --> s0: 冷启动 or 写入中掉电
  s4 --> s5: 完整上传
  s5 --> s0: 冷启动
  s5 --> s6: 读回并确认初始化标记
  s6 --> s0: 冷启动
  s6 --> s1: 预留一个请求
  s5 --> s7: 读回并确认初始化标记
  s7 --> s0: 冷启动
  s7 --> s1: 提交最终响应
  s5 --> s8: 读回并确认初始化标记
  s8 --> s0: 冷启动
```
