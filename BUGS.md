# 待查问题

[草稿 PR #2](https://github.com/annwangahg-hub/OKSoundVault/pull/2) 尚未合并。[ffd6272 的 Windows 检查](https://github.com/annwangahg-hub/OKSoundVault/actions/runs/53100135725)中，工作区测试和打包通过，桌面主测试 793 通过、5 失败、268 忽略。需在该分支复核失败项和锁定后的 WAV 保存及生成库刷新。

## 2027-01-02 · 主线桌面回归已通过（北京时间）

[a7348ac](https://github.com/annwangahg-hub/OKSoundVault/commit/a7348ac457ab9343fee0eac6088d264343cdff24) 对齐 AI 面板的自动搜索、提示词与当前搜索文案后，[双轮测速](https://github.com/annwangahg-hub/OKSoundVault/actions/runs/53134195534)中的两次 Windows 桌面主测试均为 797 通过、0 失败、268 忽略。原 31 项失败全部转为通过。以下为修复过程。

2027-01-01 [512f203 冷轮](https://github.com/annwangahg-hub/OKSoundVault/actions/runs/53116341676/job/164481396896)中，最初 31 项已有 30 项通过。仅 ai_panel_actions_and_provider_view_are_renderable 仍因找不到旧版自动搜索复选框文案失败。已对齐测试文案，待 Windows 复测。

2027-01-01 [缓存冷轮桌面测试](https://github.com/annwangahg-hub/OKSoundVault/actions/runs/53096570660/job/164419794400) 中，最初 31 个失败用例已有 26 个通过。表格第 10 阶段超时未再出现。剩余五项为列宽重置、参考试听、隐藏页拖入参考、紧凑详情裁剪和高缩放 AI 推荐词可达性。本次修改待复测。

## 早期记录

2027-01-01 候选修复待复测。已复现 1 kHz 合成样本等待响度确认，确认后得到预期的第 200 至 600 帧选段和无效设备错误。复测时重点核对远程模拟服务、无设备播放、表格第 10 阶段、窄窗口和缩放布局。以下数字仍是上一轮基线。

[旧运行](https://github.com/annwangahg-hub/OKSoundVault/actions/runs/52974516914) 的 31 项桌面失败中，5 项已通过，26 项仍失败。[6ac7ef2 复测](https://github.com/annwangahg-hub/OKSoundVault/actions/runs/52994226988) 于 2027-01-01 另有 1 项相对上一轮新出现的失败，共 27 项。优先复现 `controller::table_tests::table_controller_restores_full_library_sort_and_flushes_latest_layout`，检查排序恢复和布局写入时序，原因尚未确认。下表保留历史排查线索。

| 范围 | 现象与检查 |
|---|---|
| 远程试听 | 无默认输出设备、声道数差异。分开复核模拟路由与有声卡实机播放 |
| 远程库 | 目录写入前出现库存探测请求，另有同步超时。检查身份预检与写入顺序 |
| 波形 | 检查选段、拖出取消、延迟回调与音色检索 |
| 界面 | 核对库管理弹窗的 Tab 顺序、菜单、表头滚动与多尺度布局 |

每项关闭时记录复现条件、修复提交和通过的测试。旧版本也失败的用例仍需处理。
