# 待查问题

[旧运行](https://github.com/annwangahg-hub/OKSoundVault/actions/runs/52974516914) 的 31 项桌面失败中，5 项已通过，26 项仍失败。[6ac7ef2 复测](https://github.com/annwangahg-hub/OKSoundVault/actions/runs/52994226988) 于 2027-01-01 另有 1 项相对上一轮新出现的失败，共 27 项。优先复现 `controller::table_tests::table_controller_restores_full_library_sort_and_flushes_latest_layout`，检查排序恢复和布局写入时序，原因尚未确认。下表保留历史排查线索。

| 范围 | 现象与检查 |
|---|---|
| 远程试听 | 无默认输出设备、声道数差异。分开复核模拟路由与有声卡实机播放 |
| 远程库 | 目录写入前出现库存探测请求，另有同步超时。检查身份预检与写入顺序 |
| 波形 | 检查选段、拖出取消、延迟回调与音色检索 |
| 界面 | 核对库管理弹窗的 Tab 顺序、菜单、表头滚动与多尺度布局 |

每项关闭时记录复现条件、修复提交和通过的测试。旧版本也失败的用例仍需处理。
