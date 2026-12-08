# EC800 MQTT transport 接入合同与现状差异

本文是内部实现记录，不属于 MQTT V4 对外协议。产品名称只用于核对接入差异，不参与 Platform 构建或运行时分派。

## 三产品现有行为

| 行为 | 巡防底盘 | 送餐车 | 清扫车 | 公共实现要求 |
| --- | --- | --- | --- | --- |
| 调度 | FreeRTOS | 裸机 | FreeRTOS | 由产品轮询，不创建任务 |
| MQTT RX 缓冲区 | topic 128、payload 1152、行 704 字节 | topic 128、payload 1281 字节；公开报文上限 1024、内部报文上限 1280 | topic 128、payload 1152、行 704 字节 | 缓冲区由产品提供；长度限制由产品回调判定，不内置 Topic 语义 |
| 接收交付 | UART 字节流和 AT 事件；跨行 JSON 收集，待处理消息单槽 | AT 事件；跨行 JSON 收集，内部大报文单槽 | UART 字节流和 AT 事件；跨行 JSON 收集，待处理消息单槽 | 仅 UART/AT 所有者分流一次；回调携带明确长度，溢出和超时拒绝 |
| 发布 | `QMTPUBEX`，单个在途发布，`pub_ok_seq` | 同左；应用层按响应、心跳、日志优先级调度 | 同巡防 | 返回提交结果；后续事件区分发送完成和 QoS1 确认，并携带操作标识 |
| TLS | 公共 runtime 管理，MQTT SSL context 2 | 现有产品 Core 内置 TLS 编排，待改由公共 runtime/trial 管理 | 公共 runtime 管理，MQTT SSL context 2 待实机确认 | transport 不持有证书策略或产品 Flash 布局 |
| OTA 共享资源 | 现有 MQTT 缓冲区可给 OTA 使用 | OTA RAW 传输另有静态缓冲区 | 现有 MQTT 缓冲区可给 OTA 使用 | 通信静止后显式借出，归还后清理 RX 状态；OTA RAW 不进入 MQTT 解析器 |

当前三个产品仍编译私有 MQTT Core。此表固定替换前的行为，不能作为已完成公共 transport 接入的证据。

## 接收边界

`ABoxMqttEc800Rx` 已作为独立 Platform 组件加入，但尚未由产品启用。长度式 `+QMTRECV` 可交付包含 CR/LF 和二进制字节的 payload；旧式 JSON/引号拼帧须显式开启兼容模式。`ABoxEc800At_SetMqttReceiver` 在 AT 字节入口识别 MQTT URC，将完整报文交给该解析器；OTA RAW 所有权优先。超长帧按已知长度丢弃，截断或超时后锁定解析器并隔离 AT。只有 UART/AT 所有者确认旧数据排空或模组连接重置后，才可调用 `Reset` 重新接收。回调不得递归 Feed/Reset。

公共 transport 接入前需完成：将唯一分流点接入三个产品；连接、订阅、发布、重连与取消的操作代次；发布确认与迟到 URC 隔离；静态缓冲区借出/归还；三个产品的行为测试和 ARM 资源检查。清扫车 SSL context 1 由 HTTPS 入网及 OTA 使用，MQTT 使用 context 2；context 2 的模组能力和并行行为仍需实机确认。

## 公共 transport 接口

`abox::mqtt_ec800` 使用调用方静态缓冲区和配置字符串，不分配堆内存，不生成产品 Topic。AT owner 必须为 MQTT；`ABoxEc800At_SetMqttReceiver` 在唯一 AT 接收入口将 `+QMTRECV` 转给公共解析器，OTA RAW 仍由 AT 层优先处理。正常模式只按长度交付；旧式 JSON 拼帧由 `legacy_json` 显式开启。

`ABoxMqttEc800_Publish` 返回的是排队成功及操作标识。`QMTPUBEX` 的 QoS0 `msgid` 必须为 0；QoS1 使用非零递增 ID。回调的 `SUBMITTED` 表示 payload 已交给模组，`CONFIRMED` 表示收到对应消息 ID 的模组结果；两者均不能证明 Broker 或业务消费端已接收。发布超时或无法安全取消活动 AT 命令时锁定 AT，必须物理复位并调用 AT 与 transport 的复位入口后复用。

