# OKSoundVault

Windows x64 音效素材管理器，基于 [AudioLib Explorer v1.7.10](https://github.com/Freedragonlancer/AudioLib-Explorer/tree/v1.7.10) 修改。独立发行版，与上游项目无隶属关系。保留原作者及第三方版权声明。

## 下载与使用

从 [Releases](https://github.com/annwangahg-hub/OKSoundVault/releases) 选择以 `-win-x64-portable.zip` 结尾的附件。新建文件夹并完整解压，运行 **OKSoundVault.exe**。Windows 构建未签名。首次迁移前退出旧版并备份数据库和设置。本版沿用 AudioLibExplorer 的用户数据目录，旧客户端不会自动迁移到本更新通道。

- 搜索结果翻页区旁的 FX 面板提供反放、随机试听、自动框选有效声音和下一瞬态、5 ms 淡化、响度匹配、测量与实时频谱。
- 导出 WAV 为原采样率、32 位浮点。普通拖出沿用上游逻辑。导出和 REAPER 联动文件保存在 `%LOCALAPPDATA%\AudioLibEdits`，工程仍引用时请保留。
- 可选 REAPER 联动。在 Actions 中加载并运行 OKSoundVault-Replace.lua，选中单个未锁定音频 Item，点击 FX 面板内的替换按钮。新 Take 按原时长拉伸。建议先在测试工程中使用。

## 更新

启动检查和「关于 → 检查软件更新」查询本仓库的 GitHub Releases。安装需要用户确认，下载完整便携包并核对 SHA-256。可在程序目录创建空文件 `disable-startup-check.txt` 关闭启动检查，仍能手动检查。更新需要可写目录。首次独立版为 v1.0.0，上游版本号不用于比较。

## 源码与许可

[完整对应源码](OKSoundVault-v1.0.0-source.zip) · [相对上游的改动](OKSoundVault.patch) · [构建说明](BUILD.txt) · [GPL-3.0-only](LICENSE)

完整源码基于上游提交 bccd317b8807af1466bb3b2df02fa4080c2e5d7e，已包含补丁。修改内容包括桌面品牌、主题、监听增益、FX、REAPER 脚本和独立更新通道。源代码包内上游文档描述原项目，定制版使用本页说明。
