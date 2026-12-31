# 从新环境接续开发

1. 运行 `git clone https://github.com/annwangahg-hub/OKSoundVault.git`，进入目录后执行 `git status` 与 `git log -10 --oneline`。离线时用 `git clone OKSoundVault.bundle OKSoundVault`，核对远端地址后再同步。
2. 读 [项目规则](AGENTS.md)、[进度](PROGRESS.md) 和 [开发日志](DEVLOG.md)。旧文档见 [历史交接](doc/handoff/)，其中的版本只代表记录当时。
3. 对照 [正式版](https://github.com/annwangahg-hub/OKSoundVault/releases)、[运行记录](https://github.com/annwangahg-hub/OKSoundVault/actions) 和 [待合并变更](https://github.com/annwangahg-hub/OKSoundVault/pulls)。确认运行对应的代码提交。已结束的任务查具体步骤，仍运行的任务不重开。
4. 按 [问题清单](BUGS.md)、[测试](TESTING.md) 和 [构建](BUILD.md) 验证。若有授权，另查私人交接里的验收意见和素材清单。缺少依据的决定应标为待确认。
5. 接手时先说明正式版、开发版、最后验证结果及下一个动作。历史决策见 [决策记录](DECISIONS.md)，后续安排见 [路线图](ROADMAP.md)。
