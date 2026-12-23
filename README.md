# OKSoundVault

Windows x64 音效素材管理器，基于 [AudioLib Explorer v1.7.10](https://github.com/Freedragonlancer/AudioLib-Explorer/tree/v1.7.10) 修改。独立发行版，与上游项目无隶属关系。保留原作者及第三方版权声明。

## 下载与使用

从 [Releases](https://github.com/annwangahg-hub/OKSoundVault/releases) 选择以 `-win-x64-portable.zip` 结尾的附件。新建文件夹并完整解压，运行 **OKSoundVault.exe**。Windows 构建未签名。首次迁移前退出旧版并备份数据库和设置。本版沿用 AudioLibExplorer 的用户数据目录，旧客户端不会自动迁移到本更新通道。

- 搜索结果翻页区旁的 FX 面板提供反放、随机试听、自动框选有效声音和下一瞬态、5 ms 淡化、响度匹配、测量与实时频谱。
- 导出 WAV 为原采样率、32 位浮点。普通拖出沿用上游逻辑。导出和 REAPER 联动文件保存在 `%LOCALAPPDATA%\AudioLibEdits`，工程仍引用时请保留。
- 可选 REAPER 联动。在 Actions 中加载并运行 OKSoundVault-Replace.lua，选中单个未锁定音频 Item，点击 FX 面板内的替换按钮。新 Take 按原时长拉伸。建议先在测试工程中使用。

## 更新

启动检查和「关于 → 检查软件更新」查询本仓库的 GitHub Releases。安装需要用户确认，下载完整便携包并核对 SHA-256。可在程序目录创建空文件 `disable-startup-check.txt` 关闭启动检查，仍能手动检查。更新需要可写目录。首次独立版为 v1.0.0，上游版本号不用于比较。

## v1.0.1 更新设置

帮助 → 软件更新设置 · 可切换启动检查、弹窗、预下载和程序备份。开关保存在可写程序目录内，移到另一个文件夹时需重新设置。默认启动检查、弹窗和备份开启，预下载关闭。开启预下载后，发现新版会下载并校验完整压缩包，退出客户端时释放未确认安装的临时包。重启安装必须手动确认。使用上一版 v1.0.0 更新到此版本前请自行备份旧程序和数据库。

- 查看更新日志会打开 GitHub Releases。
- 查找上一版本会联网查找低于当前版本的稳定版，核对版本后点回退并重启。只回退程序，不回退数据库。回退至 1.0.0 后设置页也会恢复旧版。
- 备份位于程序所在目录下的 OKSoundVault-backup-* 子目录。备份包含主程序及随附程序资源，不包含数据库、素材或用户设置。自动预下载时也可能生成备份，请留意磁盘空间。已预下载时如需重新检查其他版本，请先退出重开。
- Windows 未签名。测试覆盖版本识别、包布局与解压，真实声卡、跨版本重启与回退仍需桌面环境验证。请先用资料库副本测试。

## 源码与许可

[完整对应源码](OKSoundVault-v1.0.1-source.zip) · [相对上游的改动](OKSoundVault-v1.0.1.patch) · [构建说明](BUILD.txt) · [GPL-3.0-only](LICENSE)

完整源码基于上游提交 bccd317b8807af1466bb3b2df02fa4080c2e5d7e，已包含补丁。修改内容包括桌面品牌、主题、监听增益、FX、REAPER 脚本和独立更新通道。源代码包内上游文档描述原项目，定制版使用本页说明。

