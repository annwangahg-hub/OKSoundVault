# 当前进度

2027-01-01 北京时间归档。此页是快照，使用前请核查远端。

- 正式版为 [v1.0.37](https://github.com/annwangahg-hub/OKSoundVault/releases/tag/v1.0.37)，Windows x64。
- v1.0.38 仍为候选。f105547 的打包与工作区测试通过，桌面测试失败，未发布。6ac7ef2 已调整部分测试条件，[复测](https://github.com/annwangahg-hub/OKSoundVault/actions/runs/52994226988) 于北京时间 02:15 结束。Windows 打包和工作区测试通过，桌面主测试仍有 27 项失败，发布步骤跳过。
- 已针对 27 项失败提交候选修复。音频库本地测试 224 项通过，3 项忽略。完整桌面测试在 Linux 编译时达到内存上限，待 [Windows 工作流](https://github.com/annwangahg-hub/OKSoundVault/actions/workflows/oksoundvault-1.0.38.yml) 逐项核对，详见 [问题清单](BUGS.md)。全量测试和正式版下载验证通过后再处理 [缓存 PR #1](https://github.com/annwangahg-hub/OKSoundVault/pull/1)。发布前保持该 PR 独立。
- 待实机验证有声卡播放、波形拖出及 REAPER 导入。新结论请附提交和运行链接。
