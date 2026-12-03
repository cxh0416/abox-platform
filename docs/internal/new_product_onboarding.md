# 标准 STM32F105 / EC800 产品接入（内部）

内部资料，不作为业务对接协议对外交付。

公共 MQTT V4 和冻结 Boot ABI 保持原合同。产品显式声明身份、Profile、业务 handler、状态 provider、Config codec、版本和安全策略。业务协议不进入平台公共服务。

## 构建与运行入口

App CMake 使用 `abox_platform_attach_standard_app(target PRODUCT_CONFIG_DIR dir SCHEDULER BAREMETAL|FREERTOS)`。标准硬件细节留在 `targets/stm32f105_ec800_v1`，产品保留 CubeMX 启动、特殊外设及执行器。

运行时显式初始化 AT、RX ring、MQTT bridge/runtime、Enrollment、维护、Cloud 和 Boot V2 App，然后调用 `ABoxAppService_Init`。裸机主循环调用 `ABoxAppService_Poll`；FreeRTOS 由唯一通信 owner 调用。中断只投递 RX 或事件，其他任务不能直接轮询 AT。

V4 新接入必须复用这个运行入口，不得在产品主循环另写 AT/OTA/入网调度、RX 恢复或模组重启状态机。产品仅提供回调、硬件端口和业务准入。物理复位完成后，公共入口等待 `restart_rx` 成功才通知 AT 和各 owner；UART 失败保留复位证据并按已有间隔重试，普通 UART 重启不冒充物理复位。共享工作区的产品通过可选 `ota` 回调接入既有借用保护；未提供时沿用标准 Boot V2 Task，不得在主循环再调用第二次。顶飞翼的 `wing_app_service.c` 是裸机薄适配示例，清扫车的 `cloud_service.c` 是通信 owner 示例。

OTA 绑定要求同一 AT 对象和已经完成本地初始化的 MQTT bridge，不要求 MQTT 已联网。产品必须检查基础通信初始化和 OTA 绑定结果。OTA 初始化失败可局部禁用；基础通信初始化失败则停止通信服务，MCU 本地安全任务继续运行。`ABoxBootV2App_IsInitialized` 只表示本次启动绑定成功，不表示 CA/UFS 或网络就绪；初始化前和失败后的 Task、Start、查询及迟到回调均安全返回。每次 Init 尝试都会失效先前的就绪状态，产品在绑定失败前可用 `Init(NULL, NULL)` 显式失效；Init 只用于启动或已排空的空闲会话，不得用于取消活动下载。

`ABoxAppServicePort` 按产品声明的先后关系轮询 runtime/transport，托管 ready 边沿和模组恢复。`before_cloud` 可暂停连接推进；维护、Enrollment 或 OTA 占用时禁止模组重置。重置前先投递 NETWORK_CHANGED 使旧连接状态和 operation 失效，再重启电源轨。产品回调负责业务安全撤销、配置准入和网络准备。

`ABoxAppService_Poll` 和 AT 的 `tick_ms` 使用同一个可回绕的毫秒时钟。公共入口在 UART 接收和前序工作之后重新取时，再调用带时间参数的回调。产品在单个回调内执行耗时操作后也应重新取时，再用它检查期间产生的事件或推进超时状态机。

## Cloud 与维护

`ABoxCloudService` 统一 Manifest → Heartbeat → State、响应、sync_state、事件、周期调度及精确 operation/generation 回执。`ABoxCloudServicePort` 在 Flash 中注册报文 provider、transport 和产品完成回调。响应先确认，再发送同 requestId 状态；断连和旧回执不能完成新 operation。产品动态遥测仍由产品提供。

`ABoxCloudRoutes` 注册公共 Topic 路由；产品继续使用各自 Profile descriptor 与 handler。内部 Topic/报文由产品协议适配器处理。公共内部响应 encoder 保持既有报文及响应码。队列使用调用方静态 records、stride 和 capacity；不分配 heap。新增 V4 请求、参数级分类、持久幂等/UFS、能力/报告编码与授时适配见[公共组件接入](mqtt_v4_components.md)；既有送餐/清扫磁盘 codec 和产品控制流程须显式迁移。底盘、清扫车已替换旧 bootstrap/TX 跟踪状态，不能并存第二份缓存。可选 deferred sync storage 由调用方提供至少 65 字节。

