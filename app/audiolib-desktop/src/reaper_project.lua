-- The launcher prepends the UTF-8 target path and removes the one-shot file.
local function key(path)
  return (path or ""):gsub("\\", "/"):lower()
end

local function warn(message)
  reaper.ShowMessageBox(message .. "\n" .. target, "OKSoundVault", 0)
end

local function open_project()
  if not reaper.file_exists(target) then
    return warn("找不到导出的工程，请重新生成。")
  end

  local existing = {}
  local i = 0
  while true do
    local project, name = reaper.EnumProjects(i, "")
    if not project then break end
    if key(name) == key(target) then
      reaper.SelectProjectInstance(project)
      return
    end
    existing[project] = true
    i = i + 1
  end

  reaper.Main_OnCommand(40859, 0) -- New project tab
  local current, name = reaper.EnumProjects(-1, "")
  if not current or existing[current] or (name or "") ~= "" or reaper.IsProjectDirty(current) ~= 0 then
    return warn("未能创建空白标签页，已保留当前工程。请手动打开导出的工程。")
  end
  reaper.Main_openProject(target)
  local _, loaded = reaper.EnumProjects(-1, "")
  if key(loaded) ~= key(target) then
    warn("工程未打开，请手动打开导出的工程。")
  end
end

reaper.defer(open_project)
