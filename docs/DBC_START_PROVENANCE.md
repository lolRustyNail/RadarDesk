# 录制开始时的 DBC 溯源（仅元数据）

回放历史 CAN 原始帧时，当前项目 DBC 的文件名即使完全相同，定义仍可能不同，物理值可能改变。CanDesk 在新原始记录的既有 schema 2 `config` 中补充可选 `dbcProvenanceAtStart`：

```json
{
  "dbcProvenanceAtStart": {
    "algorithm": "rd-dbc-parser-input-utf8-sha256-v1",
    "channels": {
      "CAN0": {"state": "mapped", "sha256": "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"},
      "CAN1": {"state": "unmapped"}
    }
  }
}
```

上面的哈希仅为格式示例，非真实 DBC。实际值等于当前已成功加载 `DbcDatabase` 的**解析器输入 UTF-8 字节** SHA-256，与现有 TX 草稿定义指纹一致；导入时先按 UTF-8、GB18030（兼容 GBK）或带 BOM 的 UTF-16 解码，去掉编码标记后统一按 UTF-8 计算指纹。它不是原始文件字节哈希、文件名、语义等价、电子签名或正确解码的证明。录制文件不会保存 DBC 路径、名称、内容或私有副本；已有 `dbcChannels` 元数据与原始事件 schema/校验不变。不读取任何额外文件。

- 指纹不可用则明确 `unknown`。新版已知没有 DBC 为 `unmapped`。旧会话没有有效指纹、算法未知、字段类型/长度/内容不合法或有歧义则显示“未知/无法比较”，不会猜测旧定义，也不会阻止一个本来有效的原始记录严格回放。两个通道独立处理。
- 正常回放的 DBC 信号字典、选定精确 CAN 原始事件的 Inspector 和回放工具栏提示提供开始时与当前映射的匹配、不匹配、两者未映射及未知状态。字典/工具栏提示可读完整哈希。只展示差异；仍由用户明确加载当前 DBC，始终以当前映射解码；不能自动加载历史路径/定义。回放保持 TX 锁定。
- 记录元数据只在开始时取一次快照。若录制进行中有合法 DBC 更换，**旧快照不会被改写，更不会宣称全程使用同一版本**。恢复前缀的源完整性仍未知（原始 metadata 亦非签名）；派生故障片段没有有效开始指纹则保持未知。退出回放即移除比较标签，不改变项目 DBC。
- 回归入口：`CanDesk --dbc-provenance-audit --window-size 1366x768 --theme light`；125% 暗色：`QT_SCALE_FACTOR=1.25 CanDesk --dbc-provenance-audit --window-size 1366x768 --theme dark --font-size 11`。两者均只使用临时、完全合成的 DBC 与 RX 文件。CMake 登记独立 native CTest 两项，另外仍保留原来 `dbc_browser_tests`。可明确指定 `--screenshot-dir <dir>` 获得真实 Qt 差异截图。软件测试不代表真实硬件验证。

## 本次云端恢复后的实际验证

从公开 `c412e65` 重新实现并构建，Linux Qt 6.8.2/GCC14.2 Release，SerialPort ON、ZLG OFF。实际 `--dbc-provenance-audit` 浅色1366×768、暗色125%/11pt 含截图各 **38/38 PASS**（退出0）；单独定向串行 CTest **6/6 PASS，35.31s**：TX Inspector、两种 DBC provenance 原生测试、原 DBC browser、普通 workspace GUI 及 acceptance smoke。完整应用在本地编译成功，未做本轮全量 CTest 或 Windows 运行。

[实际125%暗色截图](images/dbc-start-provenance-mismatch.png)：同名临时 DBC 明确不匹配，选中原始 `0x321` RX 的当前解释为 50%；显式重新加载相同解析器输入后变为25%与匹配。合成捕获3条 RX 逐条校验、0/0/0入口/显示/录制丢失、0 TX，旧/错误元数据继续严格回放，原始捕获的完整文件 SHA-256 在打开、定位、退出期间均经断言未改。没有真实设备或外部 DBC 路径读取。本轮代码为丢失云端工作区后的独立重建，不沿用先前测试数字或图像。

## 0.10.0 最终融合重新实测

完整新版本在普通/125%两项 CTest 各40/40，通过包括实际普通设备工作区中记录失效后的旧指纹撤回、未知算法含真实可读合成路径仍只读回放、无自动加载或TX授权。实际带图专项各41/41，旧/新版本同名样例 DBC 不匹配，当前解码50%；显式加载相同解析器输入恢复匹配与25%。[最终0.10.0独立原生诊断截图](images/dbc-start-provenance-v0100.png) 使用明确隔离的合成样例窗口，并不代表真实设备连接或默认空工程；正常设备工作区的未映射/未知独立实际验证。联合25,005事件来源与起始指纹回归27/27，[完整软件核验](../TESTING.md)。
