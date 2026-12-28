-- @description Install OKSoundVault Dock 0.1.0 for Windows x64
local r = reaper
local function info(s) r.MB(s, "OKSoundVault Dock", 0) end
if r.GetOS() ~= "Win64" then return info("仅适用于 Windows 64 位 REAPER。") end
local dir = debug.getinfo(1, "S").source:match("^@(.+[\\/])")
local name = "reaper_oksoundvault64.dll"
local path = r.GetResourcePath() .. "\\UserPlugins"
local dest = path .. "\\" .. name
if r.file_exists(dest) then return info("插件已存在，未覆盖。请重启 REAPER 后在动作列表搜索 OKSoundVault。") end
local f = dir and io.open(dir .. name, "rb")
if not f then return info("请完整解压 ZIP，将安装脚本与 DLL 放在同一个文件夹。") end
local data = f:read("*a")
f:close()
if not data or #data ~= 9216 or data:sub(1,2) ~= "MZ" then return info("DLL 文件不完整。") end
if r.MB("将插件复制到以下位置，重启 REAPER 后生效。继续吗？\n" .. dest, "OKSoundVault Dock", 4) ~= 6 then return end
r.RecursiveCreateDirectory(path, 0)
local tmp=dest..".tmp"
if r.file_exists(tmp) then return info("临时文件已存在，请手动安装。") end
local out = io.open(tmp,"wb")
if not out then return info("无法写入 UserPlugins，请手动安装。") end
local ok = out:write(data)
local closed = out:close()
if not ok or not closed or not os.rename(tmp,dest) then
 os.remove(tmp)
 return info("复制失败，请手动安装。")
end
info("已复制。保存工程后自行重启 REAPER，打开 OKSoundVault，再在动作列表搜索 OKSoundVault，执行 Toggle dock。")
