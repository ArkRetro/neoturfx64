-- observation / scripted inputs (development only): as tools/mame/pul_search.lua's PUL_STATE, OBS_STATE is loaded as
-- the frame OBS_F0 - 1 with the ports of OBS_PREFIX at that frame; then the plan OBS_PLAN ("-150 L150 T900": letters
-- U D L R, '-' none, T = Up/Down towards the 0x0607 core's centre (4)+(48), clamped to OBS_YMAX; A tapped 2 on 2 off)
-- from OBS_F0 on, logging the ship and the enemy boxes near it. OBS_SAVE=F: at frame F (inputs those of F - 1, as the
-- search's segment starts) a save state obs_save.sta and OBS_REC = the prefix's inputs up to F0 - 1 and the plan's
local sp = manager.machine.devices[':maincpu'].spaces['program']
local ports = manager.machine.ioport.ports
local J1, ST = ':edge:joy:JOY1', ':edge:joy:START'
local FIELDS = {{J1, 'P1 Up'}, {J1, 'P1 Down'}, {J1, 'P1 Left'}, {J1, 'P1 Right'}, {J1, 'P1 A'}, {ST, '1 Player Start'}}
local f0 = tonumber(os.getenv('OBS_F0'))
local save = tonumber(os.getenv('OBS_SAVE') or '')
local function env(k) local v = os.getenv(k); if v and v ~= '' then return v end end
local plan = {}
for tok in os.getenv('OBS_PLAN'):gmatch('%S+') do
  local d, n = tok:match('^([UDLRTN%-]+)(%d+)$')   -- (N: A not tapped)
  for _ = 1, tonumber(n) do plan[#plan + 1] = d end
end
-- the prefix's port values at f0 - 1
local idx, cur, lines = {}, {0, 0, 0, 0, 0, 0}, {}
for i, fd in ipairs(FIELDS) do idx[fd[1] .. '|' .. fd[2]] = i end
for l in io.lines(os.getenv('OBS_PREFIX')) do
  local f, port, field, val = l:match('^(%d+)%s+(%S+)%s+(.-)%s+(%d+)$')
  if f and tonumber(f) < f0 then cur[idx[port .. '|' .. field]] = tonumber(val); lines[#lines + 1] = l end
end
local last = {table.unpack(cur)}
local function ramsum()   -- as tools/mame/cov_sum.lua
  local sum = 0
  for a = 0x100000, 0x10fffe, 2 do sum = (sum * 31 + sp:read_u16(a)) % 4294967291 end
  return sum
end
local sums = {}
for f in (env('OBS_SUMS') or ''):gmatch('%d+') do sums[tonumber(f)] = true end
local function apply(v) for i, fd in ipairs(FIELDS) do ports[fd[1]].fields[fd[2]]:set_value(v[i]) end end
local rec = {}
local stadir = manager.options.entries['state_directory']:value() .. '/pulstar'
local st, frame, done = nil, nil, nil
emu.register_frame_done(function()
  if not st then
    os.execute('mkdir -p ' .. stadir)
    local i, o = io.open(os.getenv('OBS_STATE'), 'rb'), io.open(stadir .. '/o.sta', 'wb'); o:write(i:read('a')); i:close(); o:close()
    apply(cur); manager.machine:load('o'); st = 0; return
  end
  if st == 0 then
    if manager.machine.time:as_double() < (f0 - 1) / 59.19 - 5 then return end
    -- (the first frame_done after the load holds the frame f0 already, as the search's PUL_STATE takes it: the save
    -- of a segment start F is run by MAME one frame on)
    st = 1; frame = f0 - 1
    -- OBS_WP=ADDR,LEN (hex; with -debug -debugger none, obs.sh OBS_DEBUG=1): a write watchpoint printing the PC
    if env('OBS_WP') then
      local a, l = env('OBS_WP'):match('(%x+),(%x+)')
      manager.machine.devices[':maincpu'].debug:wpset(sp, 'w', tonumber(a, 16), tonumber(l, 16), '1', 'printf "OBSWP pc=%x data=%x frame?",pc,wpdata; g')
      manager.machine.debugger.execution_state = 'run'
    end
  end
  frame = frame + 1
  if done then if frame > done + 2 then manager.machine:exit() end; return end
  local k = frame - f0 + 1
  local d = plan[k]
  if not d and not save then manager.machine:exit(); return end
  local p = sp:read_u32(0x101a0c)
  local y, x = sp:read_i16(p + 4), sp:read_i16(p + 8)
  local core
  for o = 0x105b14, 0x107514 - 64, 64 do if sp:read_u16(o) == 0x0607 and sp:read_u8(o + 56) == 0 then core = o end end
  local v
  if save and frame == save then v = {table.unpack(last)}
  else
    d = d or '-'
    local dd = d
    if d:find('T') and core then
      local cy = math.min(tonumber(env('OBS_YMAX') or '999'), sp:read_i16(core + 4) + sp:read_i16(core + 48))
      local yy = sp:read_i16(0x10132c)
      dd = d:gsub('T', yy < cy - 1 and 'D' or yy > cy + 1 and 'U' or '')
    end
    v = {dd:find('U') and 1 or 0, dd:find('D') and 1 or 0, dd:find('L') and 1 or 0, dd:find('R') and 1 or 0, d:find('N') and 0 or (k // 2) % 2, 0}
  end
  apply(v); rec[frame] = v; last = v
  if sums[frame] then print(string.format('OBS SUM %d %08x', frame, ramsum())) end
  -- OBS_WATCH="addr:size ...": those (hex address, size 1, 2 or 4) printed each frame ("OBSW")
  if env('OBS_WATCH') then
    local t = {}
    for a, z in env('OBS_WATCH'):gmatch('(%x+):(%d)') do
      local ad, zz = tonumber(a, 16), tonumber(z)
      t[#t + 1] = string.format('%s=%x', a, zz == 1 and sp:read_u8(ad) or zz == 2 and sp:read_u16(ad) or sp:read_u32(ad))
    end
    print(string.format('OBSW %d %s', frame, table.concat(t, ' ')))
  end
  -- OBS_SNAP=N: a snapshot every N frames (the state directory's snap/)
  local sn = tonumber(env('OBS_SNAP') or '')
  if sn and frame % sn == 0 then manager.machine.screens[':screen']:snapshot(string.format('obs_%06d.png', frame)) end
  local cy, cx, hy, hx = y + sp:read_i16(p + 48), x + sp:read_i16(p + 50), sp:read_i16(p + 52), sp:read_i16(p + 54)
  local t = {}
  for o = 0x105b14, 0x107514 - 64, 64 do
    local id = sp:read_u16(o)
    if id ~= 0 then
      local oy, ox = sp:read_i16(o + 4) + sp:read_i16(o + 48), sp:read_i16(o + 8) + sp:read_i16(o + 50)
      local g = math.max(math.abs(oy - cy) - sp:read_i16(o + 52) - hy, math.abs(ox - cx) - sp:read_i16(o + 54) - hx)
      if g < (tonumber(env('OBS_GAP') or '') or 20) or (id == 0x0607 and sp:read_u8(o + 56) == 0) then
        t[#t + 1] = string.format('%04x/%02x p%d @%d,%d h%d,%d g%d', id, sp:read_u8(o + 2), sp:read_u8(o + 56), oy, ox, sp:read_i16(o + 52), sp:read_i16(o + 54), g)
      end
    end
  end
  print(string.format('OBS %d %s st %d w %d/%d hp %s ship %d,%d hit %d lives %d | %s', frame, d or '=', sp:read_u8(0x10fdb6), sp:read_u16(0x101320), sp:read_u16(0x101adc),
    core and string.format('%d/%02x', sp:read_u16(core + 26), sp:read_u8(core + 3)) or '-', y, x,
    sp:read_u8(0x101a12), sp:read_u8(0x10132a), table.concat(t, '; ')))
  if save and frame == save then
    manager.machine:save('obs_save'); done = frame
    local h = io.open(os.getenv('OBS_REC'), 'w')
    for _, l in ipairs(lines) do h:write(l, '\n') end
    local prev = {table.unpack(cur)}
    for f = f0, save do
      for i, fd in ipairs(FIELDS) do if rec[f][i] ~= prev[i] then h:write(string.format('%d %s %s %d\n', f, fd[1], fd[2], rec[f][i])) end end
      prev = rec[f]
    end
    h:close()
  end
end)
