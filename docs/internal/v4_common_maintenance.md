# V4 公共入网与运维合同

内部资料，不作为业务对接协议对外交付。

适用于声明公共 MQTT V4 的 A-Box 产品。产品登记固定身份、业务 Profile、硬件合同与 TLS profile；平台根据注册身份执行公共入网、在线、授时和运维，不按客户名称派生产品标识。产品业务动作与硬件安全由产品实现。

## 正式 OTA 的台架验收

所有 MQTT V4 产品在向在役设备下发新镜像前，用独立测试身份在匹配的测试板上走一遍真实平台 OTA。台架起点要匹配产品分支、板型和 MCU、实际 Boot、旧 App、模组及现场已保存的 MQTT 接入方式。升级保留测试板的配置。镜像使用准备正式下发的同一不可变 revision。

验收记录包含产品和分支、台架 VID、硬件和 Boot、起始 App 和接入方式、目标 App、镜像 SHA-256、OTA 任务号、新心跳时间、独立 `get_info` 请求号及读回结果。Boot V2 读回目标版本和 `CONFIRMED`。支持其他 Boot 的产品按其协议读回对应的安装确认及目标版本。涉及 MQTT 启动或接入变更时，再让主板与模组一起断电，复查新心跳、查询回包和持久接入配置。涉及接入迁移时还要验证试连失败后原配置重新上线。

同一候选包和相同现场起点可复用通过记录。SHA-256、产品分支、板型、Boot、旧 App 或接入方式发生变化时，重新验证受影响路径。每次正式下发前由执行者核对记录，缺少通过记录的车辆保持待下发。实际到车后逐台确认，再处理下一台。

采用标准设备 OTA 入口的 App 校验 `UFS:fw_ota_ca_v1.pem` 中的单张设备 OTA 根证书，并在内部 `get_info` 的 `data.result.otaCaProfile` 返回字符串 `device-ota-rsa-v1`。`otaProvisioned` 和 `otaReady` 仍返回布尔值，下载就绪以 `otaReady` 为准。平台取得与当前心跳版本一致的新鲜成功查询，且该 Profile 与 `otaReady=true` 同时满足时，使用 `https://fw.abox.ntiov.com:20443` 下发同一不可变镜像。缺少新 Profile 的已确认旧固件使用 `https://ota.zxwl.ntiov.com:20443`。查询过期或版本变化时先补查，已声明新 Profile 的设备等就绪后再下发。

## 入网、在线和授时

首次入网使用已认证 HTTPS，设备声明固定硬件合同；平台按注册信息核对身份，发放每设备 MQTT 凭据和 TLS 目标。TLS 的 CA 或 PSK、对应证书或密钥注入、模组支持、时间和服务端监听器必须与设备实际能力一致。设备不得将明文候选作为成功入网或连接降级路径。产品运行层统一使用 `ABoxMqttRuntimeOptions_V4Ec800`；启动配置、试连和恢复均拒绝明文。已保存的非 TLS 参数不构成有效入网凭据，进入 HTTPS 重新入网流程。仅在完成连接、订阅、独立心跳证明、持久化与读回之后确认首次入网。入网进行中的唯一 AT owner 和公共恢复由 `ABoxAppService`、`ABoxEnrollmentService` 与既有 MQTT runtime 管理。

在线状态以匹配已登记产品的 Manifest 和新的非保留心跳为准；日志、响应、Broker PUBACK 和保留报文不能代替在线心跳。网络变化后沿用公共重连与 Manifest/Heartbeat/State 顺序。授时使用 [内部授时 V2](../protocols/A-BOX内部授时协议-V2.0.md)：TLS 认证成功后，设备以当前连接序号匹配请求和响应；服务器按注册产品及激活设备身份归属处理，授时服务和设备时钟质量分别核验。TLS 连接成功不等于授时成功。

新的首次入网默认使用 `https://enroll.abox.ntiov.com:20443` 和已有入网根。支持新 MQTT 端点的固件在申请中声明 `mqttCaProfile="broker-rsa-v1"` 和 `mqttDeviceCaHost="mqtt.abox.ntiov.com"`。
已批准的响应须绑定原 `requestId`，并在 `mqtt` 对象返回相同的 CA Profile、`authMode="ca"`、`mqtt.abox.ntiov.com`、端口 `19688` 和本产品的 TLS profile。
只声明同一 CA Profile 的旧固件继续领取该固件支持的 `mqtt-device.zxwl.ntiov.com`。设备在独立 MQTT 上下文核对专用根文件。

