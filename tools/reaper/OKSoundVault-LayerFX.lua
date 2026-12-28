-- Run in REAPER with a Layers.rpp project open. Operates only on selected tracks.
local r = reaper
local count = r.CountSelectedTracks(0)
if count == 0 then
  r.ShowMessageBox("请先选择一条或多条分层轨道。", "OKSoundVault", 0)
  return
end
local ok, spec = r.GetUserInputs("OKSoundVault · VST3 / FX Chain", 1,
  "VST3 名称或 .RfxChain 文件名,extrawidth=240",r.GetExtState("OKSoundVault","LastFX"))
if not ok then return end
spec = spec:match("^%s*(.-)%s*$")
if spec == "" then return end
local chain = spec:lower():match("%.rfxchain$")
if not chain and not spec:lower():match("^vst3:") then spec = "VST3: "..spec end
local failed = 0
r.Undo_BeginBlock2(0)
for i=0,count-1 do
  local track = r.GetSelectedTrack(0,i)
  local idx = r.TrackFX_AddByName(track,spec,false,-1)
  if idx < 0 then failed=failed+1
  elseif i==0 then r.TrackFX_Show(track,idx,1) end
end
r.Undo_EndBlock2(0,"OKSoundVault · 加载分层效果链",-1)
if failed>0 then
  r.ShowMessageBox("有 "..failed.." 条轨道未能加载，请核对已扫描的插件名称或 REAPER FXChains 内的文件名。","OKSoundVault",0)
end
if failed<count then r.SetExtState("OKSoundVault","LastFX",spec,true) end