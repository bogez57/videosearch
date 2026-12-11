-- Video Search's picks into the project open in DaVinci Resolve (Studio),
-- run by the app with Resolve's own fuscript.exe. VIDEOSEARCH_JOB is a file
-- of the picks to add, a line each: start and end in thousandths of a
-- second (both 0: the whole video), the video's path and what was searched,
-- with tabs between.
--
-- Each search has a bin of its own under "Video Search" in the Media Pool,
-- with the videos its picks are from, as links to the files. The picks go
-- on the end of the timeline that is open, or of a new one, "Video Search".
-- What is printed is read by the app: "VIDEOSEARCH SENT n" for each line of
-- the job that went in, "VIDEOSEARCH ERROR ..." when nothing could, and
-- for the log what Resolve knows of each video and where each clip landed.

local function fail(why)
   print("VIDEOSEARCH ERROR " .. why)
end

local job_path = os.getenv("VIDEOSEARCH_JOB")
local resolve = bmd.scriptapp("Resolve")
if resolve == nil then
   return fail("Resolve did not answer. In Resolve: Preferences, System, General, External scripting using: Local.")
end
local project = resolve:GetProjectManager():GetCurrentProject()
if project == nil then
   return fail("No project is open in Resolve.")
end
local pool = project:GetMediaPool()

local picks = {}
local job = job_path and io.open(job_path, "r")
if job == nil then
   return fail("The list of picks could not be read: " .. tostring(job_path))
end
for line in job:lines() do
   local start_ms, end_ms, path, query = line:match("^(%d+)\t(%d+)\t([^\t]*)\t([^\r]*)")
   if start_ms then
      picks[#picks + 1] = {start_ms = tonumber(start_ms), end_ms = tonumber(end_ms), path = path, query = query}
   end
end
job:close()

-- The objects in a list Resolve gives back, in order: the table has other
-- things in it too (a count), which are left out.
local function objects(list)
   local result = {}
   local keys = {}
   for key, value in pairs(list or {}) do
      if (type(value) == "userdata" or type(value) == "table") and type(key) == "number" then
         keys[#keys + 1] = key
      end
   end
   table.sort(keys)
   for _, key in ipairs(keys) do
      result[#result + 1] = list[key]
   end
   return result
end

local function sub_folder(parent, name)
   for _, folder in ipairs(objects(parent:GetSubFolderList())) do
      if folder:GetName() == name then
         return folder
      end
   end
   return pool:AddSubFolder(parent, name)
end

local function same_path(a, b)
   return a ~= nil and b ~= nil and a:gsub("/", "\\"):lower() == b:gsub("/", "\\"):lower()
end

local top = sub_folder(pool:GetRootFolder(), "Video Search")
if top == nil then
   return fail("The Video Search bin could not be made.")
end

local timeline = project:GetCurrentTimeline()
if timeline == nil then
   pool:SetCurrentFolder(top)
   timeline = pool:CreateEmptyTimeline("Video Search")
   if timeline == nil then
      return fail("No timeline is open, and one could not be made.")
   end
   project:SetCurrentTimeline(timeline)
end

-- AppendToTimeline's start and end are the video's own frames, the end
-- the frame after the last. What Resolve says of where a clip landed
-- (GetSourceStartFrame) is in the timeline's frames.
local timeline_fps = tonumber(timeline:GetSetting("timelineFrameRate")) or tonumber(project:GetSetting("timelineFrameRate")) or 24

local infos = {}
local lines = {} -- which of the job's lines each of infos is
for n, pick in ipairs(picks) do
   local bin = sub_folder(top, (pick.query ~= "") and pick.query or "(no search)")
   local clip = nil
   for _, item in ipairs(objects(bin and bin:GetClipList())) do
      if same_path(item:GetClipProperty("File Path"), pick.path) then
         clip = item
         break
      end
   end
   if clip == nil and bin ~= nil then
      pool:SetCurrentFolder(bin)
      for _, item in ipairs(objects(pool:ImportMedia({pick.path}))) do
         clip = item
         break
      end
   end
   if clip == nil then
      print("VIDEOSEARCH MISSING " .. pick.path)
   else
      local fps = tonumber(clip:GetClipProperty("FPS")) or timeline_fps
      local first = math.floor(pick.start_ms / 1000 * fps + 0.5)
      local last = math.floor(pick.end_ms / 1000 * fps + 0.5)
      if pick.end_ms <= pick.start_ms then
         first = 0
         last = tonumber(clip:GetClipProperty("Frames")) or 1
      end
      last = math.max(last, first + 1)
      infos[#infos + 1] = {mediaPoolItem = clip, startFrame = first, endFrame = last}
      -- What Resolve knows of the video, for the log: to see where its frames are counted from.
      print(string.format("VIDEOSEARCH CLIP %d asked %d to %d ms, frames %d to %d (timeline %s); FPS %s, Frames %s, Start %s, End %s, Start TC %s, End TC %s, Duration %s",
                          n, pick.start_ms, pick.end_ms, first, last, tostring(timeline_fps), tostring(clip:GetClipProperty("FPS")),
                          tostring(clip:GetClipProperty("Frames")), tostring(clip:GetClipProperty("Start")),
                          tostring(clip:GetClipProperty("End")), tostring(clip:GetClipProperty("Start TC")),
                          tostring(clip:GetClipProperty("End TC")), tostring(clip:GetClipProperty("Duration"))))
      lines[#lines + 1] = n
   end
end

if #infos == 0 then
   return fail("None of the picks' videos could be brought into Resolve.")
end
local added = pool:AppendToTimeline(infos)
if added == nil then
   return fail("Resolve would not add the clips to the timeline \"" .. timeline:GetName() .. "\".")
end
for i, item in ipairs(objects(added)) do
   local ok, source_start = pcall(function() return item:GetSourceStartFrame() end)
   local ok2, source_end = pcall(function() return item:GetSourceEndFrame() end)
   print(string.format("VIDEOSEARCH PUT %d: %.3f to %.3f s of the video (source frames %s to %s at the timeline's rate), duration %s",
                       lines[i] or -1, (tonumber(ok and source_start) or 0) / timeline_fps,
                       (tonumber(ok2 and source_end) or 0) / timeline_fps, tostring(ok and source_start),
                       tostring(ok2 and source_end), tostring(item:GetDuration())))
end
for _, n in ipairs(lines) do
   print("VIDEOSEARCH SENT " .. n)
end
print("VIDEOSEARCH TIMELINE " .. timeline:GetName())
