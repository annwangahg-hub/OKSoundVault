-- OKSoundVault | Replace selected item with a new take (Windows)
local r = reaper
local dir = os.getenv("LOCALAPPDATA") .. "\\AudioLibEdits\\"
r.RecursiveCreateDirectory(dir,0)
local function write(name,value)
  local f=io.open(dir..name,"wb")
  if f then f:write(value) f:close() end
end
local function target()
  if r.CountSelectedMediaItems(0)~=1 then return end
  local item=r.GetSelectedMediaItem(0,0)
  if r.GetMediaItemInfo_Value(item,"C_LOCK")~=0 then return end
  local old=r.GetActiveTake(item)
  if not old or r.TakeIsMIDI(old) then return end
  return item,old
end
local function replace(id)
  local item,old=target()
  if not item then return "请选择一个未锁定的音频 Item" end
  local src=r.PCM_Source_CreateFromFile(dir.."ALE-"..id..".wav")
  if not src then return "REAPER 无法打开 WAV" end
  local seconds,qn=r.GetMediaSourceLength(src)
  local len=r.GetMediaItemInfo_Value(item,"D_LENGTH")
  if qn or seconds<=0 or len<=0 then r.PCM_Source_Destroy(src) return "音频长度无效" end
  r.Undo_BeginBlock2(0)
  local take=r.AddTakeToMediaItem(item)
  local ok=take and r.SetMediaItemTake_Source(take,src)
  if ok then
    r.SetMediaItemTakeInfo_Value(take,"D_STARTOFFS",0)
    r.SetMediaItemTakeInfo_Value(take,"B_PPITCH",1)
    r.SetMediaItemTakeInfo_Value(take,"D_PLAYRATE",seconds/len)
    r.GetSetMediaItemTakeInfo_String(take,"P_NAME","OKSoundVault "..id,true)
    r.SetActiveTake(take)
  else
    r.PCM_Source_Destroy(src)
    r.SetActiveTake(old)
  end
  r.UpdateItemInProject(item)
  r.Undo_EndBlock2(0,"OKSoundVault • Replace as take",-1)
  r.UpdateArrange()
  return ok and "已添加新 Take 并适配原时长，可撤销" or "替换失败，请撤销并检查工程"
end
local last=-10
os.remove(dir.."request")
r.atexit(function() os.remove(dir.."online") end)
local function tick()
  local t=r.time_precise()
  if t-last>1 then write("online","1") last=t end
  local f=io.open(dir.."request","rb")
  if f then
    local id=f:read(32) f:close()
    if os.remove(dir.."request") and id and id:match("^%d+$") and #id==13 then
      if math.abs(os.time()-tonumber(id)/1000)<5 then
        local ok,msg=pcall(replace,id)
        write(id..".ack",ok and msg or "REAPER 操作失败，请检查工程")
      end
    end
  end
  r.defer(tick)
end
tick()
