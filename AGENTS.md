# ABox_Platform 规则

先读并遵守上级 [A-Box 公共规则](../AGENTS.md)。

## 文档边界

- `docs/protocols/` 的对外协议仅定义身份、Topic、字段、命令、响应码、QoS 和必要接口语义。禁止写入项目进度、发布版本、提交号、源码实现状态、内部控制算法、硬件映射或测试验收记录。
- 设备内部实现、运维接口和验证记录归入明确标识的内部实现、运维或验收文档，禁止混入对外交付。
- 新增、修订或整理协议文档时调用 `abox-protocol-doc`。

## 构建与验证

- 编译缓存统一放仓库根 `build/`。主机测试复用 `build/host/`，公共 Boot 复用 `build/boot/Debug/` 或 `build/boot/Release/`。禁止按任务、阶段或重试新建平级 `build-*`、`out/`。确需区分工具链时在 `build/` 用固定目录复用。
- 修改前核对目标产品和实际能力，按各产品采用的平台子模块提交及 Boot 评估兼容性。优先复用公共能力。
- 验证 `ABox_Platform` 时调用 `verify-abox-platform`。
