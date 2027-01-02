# 开发日志

按提交回溯。后续在顶部追加日期、需求、修改、验证、遗留问题及提交链接。

## 2027-01-02 · Windows 缓存验证完成（北京时间）

- [a7348ac](https://github.com/annwangahg-hub/OKSoundVault/commit/a7348ac457ab9343fee0eac6088d264343cdff24) 的 Windows [双轮测速](https://github.com/annwangahg-hub/OKSoundVault/actions/runs/53134195534)全部通过。桌面主测试两轮均为 797 通过、0 失败、268 忽略。三项冷轮均未命中并保存缓存，热轮全部命中。打包从 29 分 35 秒降至 17 分 32 秒，整轮从 117 分 42 秒增至 134 分 28 秒。单次对照未见整体提速。工作区测试从 39 分 28 秒增至 45 分 51 秒，桌面测试从 117 分 42 秒增至 134 分 27 秒。整轮按最早开始到最晚结束计算。后续分开跟踪编译与测试执行耗时。测速未覆盖 [V18 提交 c613421](https://github.com/annwangahg-hub/OKSoundVault/commit/c6134215687998272f969ad509cd67c4c8cf30cf)，仍需 Windows 验证。
- 另核对 1 月 1 日的独立分支。[草稿 PR #2](https://github.com/annwangahg-hub/OKSoundVault/pull/2) 尚未合并。[ffd6272 的 Windows 检查](https://github.com/annwangahg-hub/OKSoundVault/actions/runs/53100135725)中，工作区测试和打包通过，桌面主测试 793 通过、5 失败、268 忽略。需在该分支复核失败项和锁定后的 WAV 保存及生成库刷新。

## 2027-01-01 · OKWhoosh Impact V18（未发布）

- 在 [a7348ac](https://github.com/annwangahg-hub/OKSoundVault/commit/a7348ac457ab9343fee0eac6088d264343cdff24) 基础上，为快捷 Impact 和自动 Hybrid 接入同源降八度、持续窄峰抑制、五段爆发包络与反复弹响控制。根据原声频谱与高频衰减调整材质。见 [实现记录](https://github.com/annwangahg-hub/OKSoundVault/commits/main/app/audiolib-desktop/whoosh/impact_burst.hpp)。
- Linux C++17 离线回归通过。三种素材 × 三种模式 × 预览和导出，共 18 次，逐一核对音频、分轨和工程标记。与 V17 相比，独立 Clean 及 Hybrid 的风声逐样本一致。与 a7348ac 相比，三组 Hybrid 风声因混合增益变化提高 1.94 至 7.24 dB。
- 听感待确认。未执行 Windows 界面、锁定落盘或 REAPER 实机回放。未打包或发布。

## 2027-01-01 · AI 面板回归复测

[512f203 冷轮](https://github.com/annwangahg-hub/OKSoundVault/actions/runs/53116341676/job/164481396896)工作区与打包成功，桌面主测试 796 通过、1 失败、268 忽略，热轮跳过。按 Slint 界面核对并更新自动搜索、提示词与当前搜索的测试文案，保留点击及断言。测速运行标题添加提交 SHA，待新一轮 Windows 冷热对照验证。

## 2027-01-01 · 1.0.38 发布与首次缓存测速

- [a7cf9fd](https://github.com/annwangahg-hub/OKSoundVault/actions/runs/53088404148) 发布成功，桌面复测按本次安排跳过。下载的 Windows x64 ZIP 共 95,975,569 字节，完整性检查通过，SHA256 为 `2dc8ef8ff2c79c8ec888a47e12fcb7bd0a6117d9ffe8fb05b05229051155509c`，与校验文件和更新清单一致。
- [aa6848e 冷轮](https://github.com/annwangahg-hub/OKSoundVault/actions/runs/53096570660) 的 TestWorkspace 用时 41 分 12 秒、Package 用时 27 分 40 秒。TestDesktop 用时 135 分 26 秒，五项失败，Warm 跳过，无加速结论。
- 使用窗口边界校正菜单坐标，等待参考检索结束后试听，分别检查直接拖入和编辑器批量添加。为紧凑详情留出空间并验证缩放后可横移到推荐词。每轮对照使用同一工作流运行编号隔离缓存。
- Slint 编译、桌面主测试 Rust 类型检查和 actionlint 通过。待 Windows 全量复测，已发布文件不变。

## 2027-01-01 · 1.0.38 桌面回归修复

- 基线为 [6ac7ef2 的桌面测试](https://github.com/annwangahg-hub/OKSoundVault/actions/runs/52994226988/job/164084190604)。统一模拟服务器的健康检查和清单版本，独立回应音色状态探测，保留写入身份及顺序检查。
- 静音播放用例显式选择定时测试输出。波形测试回应合成音频的响度提示，音色检索结束后再编辑参考。调整列表滚动、键盘焦点、详情及侧栏布局，表格恢复增加分阶段超时与重新测量。
- Linux 音频库测试 224 项通过、0 项失败、3 项忽略。未启用测试输出的音频库检查、Slint 编译和桌面主测试的 Rust 类型检查通过。完整桌面测试编译遇到 16 GiB 内存上限，待 Windows 对照原 27 项及全量结果。未核实新版本发布。


## 1.0.38 候选阶段

- 2027-01-01 02:15（北京时间）[6ac7ef2 复测](https://github.com/annwangahg-hub/OKSoundVault/actions/runs/52994226988) 结束。Windows 打包、工作区通过。桌面主测试 770 项通过、27 项失败、268 项忽略，发布跳过。对照 f105547 的 31 项失败，远程声道路由及停止操作两项、经典播放控制、音量无障碍和文件夹扫描焦点共 5 项转为通过。26 项仍失败，另有 1 项表格测试由通过转为失败，见 [问题清单](BUGS.md)。

- [6ac7ef2](https://github.com/annwangahg-hub/OKSoundVault/commit/6ac7ef2) 调整远程试听测试的声道探测、音色库存探测请求、音量变化与焦点遍历。语法检查已完成，Windows 验证见 [进度](PROGRESS.md)。
- [f105547](https://github.com/annwangahg-hub/OKSoundVault/commit/f105547) 修正搜索输入、推子抓取和 Studio 控件边界。[桌面测试](https://github.com/annwangahg-hub/OKSoundVault/actions/runs/52974516914) 766 项通过、31 项失败、268 项忽略。
- 353c142 修复先扫描子目录再扫描父目录的计数和独立扫描构建。3f34f01 稳定 Windows 测试路径，区分列表和详情波形缓存。
- a8623c9 增加生成库、声部锁定、运动控制和发布前测试。dbc4dc1 修正试听起点与首搜预览。

## 旧版定位

[版本历史](CHANGELOG.md) 可定位 1.0.30 至 1.0.37。更早改动可用 `git log --reverse --oneline` 和 `git tag --sort=version:refname` 回查。