`ABoxMaintenanceService` 组合 trial、executor、发布证明和 ConfigStore。产品提供安全准入、候选校验、证明类型、配置快照及写入回读 callback。Commit 检查 session、阶段及期限；候选保存失败只尝试一次稳定快照恢复，恢复失败保持明确失败/占用，不能报告提交成功。Config V5/V3/V2 的字节布局分别由三产品负责。

## OTA 和资源

内部包络与响应复用 `ABoxCloudInternalV2`、`ABoxCloudResponse`，产品保留Topic、动作参数和错误映射。`Open` 仍执行既有严格校验；对已有大小写不敏感、数字timestamp和有界requestId兼容路径，`Read` 从已解析root读取借用字段并返回错误阶段，不能借重构收紧旧设备报文准入。`Close` 只用于 `Open` 持有的root，`Read` 不持有root。

响应可通过 `EncodeResult` 回调直接向调用方缓冲区打印result，不需要第二份产品大小的序列化缓冲。现有 `Encode` 的NULL result仍默认为 `{}`；产品既有 `null` 或字段缺省由适配层保持，响应队列、超长回退、回执与副作用时序不由编码器接管。三产品兼容验证与范围见[内部编解码收敛记录](internal_v2_codec_convergence.md)。

已有 `uint64_t` 时间戳和 JSON result 的响应使用 `ABoxCloudResponse_EncodeU64`。直接组装 cJSON 时用 `ABoxMqttV4_FormatInteger` 生成十进制文本，并通过 `cJSON_AddRawToObject` 写入数字时间戳和 `uptimeMs`。平台 CTest 和 V4 产品预检扫描公共及相应产品的生产源码，检查精简 C 库不支持的 64 位 printf 格式及常见的 cJSON 浮点路径。

公共 V4 的 `timestamp` 和 `expiresAt` 沿用冻结向量的安全整数上界。使用正式工具链验证编码器和最终 JSON 的步骤见 [F105 目标库整数序列化回归](../../tests/target_nano/README.md)。

`ABoxBootV2Ec800Adapter_BindServices` 使用同一 AT 和 MQTT bridge，绑定 MQTT 暂停、停止、workspace 借还及客户端。App OTA 继续使用现有 Boot V2 状态机；产品保留版本、artifact/Flash 合同、专用传输缓冲区和安全 callback。暂停、借还与网络恢复必须由通信 owner 执行。

固定故障邮箱、最小 heap/stack 和 Flash 页布局通过产品 linker 与发布合同校验。公共 callback table 使用 const Flash 存储；新服务不得复制产品 payload。`tools/service_stack_budget.json` 声明已知 owner 调用链及保留量，公共构建收集 `.su` 并在发布前检查。静态栈估计不能代替运行时高水位测量。

## 正式发布

统一入口：`tools/build_product_release.ps1 -ProductRoot <path> -AppVersion <version>`。产品必须提供 `tools/release_entry.json` 显式身份、版本参数及产品发布脚本，并提供 `tools/release_contract.json`。禁止从目录推导产品身份。

