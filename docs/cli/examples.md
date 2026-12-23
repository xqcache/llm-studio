# 目标工作流

以下示例用于验收设计，可执行范围见 [命令参考](commands.md)。

```sh
llms doctor --json
llms list
llms search "example"
llms versions owner/repository
llms pull owner/repository --direct --dry-run
llms serve assistant -d
llms ps
git diff | llms run assistant "总结变更"
llms stop assistant
```

生产脚本应指定唯一模型，检查退出码。离线机器使用已导入的本机文件，避免把私密输入发往外部模型。
