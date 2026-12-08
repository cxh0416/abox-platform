export const title = "EC800 UFS 双副本提交与恢复";
export function state(v) {
  if (v.pc === "load") return !v.marked && [v.disk[1], v.disk[2]].includes(-1)
    && [v.disk[1], v.disk[2]].includes(-2) ? "冷启读到首次残片" : "冷启扫描双文件";
  if (v.pc === "ready") return ["空表可用", "预留已持久化", "最终响应可重放"][v.buf];
  return {write1: "写第一份", verify1: "读回第一份", write2: "写第二份",
    verify2: "读回第二份", failed: "拒绝初始化"}[v.pc];
}
export function step(action) {
  return ({ LoadVirgin: "标记为初次使用且至少一份缺失", LoadGood: "选择最新有效副本",
    RejectMedia: "无有效副本且无法判定为首次中断", BeginPrepare: "预留一个请求", BeginFinal: "提交最终响应",
    Upload: "完整上传", VerifyFirst: "长度与 CRC 通过", VerifySecond: "读回并确认初始化标记",
    CutUpload: "写入中掉电", ColdReset: "冷启动", PollQuiet: "继续轮询" })[action] ?? action;
}