正式 App 从首版起采用 `产品名-MAJOR.MINOR.PATCH-vN`，按构建目标选用 `-v1`、`-v2` 或 `-v3`。制品和台架验证按[App 软件版本与板型后缀](../PLATFORM_CONTRACT.md#61-app-软件版本与板型后缀)执行。

流水线只构建 App，消费冻结 `ABox_Boot.bin`，生成原有兼容清单；暂存验证冻结 Boot 哈希、向量、版本、App/State/配置边界、完整拼接及清单一致性，执行产品额外校验后整体替换。任何失败保留或恢复原 dist。底盘额外通过 `tools/artifact_store.py` 管理替换。正式状态只由 dist 清单和实际哈希确定。

## 验证与证据

公共改变只测一次；产品测 Profile、codec、证明、安全 callback 和幂等差异。三产品在整合点运行 Release 和资源检查。新修改/失败只重跑受影响部分，不重复擦配置、入网或踢 Broker。

### V4 统一预检与空板基线

上板前运行 `tools/test_v4_product.ps1 -ProductRoot <产品> -ServiceRoot <服务端源码> -Product <固定产品标识> -PacketTest <报文测试程序> -IdentityTest <入网测试程序> -LifecycleTest <运行入口测试程序>`。入口复用平台、产品的 CMake/CTest，并将产品测试程序 `--describe` 导出的实际生产编码报文和入网身份交给服务端现有硬件合同、Topic 订阅及协议适配器检查。导出至少包含 Manifest、Heartbeat、完整 State 的 Topic、QoS、retain 和 payload，以及 `hardwareContract`、`tlsProfileId`、`requirePsk`。预检只读服务端源码的默认产品注册表，不连接生产数据库或 Broker；不能替代部署版本和真实收发检查。

`LifecycleTest` 必须编译实际产品适配与公共 `ABoxAppService`，覆盖 UART 停止/启动失败、物理复位后恢复、普通 UART 故障、业务/OTA 工作区占用，以及产品声明的轮询顺序。不得以一个手写的“已接入”标记代替运行测试。公共回归负责 HTTP blocked → owner 恢复 → 同一请求继续，以及分块 UFS 累计长度和 OTA TLS 策略；产品测试负责真实回调绑定。这样新产品接入不会只通过报文检查就上板。

无原固件保留要求的测试板，首次验收必须整片擦除 MCU Flash，不能把保留配置的升级场景当作空板测试。STM32F105RC 统一使用：

同一产品、硬件合同的入网审批流程验收通过一次后，常规修复和公共入口迁移保留已入网配置，通过 OTA、异常恢复及受影响回归验证，不因每个固件版本重新全擦或要求管理员重复审批。只有变更首次入网、身份/凭据持久化或审批绑定行为，才对相应空板路径补测；已有验收结论和仍需验证的差异应分别记录。

```powershell
python tools/factory_flash_stm32f105.py --serial <探针序列号> --uid <三个UID字的24位十六进制> --dll <JLink_x64.dll> --app <App.bin> --version <App版本>
```

入口先验证冻结 Boot、App 边界/向量/版本和 MCU 身份，再调用整片擦除，逐块验证全部 256 KiB 为 `FF`；烧录后读回比较 Boot/App，并在首次启动前验证剩余 Flash、Boot State A/B 和配置页仍为空。失败不继续编程或启动。该流程不备份旧固件，不能用于要求保留现场数据的设备。

MCU 全擦不包含 EC800 UFS 和服务端 UID 登记。验收需明确这两个边界：UFS 双副本日志的损坏、重启恢复由公共回归和独立持久化场景验证；既有 UID 的重新入网必须通过真实新申请和审批，不得直接删除服务端记录或绕过审批。只有实际清理并验证过的存储，才可声明为空。

人工审批等待期间也要覆盖 HTTP 清理失败：客户端进入 blocked 后，公共入网服务必须向 AT core 发出隔离信号，由已有模组恢复机制在准入允许时执行物理恢复；不能只在 `Http_Ready` 前永久等待。模组恢复后重新校验证书文件，并保留既有 requestId/pollToken 继续同一申请，不重新申请或复用其他审批。首次 MQTT 成功保存凭据后，再验证不复位 MCU 直接 OTA。

空板实测按顺序覆盖：无有效配置时禁止默认 MQTT → 新入网申请/人工审批 → 首次 MQTT 连接、订阅、发布证明 → 凭据保存并回读 → 服务端实际接收 Manifest/心跳/状态 → 紧接着执行正式 OTA → 独立查询目标版本及 Boot `CONFIRMED` → 重启后凭据、幂等日志恢复。入网后首次 OTA 前不插入额外复位，以覆盖共用 TLS 上下文从入网切换到下载。保留配置的 OTA/重启属于后续独立场景。空板流程不发送业务动作命令；运动与断电恢复需要各自具备条件时另行验收。

入网与 OTA 共用 SSL context 1，但策略不同：入网显式启用证书有效期检查；现有 OTA 保留模组的有效期容错策略，下载器必须显式设置 `ignorelocaltime=1`、`ignorecertitem=1` 和完整 cipher 集，不能依赖重启后的默认值。`ignorecertitem=1` 只忽略有效期过期，CA、签名和其他证书项不因此关闭（[移远 SSL 参数说明](https://www.quectel.com/content/uploads/2024/02/Quectel_EC200UEG91xU_Series_SSL_Application_Note_V1.2.pdf)）。OTA 不以证书有效期作为拒绝条件这一限制仍然存在；该策略不能解释为所有证书校验均已通过。

主机、ARM、标准板与实车证据分开记录。标准板没有整板电源控制，不能声称冷上电/pre-App 问题已验收；Broker kick 不能代替完整蜂窝断网，ready 状态不能代替持续 OTA 下载与恢复。COM3 为 485 业务接口。正式打包不表示现场 OTA、机械运动或反馈已验收。

此前阶段设计和记录见 [归档](history/2026-09-30-new-product-onboarding-pre-close.md)；原始证据与既有哈希保持不变。
