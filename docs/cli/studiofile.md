# Studiofile v1 草案

第二期提供声明式 YAML 定义。示例中的仓库是占位符。

```yaml
version: 1
name: assistant
model:
  selector:
    repository: owner/repository
    quant: Q4_K_M
engine:
  type: auto
parameters:
  context: 32768
  temperature: 0.6
system: |
  请简洁回答问题。
```

计划通过 modelisle create assistant -f Studiofile 注册，modelisle inspect assistant --studiofile 导出。复用已有权重，解析时拒绝任意脚本、命令替换、未知版本及路径越界。导出不含本机路径、密钥和对话。

仓库与量化类型只用于查找候选。匹配多个版本时返回冲突并列出差异，要求按唯一版本标识重选。禁止按大小或列表顺序猜测。解析成功后，锁文件逐项保存来源仓库、完整提交 revision、相对路径、组件角色、分片顺序、字节数和可校验的 SHA-256。跨仓库依赖单独固定版本。最终标识由规范化清单计算，任一依赖变化都会生成新标识。

离线导出携带锁文件及其引用的确切文件，禁止用可变分支、量化标签或本地绝对路径替代锁文件。离线导入逐项核验完整性，缺失、重复、路径越界或哈希不符时停止，不注册半成品，也不自动联网补齐。
