# Windows x64 构建与恢复

使用干净工作树、PowerShell 7、Rust stable MSVC、Visual Studio 2022 C++ 工具、Windows SDK 和 LLVM。保留 Cargo.lock、.cargo/config.toml、仓库内的源文件归档及脚本要求的依赖。首次构建需要联网。

- 复现正式版时检出 v1.0.37，在根目录执行 `./tools/package-1.0.37.ps1`。
- 1.0.38 候选先按 [测试说明](TESTING.md) 验证，再执行 `./tools/package-1.0.38.ps1`，查看 dist/1.0.38/。具体步骤见 [发布工作流](.github/workflows/oksoundvault-1.0.38.yml)。
- 发布验收需确认正式标签、非草稿且非预发布、便携包、同名 .sha256 文件及 OKSoundVault-updates.json。下载后用 `Get-FileHash -Algorithm SHA256` 比对清单并在新目录解压验证版本，保留旧版以便回退。