EC800E 手册将 `AT+QMTCFG="timeout"` 的 `<timeout_notice>` 定义为数据包传输超时的上报开关，`0` 请求关闭上报。公共配置传入 `0` 时，现场仍观察到 `+QMTPUBEX` 重传通知。`+QMTPUBEX` 和 `+QMTSUB` 的 `result=1` 都表示重传。收到与当前命令匹配的重传通知后，transport 按原来的发布或订阅时限等待终态。`result=0` 确认成功，`result=2` 表示失败。发布命令在等待 AT `OK` 时仍持有 AT 占用，匹配的终态可以兜底结束该 AT 命令。 [EC600E-CN 和 EC800E-CN MQTT 应用指导](https://forumschinese.quectel.com/uploads/short-url/kNSy9GeYyjfvP9OyHCLWOtqFMM8.pdf)

旧式 `+QMTRECV` 的引号包裹 JSON 有两种实际形式：内部引号带反斜杠，或内部引号原样输出。兼容解析器在首字节为 `{`/`[` 时按第二字节区分，原样形式按 JSON 嵌套结束交付，避免仅把首个 `{` 送给产品协议解析器。发布返回终态失败时 transport 请求关闭重连；若关闭无法确认则进入 BLOCKED，产品需重启模组后才能继续使用 AT。

`ABoxMqttEc800_Stop` 只有在 QMTDISC、QMTCLOSE 和迟到 URC 排空窗口结束后返回 1；返回 -1 表示状态不确定。配置更新只允许在 IDLE 或 PAUSED，工作区只允许在 PAUSED 且 AT 无未完成命令时借出，归还时重置 RX。runtime 提供可选 `mqtt_stop` 回调；产品接入时须使用此回调把关闭权交给 transport，避免 runtime 和 transport 双方各发一套 QMTDISC/QMTCLOSE。

同时接入公共 runtime 和 transport 时，runtime 的 `mqtt_modem_reset` 回调须在收到 `RDY` 后于关闭安全门期间复位 transport，再重用保存的配置。否则 transport 可先进入 CONFIGURING，导致 runtime 的配置更新被拒绝并停在 FAILED。

模组上电后 `CEREG` 可暂时为搜索中。transport 在配置阶段未建立 MQTT 会话，失败时进入重试等待，不发送此时无效的 `QMTDISC`/`QMTCLOSE`；已建立会话后的关闭仍按原有确认流程。

`QMTOPEN` 的 AT `OK` 只确认命令受理。若随后收到同一 client 的 `+QMTOPEN: <client>,-1`，模组明确报告 socket 未打开；transport 进入迟到 URC 排空及重试等待，停止时可释放该 client，不向未建立的会话发送 `QMTDISC`/`QMTCLOSE`。其他打开失败或结果不确定时仍按原关闭及隔离流程处理。现场 TLS 候选曾在此失败后因两条无效关闭命令返回 `ERROR` 而误隔离 AT；修复后候选失败由 trial 恢复原连接并返回原请求的最终结果。

当前独立主机测试覆盖正常连接、订阅、接收、发布、重复确认、关闭排空、断线重连、订阅失败、借还及发布超时后的锁定与复位。三个产品尚未启用该组件；这不是设备模组、Broker 或业务平台验收证据。

App OTA 的可选回调 `mqtt_stop`、`workspace_borrow`、`workspace_return` 允许下载器先等待 transport 关闭并排空，再借用既有传输缓冲区，完成或失败时归还后恢复 MQTT。未接入回调的旧产品仍走原有关闭流程；冻结 Boot 不参与此 App 侧变更。

## V4 首次建连时的 RI 初始化

清扫车、送餐车、巡防底盘、翻笼车、顶飞翼标准版和乐聚版通过 `ABoxMqttRuntimeOptions_V4Ec800()` 启用这项策略。普通通知无需通过 RI 唤醒这些 V4 产品的主控。首次建立 MQTT 连接前，runtime 查询 `AT+QCFG="urc/ri/other"`。模组报告已关闭时直接建连。若提示已启用，runtime 发送 `AT+QCFG="urc/ri/other","off"` 并再次查询，日志 `ri-other-off` 表示已读回关闭状态。

模组显式返回 `ERROR` 或 `+CME ERROR` 时记录 `ri-other-rejected`。查询正常结束但未读出预期模式时记录 `ri-other-readback`。这两种情况继续建连，本次模组运行期间的 MQTT 重连复用结果。`RDY` 清除缓存并重新核对。AT 超时、发送失败或收到不属于当前命令的结束标记时，沿用 AT 隔离和模组恢复流程。

## EC800E A10 平台授时的延迟构成

2026-11-26，GD32F105 V1 裸板使用 EC800E `EC800ECNLCR01A10M04`、同一张 LTE SIM、同一公网入口。模组读回 `QSCLK=0`、`urc/delay=0`、`urc/ri/other="pulse",120,1`。最后一项控制普通异步通知的 RI 提示脉冲。台架只改变这一项，在同一条长连接中往返切换，并核对设置读回。继电器和整车供电输出均关闭。

RAM 测试固件在 MCU 上记录 UART 请求帧末字节发完、响应通知首字节及末字节到达的时间。通过独立的管理网络校准 MCU 计数器与服务器时钟，单向拆分的对时区间半宽通常约 10–11 ms。整趟 RTT 由同一个 MCU 计数器直接测得。服务器按同一请求标识记录收包、写回，受控 MQTT 端点还记录对应的设备 PUBACK 和内核发包时间。

| 服务端发回响应至 MCU 收到 UART 通知首字节，中位数 | 普通通知 RI 脉冲 120 ms | RI 脉冲 20 ms | RI 关闭 |
| --- | ---: | ---: | ---: |
| 受控服务，TCP 小包回显 | 141 ms | 41 ms | 21 ms |
| 受控服务，TLS 1.2 PSK / MQTT QoS 1 | 167 ms | 66 ms | 46 ms |

受控 MQTT 服务在约 77 ms 后已收到模组对下行消息的 PUBACK。恢复 120 ms 提示脉冲后，MCU 才在该确认到达服务端约 90 ms 后看到串口通知。关闭、设为 20 ms、恢复 120 ms 均使串口通知的时刻相应改变。普通 TCP 的同连接对照也复现了这项固定开销。

真实服务复验使用隔离的 Mosquitto 2.0.18、已审批的测试身份、独立 SQLite 库和平台 `time_sync.handle_request`，保留身份查询、参考时钟检查、协议记录、发布和确认处理。下表为启用 Broker `TCP_NODELAY`、交替切换 RI 的同一条 TLS / MQTT QoS 1 连接。每组 20 笔，40 笔授时响应均为 `200`。各环节分别取中位数。

| 实测环节 | RI 脉冲 120 ms | RI 关闭 |
| --- | ---: | ---: |
| MCU 发完请求至平台处理函数收到请求 | 57.3 ms | 57.1 ms |
| 平台收到请求至响应写入本地套接字 | 20.5 ms | 20.7 ms |
| 服务套接字写出至 MCU 收到响应通知首字节 | 126.5 ms | 45.4 ms |
| 响应通知首字节至末字节，115200 波特 | 18.0 ms | 18.1 ms |
| MCU 端到端 RTT，中位数 / P95 / 最大值 | 222.9 / 231.5 / 232.4 ms | 140.9 / 156.8 / 403.0 ms |

平台单次取时中位约 2.5 ms，其余服务时间包括身份查询、SQLite 记录和发布调度。关闭 RI 后那笔 403 ms 的响应，从服务套接字写出至 UART 首字节约 299 ms，仍存在独立于固定提示脉冲的链路抖动。另一采样时段，台架 Chrony 参考年龄超过服务的 900 秒上限，处理函数按约定返回 `4003`。该时段单独统计。

在同一台 Broker 上切换 Mosquitto 的 `set_tcp_nodelay`，每次重新建立 TLS 连接，连接内交替切换 RI。四组各取 20 笔，上表的 40 笔包含在这 80 笔中，所有响应均为 `200`。

| MCU 端到端 RTT 中位数 | RI 脉冲 120 ms | RI 关闭 |
| --- | ---: | ---: |
| Broker 允许 TCP 合并小包 | 549.5 ms | 432.6 ms |
| Broker 立即发送小包，启用 `TCP_NODELAY` | 222.9 ms | 140.9 ms |

另以约 3 ms 的间隔观察 Broker 面向模组的 Linux TCP 套接字。在允许合包、RI 关闭的 12 笔复验中，每笔响应都在内核发送队列里等待。上一段 69 字节的数据得到 TCP 确认时，响应随即发出。等待中位数 290.5 ms，范围 285.0–292.3 ms，该区间内没有重传。切回立即发送后，另 12 笔有效响应从平台写出到内核报告已发送的中位数为 4.3 ms，范围 2.2–7.0 ms，MCU 端到端中位数回到 141.9 ms。模组在新连接上分别设置 `AT+QICFG="tcp/delay_ack",0` 和 `1`，保持 Broker 允许合包和 RI 关闭，往返中位数分别为 429.5 和 428.8 ms，各 12 笔。

这个 TCP 等待定位在台架 Mosquitto 面向蜂窝连接的发送套接字。线上部署模板包含 TLS 代理和 EMQX，确认线上是否有同样的等待，需要观测实际面向模组的套接字。蜂窝上、下行剩余的耗时还包含模组协议栈、无线调度和公网转发，本次测点不能分别量出这三项。[Mosquitto 配置说明](https://mosquitto.org/man/mosquitto-conf-5.html)

公共采样器每组三次，在一致的有效样本中选 RTT 最小的一笔，以服务端 UTC 加半个 RTT 估计接收时刻。单向等待不对称会影响该估计。立即发送时，相对于独立时间基准的中位偏差从 RI 120 ms 时的约 −46 ms 变为 RI 关闭时的约 −7 ms，后者落在单向测量的不确定范围内。板上原版清扫车 `1.3.83-gd` 在这两种设置下分别记录 `rtt=225 err=135 setup=38` 和 `rtt=140 err=92 setup=38`。结束 RAM 采样后再次启动原版，连续收到三个成功响应并接受授时，记录 `rtt=150 err=97 setup=38`。单位均为毫秒，`err` 是固件估算的误差上界。

清扫车、送餐车、巡防底盘、CageDumper 的本地源码均接入公共授时客户端。清扫车上述候选从实际写出正文末字节前计算往返，其他三处已检查的接入从请求排入发布时开始计时，产品日志横向比较时需计入这一区别。本次硬件结论覆盖 V1 上该 A10 固件。依赖 RI 引脚唤醒主控的板型还需核对唤醒接线、脉宽及主控就绪时间，再决定采用何种提示方式。

### 公共修复候选的同板复验

同一块 V1 再次预置 120 ms 脉冲，公共初始化自动将其关闭。清扫车候选在同一条蜂窝 TLS 连接上先自然完成一组，再以约 12 秒的组间等待采集序号 4–24。21 个连续请求全部与各自响应配对，服务端均返回 `200` 并收到 Broker PUBACK。板端 RTT 中位数 140 ms，P95 175 ms，最大 600 ms。这里统计每一笔有效响应；固件每组只采纳其中一笔。手动关闭 RI 的 20 笔基线中位数为 140.9 ms。

600 ms 出现在序号 10。C4 从请求入账到响应入账用时 7.52 ms，到发布受理诊断为 12.56 ms，到 Broker 的 PUBACK 回调为 15.30 ms。其余 20 笔请求入账至 PUBACK 的中位数为 14.83 ms。该回调确认发布侧的 Broker 已接收响应。

相邻请求还可约束这一笔的回程耗时。C4 记录 9→10、10→11 的请求间隔分别为 12241.776 和 1588.116 ms。第 9 笔是该组最优样本，第 10 笔最早在板端收到第 9 笔后 12000 ms 排队；第 11 笔最早在收到第 10 笔后 1000 ms 排队。两笔从排队到发送的实测准备时间均为 38 ms。因此第 10 笔从发出至 C4 入账最多约 204 ms，C4 入账至板端收齐响应至少约 396 ms，至多约 550 ms。这个区间来自两端各自时钟上的间隔和报文顺序，存在毫秒级计时误差；该时段 Chrony 无时钟阶跃记录。细分 Broker 下行发送、无线调度和模组内部通知仍需要额外测点。
