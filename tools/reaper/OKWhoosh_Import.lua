-- @description OK Whoosh | Import rendered passes at edit cursor
-- @version 2.0.0
local r=reaper
local ok,file=r.GetUserFileNameForRead("","Select an OK Whoosh export: 01_Mix.wav = all variants, 02+ = that variant","wav")
if not ok then return end
local dir,num=file:match("^(.*[/\\])(%d%d)_Mix%.wav$")
if not dir then r.MB("Choose 01_Mix.wav, 02_Mix.wav etc. in a Whoosh export folder.","OK Whoosh",0) return end
local a=tonumber(num)
local slots={"Air","Body","Texture","Magic","Start","Lift","Pass","End"}
local tracks={}
local start=r.GetCursorPosition()
local count=0
local function insert()
 for k=a,a==1 and 20 or a do
  local prefix=dir..string.format("%02d_",k)
  if not r.file_exists(prefix.."Mix.wav") then break end
  local length=0
  for j,name in ipairs(slots) do
   local path=prefix..name..".wav"
   if r.file_exists(path) then
    local src=r.PCM_Source_CreateFromFile(path)
    if src then
     if not tracks[j] then
      local n=r.CountTracks(0)
      r.InsertTrackAtIndex(n,false)
      tracks[j]=r.GetTrack(0,n)
      r.GetSetMediaTrackInfo_String(tracks[j],"P_NAME","Whoosh | "..name,true)
     end
     local item=r.AddMediaItemToTrack(tracks[j])
     local tk=r.AddTakeToMediaItem(item)
     r.SetMediaItemTake_Source(tk,src)
     local d=r.GetMediaSourceLength(src)
     r.SetMediaItemInfo_Value(item,"D_POSITION",start)
     r.SetMediaItemInfo_Value(item,"D_LENGTH",d)
     r.SetMediaItemInfo_Value(item,"D_FADEINLEN",0)
     r.SetMediaItemInfo_Value(item,"D_FADEOUTLEN",0)
     r.SetMediaItemInfo_Value(item,"B_LOOPSRC",0)
     r.GetSetMediaItemTakeInfo_String(tk,"P_NAME",string.format("%02d %s",k,name),true)
     length=math.max(length,d) count=count+1
    end
   end
  end
  start=start+length+.25
 end
end
r.Undo_BeginBlock()
r.PreventUIRefresh(1)
local success,err=xpcall(insert,debug.traceback)
r.PreventUIRefresh(-1)
r.TrackList_AdjustWindows(false)
r.UpdateArrange()
r.Undo_EndBlock("OK Whoosh | Import stems",-1)
if not success or count==0 then r.MB(err or "No stem files found.","OK Whoosh",0) end
