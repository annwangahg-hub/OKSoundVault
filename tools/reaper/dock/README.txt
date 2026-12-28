OKSoundVault Dock 0.2.0


### 首次安装

1. 完整解压到准备长期使用的本地文件夹。退出旧版，保存工程并关闭 REAPER，打开本目录的 OKSoundVault.exe。
2. 选择「帮助 → 安装到 REAPER / 更新 Dock…」，核对客户端与插件目录，点「是」。若使用便携版，点「否」选择含 reaper.ini 的 REAPER 资源目录。请先运行过一次 REAPER。
3. 重启 Windows 64 位 REAPER。按 ? 打开主动作列表，搜索 OKSoundVault。双击 OKSoundVault: Toggle dock / restore standalone window，或在动作列表的快捷键区域点「添加」绑定一个空闲按键。没有预占默认快捷键。
4. 没有打开音效库时，动作会启动关联的客户端并等待窗口就绪，最长 30 秒。已有音效库窗口会直接复用。再次执行恢复独立窗口。建议先在空工程里试。首次停靠后可将标签拖到想要的位置。
5. 模态弹窗、程序无响应、不同权限或 DPI 感知模式都可能阻止停靠。先关闭弹窗，保持两个程序运行权限和 DPI 模式一致。更新或退出 REAPER 前先恢复独立窗口。

### 后续更新

客户端内置 Dock DLL。首次手动安装后，原位置的客户端在正常启动和手动检查软件更新时检查已关联的 Dock。新版本在原目录启动时，若内置 Dock 版本更高则自动尝试替换，备份旧文件为 OKSoundVault.previous.bak。插件被使用时会提示退出 REAPER 后重试。更高版本、无法识别的文件和已删除的插件不会被自动覆盖或重装。
更换程序目录后，在新目录打开 OKSoundVault 再执行一次「安装到 REAPER / 更新 Dock…」以重新绑定。多个版本共用音效库，请勿同时运行。关闭 REAPER 后可通过移除 UserPlugins 里的 reaper_oksoundvault64.dll 和 OKSoundVault.path 卸载。无需重建音效库。