## MQTT 受控配置

平台通过内部 V2 `internal_config` 的 `set_mqtt` 提交 `vid`、`host`、`port`、`username`、`password`、`tlsEnabled=true` 和整数 `tlsProfileId`。普通 MQTT 参数切换保持 VID；独立的 VID 变更入口先预留新身份并调整逐设备 ACL，再复用同一候选事务，固件通过 `maintenanceProtocols.vidChangeTransaction=1` 声明该能力。TLS CA/PSK 模式和设备已有独立 PSK 凭据保持不变，PSK 轮换使用独立事务。只接受目标 TLS，活动连接也必须为 TLS。产品解析应复用 `ABoxCloudInternalV2_MqttTlsCandidate`，并使用已有 trial、executor 与 ConfigStore；设备在业务忙、OTA 或其它冲突状态时拒绝。

显式迁移专用根时，`get_info` 的 `data.result.mqttCaProfile="broker-rsa-v1"` 声明固件能力。
平台可在查询参数中带 `view="mqtt"` 读取 MQTT 配置和能力。随后在 `set_mqtt` 参数中携带
相同的 `mqttCaProfile`、专用域名和端口、`tlsEnabled=true` 及产品的整数 `tlsProfileId`。
专用 CA 配置事务默认使用设备在 `data.result.mqttDeviceCaHost` 声明的域名。新版声明 `mqtt.abox.ntiov.com`，声明 `abox-mqtt.zxwl.ntiov.com` 的旧版仍使用该地址。送餐车在专用 CA 接入下变更 VID 时也按本次查询的声明选址。新版固件兼容已保存的两个旧设备域名，可从旧地址启动并在试连失败后恢复。实际持久地址以独立查询的 `mqttHost` 为准。
`vid`、`username`、`password` 可以一起省略，或全部提供当前设备正在使用的值。候选使用相同
MQTT 身份并切为 CA 认证。试连与回退遵循本节原有事务。迁移完成需在新连接上收到关联新心跳，
并通过独立查询读回已保存的主机、端口、TLS 及认证模式。

`get_info` 至少返回 `vid`、`fwVersion`、`otaBusy`、`mqttHost`、`mqttPort`、`mqttTls`、`mqttTlsActive`、`mqttTlsProfileId`、`mqttAuthMode`（`ca` 或 `psk`）、`trustedTime`，及 `maintenanceProtocols.mqttConfigTransaction=1`。`mqttTls` 描述已保存配置；`mqttTlsActive` 描述当前已认证的活动连接，`trustedTime` 表示可信授时，三者不可相互代替。不能返回 MQTT 密码或 PSK 密钥。

设备收到配置后返回 `202 MQTT_CANDIDATE_TESTING`；接受响应确认后才进行候选试连。设备只有在完成订阅、关联心跳证明和配置持久化回读后返回 `200 MQTT_CONFIG_SAVED`；失败恢复旧 TLS 配置后返回 `500 MQTT_CANDIDATE_RESTORED`。平台使用关联 requestId、新心跳、独立配置和认证模式回读确认结果；响应丢失时仅只读核对，不能重发写入。切换成功不代表授时成功。

## 注册与验证

产品在服务端产品和硬件合同中登记，硬件合同使用 TLS 策略及真实 profile；产品通过统一生命周期入口、公共组件和业务回调接入。产品固件需实际提供上述字段和结果，不能仅靠注册表宣称支持。共同验证覆盖入网、TLS 负向验证、心跳归属、重连、可信授时、配置成功及失败恢复、重启恢复与失联结果不明；产品额外验证业务安全与资源预算。主机测试不能代替蜂窝网络、模组、Broker、Flash 和现场运行的验证。

新产品接入只需在硬件合同登记固定 `product`、`transport=tls`、真实 `tls_profile_id` 及是否支持 PSK 入网，在产品配置登记 `protocol=abox_v4`、`business_profile`、`business_profile_major`、公共 V4 `topics` 和既有 Broker/OTA 字段。平台由该注册选择通用适配器、Topic、心跳归属、授时和维护入口；业务命令继续由产品 Profile 定义。固件接入公共生命周期、TLS runtime、授时客户端及维护事务，提供产品身份、配置持久化与业务忙回调，不能为新产品复制公共协议解析或新增在线/授时产品白名单。
