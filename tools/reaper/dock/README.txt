OKSoundVault Dock 0.1.0  |  Windows x64 测试版
完整解压后，任选一种方式安装。
1. REAPER 动作列表 → 新建动作 → 加载 ReaScript，选择 Install-OKSoundVault-Dock.lua 并运行一次。
2. 或通过 REAPER 选项 → 在资源管理器中显示 REAPER 资源路径，把 reaper_oksoundvault64.dll 复制到 UserPlugins 子目录。
保存工程并重启 REAPER。启动一个 OKSoundVault 主窗口，结束扫描并关闭对话框后再进行首次测试。两边请使用相同的权限和 DPI 感知模式。
按 ? 打开主动作列表，搜索 OKSoundVault，运行 OKSoundVault: Toggle dock / restore standalone window。可以自行绑定快捷键。
首次位置由 REAPER 决定，如果没在底部，请拖动标签到底部 Docker。小面板可拖右侧和底部滚动条，在顶部还原按钮处滚轮可上下滚动。
点击顶部恢复独立窗口，或再次运行动作。建议退出 REAPER、切换显示器、软件更新前先还原。
此版本借用现有客户端窗口，无需重新建库。跨进程窗口可能有焦点、拖放、缩放或响应联动问题，首次请用空白工程。若 DPI 不兼容会拒绝停靠。
卸载时先还原并退出 REAPER，移除 UserPlugins 中的 reaper_oksoundvault64.dll 即可。可从动作列表移除安装脚本。
本地模拟窗口已测，尚未在真实 REAPER 内验证。源码在 source 目录。
