-- Glimpse 的版本信息，实时取自 GitLab 项目 kaguya/glimpse（ID 150）：
--
--   GET /kaguya/glimpse/releases.json  版本页用：每个版本的版本号、日期、说明、下载地址
--   GET /kaguya/glimpse/update.json    Glimpse 启动时检查更新用：
--       {"latest": {...}, "required": {...} 或 null}，各带安装包的 SHA-256 和大小
--   GET /kaguya/glimpse/plugins.json   引擎插件的最新版本（每个插件各自的版本号）：
--       {"plugins": [{"id", "version", "platform", "api", "url", "sha256", "size"}, ...]}
--       取自软件包仓库里的 glimpse-plugin-<id> 软件包，文件名
--       glimpse-plugin-<id>-<版本>-api<接口版本>-<平台>.zip（.gitlab-ci.yml 上传）
--
-- 只输出这些字段：作者、提交、邮箱等 Release 的其他内容不会公开。
-- 下载地址指向 /glimpse-downloads/<版本>/<文件>（同一个 server 里转发到 GitLab 软件包仓库）。
--
-- 依赖：
--   nginx.conf 的 http{} 里                  lua_shared_dict glimpse 1m;
--   conf.d/pages.yanlei.org.conf 里          两个 location，以及 internal 的 /__glimpse_api/
--                                           （带 GitLab 令牌，令牌在 glimpse-api-token.inc）
--   必须更新的版本                            pages.yanlei.org.conf 里 set $glimpse_required_version
--
-- 仓库里 deploy/nginx/ 有这份文件和 location 片段的副本（不含令牌）。

local cjson = require "cjson.safe"
if cjson.encode_escape_forward_slash then cjson.encode_escape_forward_slash(false) end

local store = ngx.shared.glimpse
local TTL = 60                          -- 结果缓存多久（秒）：发布后最多这么久就能看到
local DOWNLOAD_BASE = "/glimpse-downloads"

local _M = {}

-- GitLab API（项目 150 下的路径），失败时返回 nil 和原因
local function api(path, args)
  local res = ngx.location.capture("/__glimpse_api/" .. path, { args = args })
  if res.status ~= ngx.HTTP_OK then
    return nil, "GitLab " .. path .. " " .. res.status
  end
  local data = cjson.decode(res.body)
  if data == nil then return nil, "GitLab " .. path .. ": not JSON" end
  return data
end

