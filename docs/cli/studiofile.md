# Studiofile v1 草案

第二期提供声明式 YAML 定义。示例中的仓库是占位符。

```yaml
version: 1
name: assistant
model:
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

计划通过 llms create assistant -f Studiofile 注册，llms inspect assistant --studiofile 导出。复用已有权重，解析时拒绝任意脚本、命令替换、未知版本及路径越界。导出不含本机路径、密钥和对话。
