# 测试与验收

在 [构建环境](BUILD.md) 的仓库根目录分别执行以下 PowerShell 命令。

```powershell
./tools/package-1.0.38.ps1 -TestWorkspace
./tools/package-1.0.38.ps1 -TestDesktop -CompileOnly
./tools/package-1.0.38.ps1 -TestDesktop
```

桌面编译和测试分开核对。记录通过、失败和忽略数量。检查主测试和子进程输出，避免重复计算。手动验收应包含换源、重播起音、波形拖出、取消拖出、真实音频设备和 REAPER 工程导入。

## 无声卡运行机

`TestWorkspace` 额外运行 `clocked_output_advances_pcm_and_preserves_pause_resume`。桌面端仅在两项静音播放回归中显式选择 `test:clocked-stereo`，使用定时回调消耗解码后的 PCM。设备丢失测试仍指定无效设备。实机声卡、驱动与延迟需要单独验收。

## 缓存测速

每次对照使用新的 benchmark 工作流运行编号作为缓存前缀，三项任务分别保存。失败后需要重新测冷轮时启动全新运行，避免复用失败轮已上传的缓存。普通 PR 保留原有缓存前缀。

同一提交、相同工具链、独立 Windows 运行机。分别核实 TestDesktop、TestWorkspace 和 Package 首轮未命中且保存、次轮命中。每轮从首项开始到末项结束，排除前置排队，避免累加并行耗时。记录冷耗时减热耗时、差值占冷耗时比例及冷耗时除以热耗时。未命中则说明原因，单次结果仅供参考。

## OKWhoosh 离线回归

在已配置 clang-cl 和 Windows SDK 的开发者 PowerShell 中可单独运行，无需打包。保留断言，退出码应为零。

```powershell
$exe = Join-Path $env:TEMP 'OKWhoosh-quick-test.exe'
$obj = Join-Path $env:TEMP 'OKWhoosh-quick-test.obj'
clang-cl /nologo /utf-8 /EHsc /std:c++17 /MT /D_CRT_SECURE_NO_WARNINGS app/audiolib-desktop/whoosh/quick_test.cpp "/Fo:$obj" "/Fe:$exe"
if ($LASTEXITCODE -ne 0) { throw 'Compile failed' }
& $exe
if ($LASTEXITCODE -ne 0) { throw 'Regression failed' }
```

合成信号覆盖降八度、低频充足时旁路、单侧静音、多采样率、重复渲染、风声保护、窄峰与弹响控制。实听时固定风声与落点，比较独立撞击和混合输出，并核对预览、导出与 REAPER 分轨。