-- 有安装包的版本，新的在前
local function releases()
  local list, err = api("releases", { per_page = 100 })
  if not list then return nil, err end
  local out = setmetatable({}, cjson.array_mt)
  for _, r in ipairs(list) do
    local files = setmetatable({}, cjson.array_mt)
    local links = (type(r.assets) == "table" and r.assets.links) or {}
    for _, link in ipairs(links) do
      local version, name = tostring(link.url or ""):match("/packages/generic/[^/]+/([^/]+)/([^/?]+)")
      if version then
        files[#files + 1] = { name = name, url = DOWNLOAD_BASE .. "/" .. version .. "/" .. name, package_version = version }
      end
    end
    if #files > 0 then
      out[#out + 1] = {
        version = (tostring(r.tag_name or ""):gsub("^v", "")),
        date = tostring(r.released_at or r.created_at or ""):sub(1, 10),
        notes = r.description or "",
        files = files,
      }
    end
  end
  return out
end

-- 软件包仓库里这个文件的记录（同名多次上传时取最新的一次）
local function package_file(version, name)
  local packages, err = api("packages", { package_name = "glimpse", package_version = version, package_type = "generic" })
  if not packages then return nil, err end
  if not packages[1] then return nil, "no package " .. version end
  local files, err2 = api("packages/" .. packages[1].id .. "/package_files", { per_page = 100 })
  if not files then return nil, err2 end
  local found
  for _, f in ipairs(files) do
    if f.file_name == name then found = f end
  end
  if not found or not found.file_sha256 then return nil, "no file " .. name end
  return found
end

-- 自动更新只有 Windows 版：取这个版本的 Windows 精简包（不含引擎插件；更新时
-- 覆盖程序文件，已有的插件保留），没有精简包的旧版本取完整包。
-- 同一个版本还有 Linux 的 .deb、.rpm（完整、精简各一个）。
local function windows_file(release)
  for _, f in ipairs(release.files) do
    if f.name:match("%-windows%-x64%-minimal%.zip$") then return f end
  end
  for _, f in ipairs(release.files) do
    if f.name:match("%-windows%-x64%.zip$") then return f end
  end
  return nil
end

local function update_entry(release)
  local file = windows_file(release)
  if not file then return nil, "no Windows package in " .. release.version end
  local record, err = package_file(file.package_version, file.name)
  if not record then return nil, err end
  return { version = release.version, url = file.url, sha256 = record.file_sha256, size = record.size, notes = release.notes }
end

local function update()
  local list, err = releases()
  if not list then return nil, err end
  local result = { latest = cjson.null, required = cjson.null }
  if list[1] then
    result.latest = update_entry(list[1]) or cjson.null
  end
  local required = (ngx.var.glimpse_required_version or ""):gsub("^v", "")
  if required ~= "" then
    for _, r in ipairs(list) do
      if r.version == required then
        result.required = update_entry(r) or cjson.null
      end
    end
    if result.required == cjson.null then
      ngx.log(ngx.WARN, "glimpse: required version ", required, " has no release package")
    end
  end
  return result
end

-- --- 插件 ---------------------------------------------------------------------

-- "1.10.0" > "1.9.2"
local function version_less(a, b)
  local pa, pb = {}, {}
  for n in a:gmatch("%d+") do pa[#pa + 1] = tonumber(n) end
  for n in b:gmatch("%d+") do pb[#pb + 1] = tonumber(n) end
  for i = 1, math.max(#pa, #pb) do
    local x, y = pa[i] or 0, pb[i] or 0
    if x ~= y then return x < y end
  end
  return false
end

local function plugins()
  local packages, err = api("packages", { package_type = "generic", package_name = "glimpse-plugin-", per_page = 100 })
  if not packages then return nil, err end
  -- 每个插件取最新版本
  local newest = {}
  for _, p in ipairs(packages) do
    local id = tostring(p.name or ""):match("^glimpse%-plugin%-(.+)$")
    local version = tostring(p.version or "")
    if id and version:match("^%d+%.%d+%.%d+$") and (not newest[id] or version_less(newest[id].version, version)) then
      newest[id] = p
    end
  end
  local out = setmetatable({}, cjson.array_mt)
  for id, p in pairs(newest) do
    local files, err2 = api("packages/" .. p.id .. "/package_files", { per_page = 100 })
    if not files then return nil, err2 end
    for _, f in ipairs(files) do
      local name = tostring(f.file_name or "")
      local api_version, platform = name:match("^glimpse%-plugin%-.+%-%d+%.%d+%.%d+%-api(%d+)%-(.+)%.zip$")
      if api_version and f.file_sha256 then
        out[#out + 1] = {
          id = id, version = p.version, platform = platform, api = tonumber(api_version),
          url = DOWNLOAD_BASE .. "/plugins/" .. id .. "/" .. p.version .. "/" .. name,
          sha256 = f.file_sha256, size = f.size,
        }
      end
    end
  end
  return { plugins = out }
end

-- 内部字段（package_version）不往外给
local function public_releases()
  local list, err = releases()
  if not list then return nil, err end
  for _, r in ipairs(list) do
    for _, f in ipairs(r.files) do f.package_version = nil end
  end
  return list
end

local function serve(key, build)
  local body = store and store:get(key)
  if not body then
    local data, err = build()
    if not data then
      ngx.log(ngx.ERR, "glimpse ", key, ": ", err)
      ngx.status = ngx.HTTP_BAD_GATEWAY
      ngx.header["Content-Type"] = "application/json; charset=utf-8"
      ngx.header["Cache-Control"] = "no-store"
      ngx.say('{"error":"release information unavailable"}')
      return ngx.exit(ngx.status)
    end
    body = cjson.encode(data)
    if store then store:set(key, body, TTL) end
  end
  ngx.header["Content-Type"] = "application/json; charset=utf-8"
  ngx.header["Cache-Control"] = "public, max-age=" .. TTL
  ngx.header["Access-Control-Allow-Origin"] = "*"
  ngx.say(body)
end

function _M.releases()
  return serve("releases", public_releases)
end

function _M.plugins()
  return serve("plugins", plugins)
end

function _M.update()
  -- 必须更新的版本是缓存键的一部分：改了配置马上生效
  return serve("update:" .. (ngx.var.glimpse_required_version or ""), update)
end

return _M
