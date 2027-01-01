# 开发日志

## 2027-01-01 · 生成库保存

锁定生成的 WAV 跟随当前音效库数据库保存。默认 library.db 旁使用 OKWhoosh 文件夹，其他数据库使用「数据库文件名.OKWhoosh」，下面分 Whoosh 和 Impact。生成库的「打开文件夹」可直达新位置。旧文件保留在 %LOCALAPPDATA%\\AudioLibEdits\\Whoosh\\Library，不会自动搬移或混入新库。

锁定 Whoosh 或 Impact 后，写入并回读核对 WAV 才点亮锁定按钮。预览缺失或损坏时从当前快照重新渲染，成功后清除生成库筛选。 独立 Rust 测试 9 项及模拟 UI 回调测试 1 项通过，待 Windows 验证。

按提交回溯。后续在顶部追加日期、需求、修改、验证、遗留问题及提交链接。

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
