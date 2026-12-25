-- Pulstar input search (test stimulus for the captures, docs/PULSTAR_ROM.md "Partida"): MAME 0.264 without the
-- debugger, from power-on. A fixed opening (START at 2400, A at 2856 ends the how-to-play screen, A at 3012 takes
-- STAGE 1 on the stage select), then segments of PUL_SEG frames of random inputs (direction, A tapped / held for the
-- charge / released). At the start of every segment a MAME save state is kept; a segment after which the lives
-- counter (0x10132a: 2 -> 1 -> 0 at each loss, docs/PULSTAR_ROM.md) went down is undone by loading the state of an
-- earlier segment and trying other inputs there. From PUL_FREE on there is no undoing (losses, continue: START
-- tapped every 120 frames). The inputs actually kept are written to KOF_RECORD in the format of KOF_INPUTS
-- ("frame port field value", frame 1 = first frame_done without the debugger, as tools/mame/cov_drive.lua), so the
-- run is replayed from power-on by capture_chain.lua / trace_pcs.lua / cov_sum.lua; the replay is checked against
-- the "PUL END ramsum" printed here (tools/mame/cov_sum.lua).
--   PUL_END (last frame)  PUL_FREE  PUL_PREFIX, PUL_RESUME  PUL_2P  PUL_NOSTART  PUL_SCORE  PUL_FIRE  PUL_BOX
--   PUL_MAXDEPTH  PUL_ACCEPT  PUL_RECOVER  PUL_RING  PUL_AFTER_CLEAR (see below)  PUL_SEG (default 20)  PUL_SEED  KOF_RECORD  KOF_SNAP_DIR, PUL_SNAP_EVERY
if PUL_SEARCH_LOADED then return end
PUL_SEARCH_LOADED = true
local last = tonumber(os.getenv('PUL_END') or '20000')
local free = tonumber(os.getenv('PUL_FREE') or tostring(last))
local function env(k) local v = os.getenv(k); if v ~= '' then return v end end
local L = tonumber(env('PUL_SEG') or '20')
local snapdir, snapevery = os.getenv('KOF_SNAP_DIR'), tonumber(os.getenv('PUL_SNAP_EVERY') or '0')
math.randomseed(tonumber(env('PUL_SEED') or '1'))
local sp = manager.machine.devices[':maincpu'].spaces['program']
local ports = manager.machine.ioport.ports
local J1, ST = ':edge:joy:JOY1', ':edge:joy:START'
local FIELDS = {{J1, 'P1 Up'}, {J1, 'P1 Down'}, {J1, 'P1 Left'}, {J1, 'P1 Right'}, {J1, 'P1 A'}, {ST, '1 Player Start'}}
-- PUL_2P=1: the second player's joystick, A and START (2 Players Start) mirror the first's (both STARTs pressed
-- together on the title: two players taking turns); PUL_NOSTART=1: no START taps in the free part (a player with no
-- lives left is not continued: GAME OVER)
local twop, nostart = env('PUL_2P'), env('PUL_NOSTART')
if twop then
  local J2 = ':edge:joy:JOY2'
  for _, fd in ipairs({{J2, 'P2 Up'}, {J2, 'P2 Down'}, {J2, 'P2 Left'}, {J2, 'P2 Right'}, {J2, 'P2 A'}, {ST, '2 Players Start'}}) do
    table.insert(FIELDS, fd)
  end
end
local LIVES = 0x10132a
local frame = 1                 -- as cov_drive.lua without the debugger
local kept = {}                 -- kept[f] = input vector applied at frame_done f
local function apply(f, v)
  if twop and #v == 6 then v = {v[1], v[2], v[3], v[4], v[5], v[6], v[1], v[2], v[3], v[4], v[5], v[6]} end
  kept[f] = v
  for i, fd in ipairs(FIELDS) do ports[fd[1]].fields[fd[2]]:set_value(v[i]) end
end
-- PUL_STAGE_DOWN=n: n taps of Down on the stage select (frames 2984, 3004, ...), then A 10 frames after the last
-- (n = 1: STAGE 2, stage word 3; tools/mame/cov_scen_pulstar.lua opening)
local down = tonumber(os.getenv('PUL_STAGE_DOWN') or '') or 0
local selA = down > 0 and 2984 + 20 * down - 10 or 3012
local opening
opening = function(f)   -- the fixed opening's inputs at frame_done f
  local v = {0, 0, 0, 0, 0, 0}
  if f >= 2400 and f < 2406 then v[6] = 1 end
  if (f >= 2856 and f < 2862) or (f >= selA and f < selA + 6) then v[5] = 1 end
  for k = 1, down do if f >= 2984 + 20 * (k - 1) and f < 2990 + 20 * (k - 1) then v[2] = 1 end end
  return v
end
local P0 = 3080 + 20 * down                 -- first segment start (play has begun)
-- PUL_PREFIX=FILE PUL_RESUME=F: instead of the opening, the inputs of FILE (an earlier search's KOF_RECORD) are
-- replayed for the frames before F, and the search starts at F (the next stage of a game searched stage by stage)
local prefix = {}
if env('PUL_PREFIX') then
  P0 = assert(tonumber(os.getenv('PUL_RESUME')))
  local idx = {}
  for i, fd in ipairs(FIELDS) do idx[fd[1] .. '|' .. fd[2]] = i end
  local ev = {}
  for l in io.lines(os.getenv('PUL_PREFIX')) do
    local f, port, field, val = l:match('^(%d+)%s+(%S+)%s+(.-)%s+(%d+)$')
    if f then f = tonumber(f); ev[f] = ev[f] or {}; table.insert(ev[f], {assert(idx[port .. '|' .. field]), tonumber(val)}) end
  end
  local cur = {}
  for i = 1, #FIELDS do cur[i] = 0 end
  for f = 1, P0 - 1 do
    for _, e in ipairs(ev[f] or {}) do cur[e[1]] = e[2] end
    prefix[f] = {table.unpack(cur)}
  end
  opening = function(f) return prefix[f] end
end
local S0 = math.max(3900, P0)               -- the stage word is taken there (PUL_AFTER_CLEAR)
-- PUL_FIRE=tap,hold: the chances of A tapped and of A held in a segment (default 0.6,0.25; the rest: A released)
local PTAP, PHOLD = 0.6, 0.25
if env('PUL_FIRE') then PTAP, PHOLD = env('PUL_FIRE'):match('([%d.]+),([%d.]+)'); PTAP, PHOLD = tonumber(PTAP), tonumber(PHOLD) end
local DIRS = {{0,0,0,0}, {1,0,0,0}, {0,1,0,0}, {0,0,1,0}, {0,0,0,1}, {1,0,1,0}, {1,0,0,1}, {0,1,1,0}, {0,1,0,1}}
-- PUL_BOX=y0,y1,x0,x1: outside that box (the ship's position, y 0x10132c / x 0x10132e, which 0xd208 copies from the
-- ship's object every frame) a segment moves back towards it 7 times out of 10
local box = env('PUL_BOX') and {env('PUL_BOX'):match('(%d+),(%d+),(%d+),(%d+)')}
if box then for i = 1, 4 do box[i] = tonumber(box[i]) end end
-- PUL_BOX_AT=F,y0,y1,x0,x1: from frame F on, that box instead of PUL_BOX's (a section that needs another band)
local boxat = env('PUL_BOX_AT') and {env('PUL_BOX_AT'):match('(%d+),(%d+),(%d+),(%d+),(%d+)')}
if boxat then for i = 1, 5 do boxat[i] = tonumber(boxat[i]) end end
-- an object given as a hex address (6 digits), or as its id word (4 digits, e.g. 0607): the enemy-side slot
-- (0x105b14-0x107514) holding that id with part index (56) = 0 (the slot depends on the branch); nil when absent
local function objaddr(spec)
  if #spec > 4 then return tonumber(spec, 16) end
  local id = tonumber(spec, 16)
  for o = 0x105b14, 0x107514 - 64, 64 do
    if sp:read_u16(o) == id and sp:read_u8(o + 56) == 0 then return o end
  end
end
local function hpnow()   -- PUL_HP's word: the address given, or (26) of the object given by its id
  local spec = env('PUL_HP') and env('PUL_HP'):match('(%x+),')
  if not spec then return nil end
  if #spec > 4 then return sp:read_u16(tonumber(spec, 16)) end
  local o = objaddr(spec)
  return o and sp:read_u16(o + 26)
end
local function choose()
  local r = math.random()
  local box = box
  -- PUL_TRACK=OBJ,DY,X0,X1 (an object: hex address, or id word as objaddr): the box's y range is that object's centre (4)+(48) +- DY,
  -- its x range X0-X1 (to line up with a boss's weak point, the ship firing to the right)
  local tr = env('PUL_TRACK') and {env('PUL_TRACK'):match('(%x+),(%d+),(%d+),(%d+)')}
  local o = tr and objaddr(tr[1])
  if o and sp:read_u16(o) == 0 then o = nil end   -- the object is not there (yet)
  -- PUL_TRACK_VULN=1: only while the object can be hurt ((3) bit 7 clear, as 0x2a952 tests for 0x0607); else PUL_BOX
  if o and env('PUL_TRACK_VULN') and (sp:read_u8(o + 3) & 0x80) ~= 0 then o = nil end
  if not o then tr = nil end
  if tr then
    local cy = sp:read_i16(o + 4) + sp:read_i16(o + 48)
    -- PUL_TRACK_YMAX=Y: the centre taken no lower than Y (the scenery along the bottom)
    if env('PUL_TRACK_YMAX') then cy = math.min(cy, tonumber(env('PUL_TRACK_YMAX'))) end
    box = {cy - tonumber(tr[2]), cy + tonumber(tr[2]), tonumber(tr[3]), tonumber(tr[4])}
    -- PUL_TRACK_VIA=Y0,Y1,XV: while the ship is right of XV, the box's y range is Y0-Y1 instead (a corridor to go
    -- round the object, e.g. along the top over a boss whose weak point faces left)
    local via = env('PUL_TRACK_VIA') and {env('PUL_TRACK_VIA'):match('(%d+),(%d+),(%d+)')}
    if via and sp:read_i16(0x10132e) > tonumber(via[3]) then box[1], box[2] = tonumber(via[1]), tonumber(via[2]) end
  end
  if boxat and frame >= boxat[1] then box = {boxat[2], boxat[3], boxat[4], boxat[5]} end
  if box then
    local y, x = sp:read_i16(0x10132c), sp:read_i16(0x10132e)   -- 0x10132c = y (Down raises it), 0x10132e = x
    local d = {0, 0, 0, 0}   -- Up, Down, Left, Right
    if y < box[1] then d[2] = 1 elseif y > box[2] then d[1] = 1 end
    if x < box[3] then d[4] = 1 elseif x > box[4] then d[3] = 1 end
    if (d[1] + d[2] + d[3] + d[4]) > 0 and math.random() < tonumber(env('PUL_BOXP') or '0.7') then   -- PUL_BOXP: that chance
      return {dir = d, n = tr and L or math.random(L // 2, L), fire = r < PTAP and 'tap' or r < PTAP + PHOLD and 'hold' or 'none'}
    end
    -- PUL_BOX_PIN=U,D,L,R: inside the box (and not tracking), that direction held the whole segment, PUL_BOXP of the
    -- time (e.g. 1,0,0,1 keeps the ship against the top-right clamp)
    local pin = env('PUL_BOX_PIN') and {env('PUL_BOX_PIN'):match('(%d),(%d),(%d),(%d)')}
    if pin and not tr and (d[1] + d[2] + d[3] + d[4]) == 0 and math.random() < tonumber(env('PUL_BOXP') or '0.7') then
      return {dir = {tonumber(pin[1]), tonumber(pin[2]), tonumber(pin[3]), tonumber(pin[4])}, n = L, fire = r < PTAP and 'tap' or r < PTAP + PHOLD and 'hold' or 'none'}
    end
  end
  -- the direction is held for the first n frames of the segment only (fine moves in narrow places)
  return {dir = DIRS[math.random(#DIRS)], n = math.random(0, L), fire = r < PTAP and 'tap' or r < PTAP + PHOLD and 'hold' or 'none'}
end
local function seg_inputs(act, i)   -- i = 0.. within the segment
  local d = i < act.n and act.dir or DIRS[1]
  if danger and not (dangerto and frame >= dangerto) then d = guide(d) end
  local a = act.fire == 'hold' and 1 or act.fire == 'tap' and ((i // 2) % 2 == 0 and 1 or 0) or 0
  return {d[1], d[2], d[3], d[4], a, 0}
end
-- PUL_DANGER=M,T (input choice only; the emulation is not touched): inside a segment, the direction of each frame is
-- replaced by the one of DIRS whose ship position 8 pixels further (0x10132c = y, 0x10132e = x) is least dangerous,
-- when the segment's own is more dangerous than it. The danger is read from the RAM as the game tests it:
--  * the objects of the enemy side, the pools 0x105b14 (0x28 slots), 0x106514 (0x20) and 0x106d14 (0x20), 64 bytes each
--    (0xbfac-0xc16a), contiguous up to 0x107514, a slot in use when its word (0) is not zero: their box against the
--    ship's as 0x46ec does (centre (4)+(48), (8)+(50), half sizes (52), (54); the ship's object is the long at 0x101a0c),
--    each moved T frames on by its speed longs (12), (16) (16.16, as 0xdb62 writes them): a box at a gap g < M adds M - g;
--  * the scenery: 0x53d4 kills the ship when the cell of the map 0x10d000 under its point (4), (8) (0x540a: row (y >> 3)
--    & 0x3e, column ((x + 8) * 4 + (0x1017e2) * 64) & 0x7c0) is of type 1, 2 or 0x14 and the byte of 0x54b4 for its low
--    nibble and the quarter ((y >> 3) & 1, (x >> 3) & 1) is not zero (0x5468): such a point at the position or 8 pixels
--    ahead of it in x adds 4 * M; at 8 pixels above or below, or 16 or 24 ahead, M (the map scrolls towards the ship).
local danger = env('PUL_DANGER') and {env('PUL_DANGER'):match('(%d+),(%d+)')}
-- PUL_TERRAIN=DY,DX (default 8,24): how far around the point (up/down, ahead) the scenery is looked at
local terr = {8, 24}
if env('PUL_TERRAIN') then local a, b = env('PUL_TERRAIN'):match('(%d+),(%d+)'); terr = {tonumber(a), tonumber(b)} end
-- PUL_DANGER_UNTIL=F: the guide is off from frame F on (the hit log stays)
local dangerto = tonumber(env('PUL_DANGER_UNTIL') or '')
local QUAR, SIN = {}, {}
if danger then
  danger[1], danger[2] = tonumber(danger[1]), tonumber(danger[2])
  for i = 0, 63 do QUAR[i] = sp:read_u8(0x54b4 + i) end
  for i = 0, 255 do SIN[i] = sp:read_i16(0x191c + 2 * i) end
end
local function solid(y, x)
  y, x = y & 0xffff, x & 0xffff
  local a = 0x10d000 + ((y >> 3) & 0x3e) + ((((x + 8) & 0xffff) * 4 + ((sp:read_u16(0x1017e2) << 6) & 0xffff)) & 0x7c0)
  local c = sp:read_u8(a) & 0x1f
  if c ~= 1 and c ~= 2 and c ~= 0x14 then return false end
  return QUAR[(sp:read_u16(a) & 0xf) * 4 + ((y >> 3) & 1) * 2 + ((x >> 3) & 1)] ~= 0
end
local function s16(v) v = v & 0xffff; return v >= 0x8000 and v - 0x10000 or v end
local function hi(v) return s16((v & 0xffffffff) >> 16) end
local function s32(v) v = v & 0xffffffff; return v >= 0x80000000 and v - 0x100000000 or v end
-- 0xbb5a -> 0xb456: the angle word from an object at (oy, ox) to the ship at (sy, sx), by octant (word arithmetic,
-- divs.w truncating towards zero), the result through the table 0x171c
local function angle_to(oy, ox, sy, sx)
  local d4, d5 = s16(sy - oy), s16(sx - ox)
  if d4 == 0 then d4 = 1 end
  if d5 == 0 then d5 = 1 end
  local ay, ax = math.abs(d4), math.abs(d5)
  local function q(num, den) num = s16(num); local r = num / den; r = r < 0 and math.ceil(r) or math.floor(r); return r end
  local r
  if ay < ax then
    local up, dn = q((d4 << 5) - (ax >> 1), ax), q((d4 << 5) + (ax >> 1), ax)   -- 0xb522, 0xb512
    if d5 >= 0 then r = (d4 < 0 and up or dn) + 0x40 else r = 0xc0 - (d4 < 0 and up or dn) end
  else
    if d4 >= 0 then r = 0x80 - q((d5 << 5) + (ay >> 1), ay) else r = q((d5 << 5) - (ay >> 1), ay) end   -- 0xb534, 0xb544
  end
  return sp:read_u16(0x171c + 2 * (r & 0xff))
end
-- an object's position T frames on, as the game moves it (16.16 longs y, x); the ship taken where it is now
--  * 0x0604 (0x2a0ae): state 4 waits until the byte (58) (+1 a frame) is 0x14, then takes the angle byte (22) and
--    speed (20) set there, moves 3 times and goes on as state 8 in the same frame; state 8: while (62) < 0xc0, (62) + 1,
--    and from (62) > 4 the angle word (22) turns by 0x9c towards the ship (0xbafe mode 0: no turn when the high bytes
--    match), the speed longs (12), (16) from the table 0x191c and the speed byte (0xbc88/0xbca2); then one move (0xbc76)
--  * 0x0606 (0x2a4d4): turn 0x400 while (62) < 0x10, then straight
--  * 0x0605 (0x2a236): state 4 (while 0x101a8d = 0) a chain link, part p = (56): x steps 1 a frame down to
--    0xd8 + 0x20 p; the byte (58) + 1 a frame and y = high word of ((0x191c[(58)] * (4 - p)) << 11) + 0x380000, + 4 p;
--    state 8 (the boss beaten): falls, (12) + 0x600 a frame
-- 0x4b7c, the scroll: the longs 0x10137a (y), 0x10137e (x) + the speeds 0x101392, 0x101396 each frame; the step
-- 0x101412 / 0x101414 that 0x4932 adds to the objects that go with the scenery is the integer part before (0x101386,
-- 0x101388) minus the one after
function scroll_steps(t)
  local py, px = sp:read_i32(0x10137a), sp:read_i32(0x10137e)
  local vy, vx = sp:read_i32(0x101392), sp:read_i32(0x101396)
  local iy, ix = sp:read_i16(0x101386), sp:read_i16(0x101388)
  local r = {}
  for k = 1, t do
    py = s32(py + vy); px = s32(px + vx)
    r[k] = {s16(iy - hi(py)), s16(ix - hi(px))}; iy, ix = hi(py), hi(px)
  end
  return r
end
local function predict(o, t, sy, sx)
  local id, st = sp:read_u16(o), sp:read_u8(o + 2)
  local y, x = sp:read_i32(o + 4), sp:read_i32(o + 8)
  local vy, vx = sp:read_i32(o + 12), sp:read_i32(o + 16)
  local out = {}
  if id == 0x0604 and (st == 4 or st == 8) then
    local a, spd, c62, c58 = sp:read_u16(o + 22), sp:read_u8(o + 20), sp:read_u16(o + 62), sp:read_u8(o + 58)
    local function vel() local hb = a >> 8; vy = s32((SIN[hb] << 7) * spd); vx = s32((SIN[(hb + 0x40) & 0xff] << 7) * spd) end
    local function step8()
      if c62 < 0xc0 then
        c62 = c62 + 1
        if c62 > 4 then
          local want = angle_to(hi(y), hi(x), sy, sx)
          if (want & 0xff00) ~= (a & 0xff00) then
            if s16(want - a) < 0 then a = (a - 0x9c) & 0xffff else a = (a + 0x9c) & 0xffff end
          end
          vel()
        end
      end
      y = s32(y + vy); x = s32(x + vx)
    end
    for k = 1, t do
      if st == 4 then
        c58 = (c58 + 1) & 0xff
        if c58 == 0x14 then
          st = 8; a = (({0xb0, 0xbe, 0xc2, 0xd0})[(sp:read_u8(o + 56) & 3) + 1] << 8) | (a & 0xff); spd = 5; vel()
          for _ = 1, 3 do y = s32(y + vy); x = s32(x + vx) end
          step8()
        end
      else step8() end
      out[k] = {y, x}
    end
  elseif id == 0x0606 and (st == 4 or st == 8 or st == 0xc) then
    local a, sw, c62 = sp:read_u16(o + 22), sp:read_u16(o + 20), sp:read_u16(o + 62)
    local function vel() local hb, spd = a >> 8, sw >> 8; vy = s32((SIN[hb] << 7) * spd); vx = s32((SIN[(hb + 0x40) & 0xff] << 7) * spd) end
    for k = 1, t do
      if st == 4 then
        local want = angle_to(hi(y), hi(x), sy, sx)
        local d5, d6 = want & 0xff00, a & 0xff00
        if d5 ~= d6 then                                   -- 0xbafe mode 4 (0xbb2a): snaps when within the step
          if math.abs(s16(d6 - d5)) < 0x400 then a = d5
          elseif s16(want - a) < 0 then a = (a - 0x400) & 0xffff else a = (a + 0x400) & 0xffff end
        end
        vel(); y = s32(y + vy); x = s32(x + vx)
        sw = (sw - 0x20) & 0xffff
        if sw >= 0x8000 then st = 8; sw = 0 end
      elseif st == 8 then                                  -- stands, then aims at the ship at speed 8
        c62 = c62 + 1
        if c62 >= 0x10 then st = 0xc; c62 = 0; sw = 0x800; a = angle_to(hi(y), hi(x), sy, sx); vel() end
      else y = s32(y + vy); x = s32(x + vx) end
      out[k] = {y, x}
    end
  elseif id == 0x0605 and st == 4 and sp:read_u8(0x101a8d) == 0 then
    local p, c58 = sp:read_u8(o + 56), sp:read_u8(o + 58)
    local xw = hi(x)
    for k = 1, t do
      if xw ~= 0xd8 + 0x20 * p then xw = s16(xw - 1) end
      c58 = (c58 + 1) & 0xff
      local v = s32(((SIN[c58] * (4 - p)) << 11) + 0x380000)
      out[k] = {(hi(v) + 4 * p) << 16, xw << 16}
    end
  elseif (id == 0x0a10 and st == 4) or (id == 0x0039 and (st == 0x14 or st == 0x18)) then
    -- 0x0a10 (0x31a20) state 4 and 0x0039 (0x1329a) state 0x18: only 0x4932, the scroll's step; 0x0039 state 0x14 (0x135f8):
    -- 0x4932, then its speed longs (0xbc76), then (12) + 0x800
    local sc = scroll_steps(t)
    for k = 1, t do
      y = s32(y + (sc[k][1] << 16)); x = s32(x + (sc[k][2] << 16))
      if id == 0x0039 and st == 0x14 then y = s32(y + vy); x = s32(x + vx); vy = s32(vy + 0x800) end
      out[k] = {y, x}
    end
  elseif (id == 0x0b06 and (st == 0xc or st == 0x10)) or (id == 0x0b05 and st == 0xc) then
    -- 0x0b06 (0x34036) state 0x0c: 0x4932, then the speed longs; state 0x10: 0x4932 only. 0x0b05 (0x33d1a) state 0x0c
    -- (0x33e38): 0x4932; while (60) - 1 >= 0 the angle turns by the word (62) towards the ship's angle with its low
    -- byte cleared (0xbafe mode 0), the speed byte (20) from the table 0x33eac by the high nibble of 0x1019da, 0xbc88;
    -- then the speed longs
    local sc = scroll_steps(t)
    local a, c60, step = sp:read_u16(o + 22), s16(sp:read_u16(o + 60)), sp:read_u16(o + 62)
    local spd = sp:read_u8(0x33eac + ((sp:read_u8(0x1019da) & 0xf0) >> 4))
    for k = 1, t do
      y = s32(y + (sc[k][1] << 16)); x = s32(x + (sc[k][2] << 16))
      if id == 0x0b05 then
        c60 = s16(c60 - 1)
        if c60 >= 0 then
          local want = angle_to(hi(y), hi(x), sy, sx) & 0xff00
          if (want & 0xff00) ~= (a & 0xff00) then
            if s16(want - a) < 0 then a = (a - step) & 0xffff else a = (a + step) & 0xffff end
          end
          local hb = a >> 8; vy = s32((SIN[hb] << 7) * spd); vx = s32((SIN[(hb + 0x40) & 0xff] << 7) * spd)
        end
      end
      if st == 0xc then y = s32(y + vy); x = s32(x + vx) end
      out[k] = {y, x}
    end
  elseif id == 0x0033 and st == 4 then
    -- 0x0033 (0x11c08) state 4 (0x11cf0): y + (0x191c[(56) + 0xc0] << 9), (56) + 1, (12) cleared, then the speed longs
    local c56 = sp:read_u8(o + 56)
    for k = 1, t do
      y = s32(y + (SIN[(c56 + 0xc0) & 0xff] << 9)); c56 = (c56 + 1) & 0xff
      x = s32(x + vx); out[k] = {y, x}
    end
  elseif id == 0x0605 and st == 8 then
    for k = 1, t do vy = s32(vy + 0x600); y = s32(y + vy); x = s32(x + vx); out[k] = {y, x} end
  else
    for k = 1, t do y = s32(y + vy); x = s32(x + vx); out[k] = {y, x} end
  end
  return out
end
-- the enemy side's boxes at each of the next T frames (PUL_DANGER's T)
local function hazard_list()
  local h = {}
  local sy, sx = sp:read_i16(0x10132c), sp:read_i16(0x10132e)
  for o = 0x105b14, 0x107514 - 64, 64 do
    if sp:read_u16(o) ~= 0 then
      local oy, ox, hy, hx = sp:read_i16(o + 48), sp:read_i16(o + 50), sp:read_i16(o + 52), sp:read_i16(o + 54)
      for k, q in ipairs(predict(o, danger[2], sy, sx)) do
        h[#h + 1] = {hi(q[1]) + oy, hi(q[2]) + ox, hy, hx, k}
      end
    end
  end
  return h
end
-- (y, x: where the ship would be 8 frames on; y0, x0: where it is. An enemy box at step k is set against the ship
-- k/8 of the way there, and a box that would meet it (the gap of 0x46ec below 0) weighs 64 times the margin)
local function danger_at(h, p, y, x, y0, x0)
  local M, s = danger[1], 0
  y0, x0 = y0 or y, x0 or x
  local oy, ox, hy, hx = sp:read_i16(p + 48), sp:read_i16(p + 50), sp:read_i16(p + 52), sp:read_i16(p + 54)
  for _, e in ipairs(h) do
    local f = math.min(e[5] or 8, 8) / 8
    local cy, cx = y0 + (y - y0) * f + oy, x0 + (x - x0) * f + ox
    local g = math.max(math.abs(e[1] - cy) - e[3] - hy, math.abs(e[2] - cx) - e[4] - hx)
    if g < 0 then s = s + 64 * M elseif g < M then s = s + M - g end
  end
  for dy = -terr[1], terr[1], 8 do
    for dx = 0, terr[2], 8 do if solid(y + dy, x + dx) then s = s + (dy == 0 and dx <= 8 and 4 or 1) * M end end
  end
  return s
end
local function guide(d)
  local p = sp:read_u32(0x101a0c)
  if p < 0x104554 or p >= 0x105b14 then return d end
  local y, x, h = sp:read_i16(p + 4), sp:read_i16(p + 8), hazard_list()
  -- (the ship's position as the clamps seen in the RAM keep it: y no less than 32, x from 24 to 296)
  local function at(v) return danger_at(h, p, math.max(32, y + 8 * (v[2] - v[1])), math.min(296, math.max(24, x + 8 * (v[4] - v[3]))), y, x) end
  local best, bs = d, at(d)
  if bs == 0 then return d end
  for _, v in ipairs(DIRS) do local s = at(v); if s < bs then best, bs = v, s end end
  return best
end
-- PUL_PLAN="-150 L160 ..." (input choice only): fixed inputs from P0 on before the search starts, each token a set of
-- directions (U D L R, '-' none) and a frame count, A tapped (on 2 frames, off 2); the first segment starts after them
local plan = {}
if env('PUL_PLAN') then
  local DV = function(d) return {d:find('U') and 1 or 0, d:find('D') and 1 or 0, d:find('L') and 1 or 0, d:find('R') and 1 or 0} end
  for tok in env('PUL_PLAN'):gmatch('%S+') do
    local d, n = tok:match('^([UDLR%-]+)(%d+)$')
    for _ = 1, tonumber(n) do plan[#plan + 1] = DV(d) end
  end
end
local seg, segstart, act, lives0 = 0, P0 + #plan, nil, nil
local states = {}               -- states[k] = {frame=, lives=} for the saved segment starts
local fails = {}                -- fails[k] = losses seen at the end of segment k
local loads, losses = 0, 0
local best = nil
-- PUL_MAXDEPTH (default 60): the deepest undo, in segments; PUL_ACCEPT: see below
local maxdepth = tonumber(env('PUL_MAXDEPTH') or '60')
local accept, accepted, recover_end, skipcheck, recover_start, floorseg = env('PUL_ACCEPT'), 0, nil, nil, nil, 0
local saw2 = false
local stuck = tonumber(env('PUL_STUCK') or '')
local maxframe, loads_at_max = 0, 0
-- one save state per segment number (a ring of 64 was reused while the search went back more than 64 segments behind
-- the furthest one reached: a load then gave another segment's state under this one's frame number, and the inputs
-- kept did not replay to the same game); those before the floor are deleted
local function sname(k) return string.format('pul_seg%d', k) end
local function log(...) print(string.format('PUL %6d ', frame) .. string.format(...)) io.stdout:flush() end
local function write_rec(path, upto)
  local rec = assert(io.open(path, 'w'))
  local prev = {}
  for i = 1, #FIELDS do prev[i] = 0 end
  for f = 1, upto do
    local v = kept[f]
    if v then
      for i, fd in ipairs(FIELDS) do
        if v[i] ~= prev[i] then rec:write(string.format('%d %s %s %d\n', f, fd[1], fd[2], v[i])) end
      end
      prev = v
    end
  end
  rec:close()
end
local function ramsum()   -- tools/mame/cov_sum.lua's ramsum= (all the work RAM): a replay must give the same
  local sum = 0
  for a = 0x100000, 0x10fffe, 2 do sum = (sum * 31 + sp:read_u16(a)) % 4294967291 end
  return sum
end
local function finish()
  write_rec(assert(os.getenv('KOF_RECORD')), frame)
  local sum = ramsum()
  log('END frame=%d ramsum=%08x loads=%d losses_free=%d segments=%d accepted=%d', frame, sum, loads, losses, seg, accepted)
  manager.machine:exit()
end
local after = env('PUL_AFTER_CLEAR') and {env('PUL_AFTER_CLEAR'):match('(%d+),(%d+)')}
if after then after = {tonumber(after[1]), tonumber(after[2])} end
local cleared, stage0, prog0 = nil, nil, nil
local untiladdr = env('PUL_UNTIL') and tonumber(env('PUL_UNTIL'), 16)
-- PUL_UNTIL_WORD=ADDR,V (hex): the trigger is instead the word at ADDR becoming V (e.g. 101320,9: the stage word of the
-- ending, set when the last stage is cleared; the BIOS player status leaves 1 there, which would count as a loss)
local untilw = env('PUL_UNTIL_WORD') and {env('PUL_UNTIL_WORD'):match('(%x+),(%x+)')}
if untilw then untilw = {tonumber(untilw[1], 16), tonumber(untilw[2], 16)}; untiladdr = untiladdr or -1 end
-- PUL_UNTIL_BYTE=ADDR,V (hex): the same for a byte (e.g. 10fdb6,0: the BIOS player status 0 with the ship still alive,
-- the ending of the last stage; a lost last ship goes to 2, the continue, first)
local untilb = env('PUL_UNTIL_BYTE') and {env('PUL_UNTIL_BYTE'):match('(%x+),(%x+)')}
if untilb then untilb = {tonumber(untilb[1], 16), tonumber(untilb[2], 16)}; untiladdr = untiladdr or -1 end
-- PUL_SCORE=X (hex, BCD as the game keeps it): the trigger is instead the first player's score (long at 0x101322)
-- reaching X
local score = env('PUL_SCORE') and tonumber(env('PUL_SCORE'), 16)
local pending = nil             -- {frame=} after a load: the next frame_done is that frame
local loadreq, loadreq_name, savereq = nil, nil, nil
local stadir = manager.options.entries['state_directory']:value() .. '/pulstar'
-- PUL_DEBUG=A,B: the ramsum of every frame_done from A to B (each pass: "DBG frame ramsum"), to compare with a replay
local dbg = env('PUL_DEBUG') and {env('PUL_DEBUG'):match('(%d+),(%d+)')}
if dbg then dbg = {tonumber(dbg[1]), tonumber(dbg[2])} end
local loadwait, deleted = 0, 0
-- PUL_STATE=FILE (development only; the final proof is a replay from power-on): a save state taken right after the
-- frame_done of PUL_RESUME - 1 on the inputs of PUL_PREFIX (a search's pul_segK.sta kept with PUL_KEEPSTATES, its
-- segment start frame F = PUL_RESUME - 1, the prefix being that search's inputs up to F): loaded at the first
-- frame_done instead of running the opening, the record still holds the prefix's inputs from frame 1
local startsta, startwait = env('PUL_STATE'), nil
emu.register_frame_done(function()
  if startsta then
    if not startwait then
      os.execute('mkdir -p ' .. stadir)
      local i, o = assert(io.open(startsta, 'rb')), assert(io.open(stadir .. '/pul_start.sta', 'wb'))
      o:write(i:read('a')); i:close(); o:close()
      for f = 1, P0 - 1 do kept[f] = opening(f) end
      startwait = 0
      for i, fd in ipairs(FIELDS) do ports[fd[1]].fields[fd[2]]:set_value(kept[P0 - 1][i]) end
      manager.machine:load('pul_start')
      return
    end
    -- loaded when the machine's time is that of frame P0 - 1 (about 59.19 frames a second)
    if manager.machine.time:as_double() < (P0 - 1) / 59.19 - 5 then
      startwait = startwait + 1
      if startwait % 65 == 0 then manager.machine:load('pul_start') end
      if startwait > 300 then log('PUL_STATE %s never loaded: stopping', startsta); return finish() end
      return
    end
    log('PUL_STATE %s loaded (time %.3f) as frame %d', startsta, manager.machine.time:as_double(), P0 - 1)
    startsta = nil; frame = P0 - 1
  end
  -- MAME runs a requested save or load only when no anonymous timer is pending (running_machine::handle_saveload,
  -- for at most a second), so possibly after the next frame_done. A load not run yet (the machine's time went on
  -- since the request): this frame_done is not counted, the inputs stay those of the save point, and the next one
  -- is looked at again (LOADLATE)
  if loadreq and manager.machine.time:as_double() > loadreq then
    loadwait = loadwait + 1
    log('LOADLATE: load of %s requested at %.6f not run by this frame_done (%d)', loadreq_name, loadreq, loadwait)
    -- MAME drops a request still blocked after a second (handle_saveload): ask again, a few times
    if loadwait % 65 == 0 and loadwait <= 260 then loadreq = manager.machine.time:as_double(); manager.machine:load(loadreq_name) end
    if loadwait > 300 then log('no way through near frame %d: stopping (the load never ran)', frame); return finish() end
    local v = kept[segstart]
    for i, fd in ipairs(FIELDS) do ports[fd[1]].fields[fd[2]]:set_value(v[i]) end
    return
  end
  loadreq = nil; loadwait = 0
  frame = frame + 1
  -- a save not written by this frame_done holds a later instant than its frame: never loaded (SAVELATE)
  if savereq then
    local h = io.open(savereq[1], 'rb')
    if h then h:close() else log('SAVELATE: segment %d (frame %d) not written by this frame_done', savereq[2], states[savereq[2]].frame); states[savereq[2]].bad = true end
    savereq = nil
  end
  if pending then frame = pending; pending = nil end
  -- PUL_HITLOSS=1 (input choice only): the ship's hit flag 0x101a12 (0xccaa) set during a segment makes it a loss at
  -- its end, without waiting for the lives counter (the death takes some 250 frames)
  if env('PUL_HITLOSS') and frame > P0 and sp:read_u8(0x101a12) ~= 0 then hitseg = true end
  -- PUL_HITLOG=1: when the ship's hit flag 0x101a12 (0xccaa) is set, the ship's point, whether the scenery test of
  -- 0x53d4 is true there, and the enemy-side object whose box is nearest (its word (0), centre, half sizes, gap)
  if env('PUL_HITLOG') and danger then
    local hf = sp:read_u8(0x101a12)
    if hf ~= 0 and (hitprev or 0) == 0 then
      local p = sp:read_u32(0x101a0c)
      local y, x = sp:read_i16(p + 4), sp:read_i16(p + 8)
      local cy, cx, hy, hx = y + sp:read_i16(p + 48), x + sp:read_i16(p + 50), sp:read_i16(p + 52), sp:read_i16(p + 54)
      local bo, bg = nil, 1e9
      for o = 0x105b14, 0x107514 - 64, 64 do
        if sp:read_u16(o) ~= 0 then
          local g = math.max(math.abs(sp:read_i16(o + 4) + sp:read_i16(o + 48) - cy) - sp:read_i16(o + 52) - hy,
                             math.abs(sp:read_i16(o + 8) + sp:read_i16(o + 50) - cx) - sp:read_i16(o + 54) - hx)
          if g < bg then bo, bg = o, g end
        end
      end
      log('HIT ship %d,%d scenery %s nearest %s', y, x, tostring(solid(y, x)),
        bo and string.format('%06x id %04x at %d,%d gap %d', bo, sp:read_u16(bo), sp:read_i16(bo + 4), sp:read_i16(bo + 8), bg) or '-')
    end
    -- with the previous frame's enemy side (a bullet that hits is gone by now): those whose box met the ship's then
    if hf ~= 0 and (hitprev or 0) == 0 and hitsnap then
      local t = {}
      for _, e in ipairs(hitsnap.objs) do
        local g = math.max(math.abs(e[3] - hitsnap.cy) - e[5] - hitsnap.hy, math.abs(e[4] - hitsnap.cx) - e[6] - hitsnap.hx)
        if g < 3 then t[#t + 1] = string.format('%06x:%04x st %02x at %d,%d half %d,%d v %d,%d gap %d', e[1], e[2], e[7], e[3], e[4], e[5], e[6], e[8], e[9], g) end
      end
      log('HITPREV ship %d,%d: %s', hitsnap.cy, hitsnap.cx, table.concat(t, '; '))
    end
    hitprev = hf
    do   -- (globals) this frame's snapshot for the next one
      local p = sp:read_u32(0x101a0c)
      hitsnap = {objs = {}, cy = sp:read_i16(p + 4) + sp:read_i16(p + 48), cx = sp:read_i16(p + 8) + sp:read_i16(p + 50), hy = sp:read_i16(p + 52), hx = sp:read_i16(p + 54)}
      for o = 0x105b14, 0x107514 - 64, 64 do
        if sp:read_u16(o) ~= 0 then
          hitsnap.objs[#hitsnap.objs + 1] = {o, sp:read_u16(o), sp:read_i16(o + 4) + sp:read_i16(o + 48), sp:read_i16(o + 8) + sp:read_i16(o + 50),
            sp:read_i16(o + 52), sp:read_i16(o + 54), sp:read_u8(o + 2), sp:read_i32(o + 12) >> 12, sp:read_i32(o + 16) >> 12}
        end
      end
    end
  end
  -- PUL_PREDCHECK=T: each frame, every enemy-side object's predicted position T frames on (predict) against where
  -- it is then (same slot, same id): the counts of exact and wrong ones per id, every 600 frames ("PRED")
  if env('PUL_PREDCHECK') and danger then   -- (predq, predn: globals)
    local T = tonumber(env('PUL_PREDCHECK'))
    predq = predq or {}; predn = predn or {}
    local sy, sx = sp:read_i16(0x10132c), sp:read_i16(0x10132e)
    for _, e in ipairs(predq[frame] or {}) do
      local o, id, py, px = e[1], e[2], e[3], e[4]
      if sp:read_u16(o) == id then
        local k = string.format('%04x/%02x', id, e[7]); predn[k] = predn[k] or {0, 0, 0}
        local ay, ax = sp:read_i16(o + 4), sp:read_i16(o + 8)
        if ay == py and ax == px then predn[k][1] = predn[k][1] + 1
        elseif T == 1 and ay == e[5] and ax == e[6] then predn[k][3] = predn[k][3] + 1   -- not moved: a frame the game skipped
          if predn[k][3] <= 3 then log('PREDSKIP %s slot %06x st %02x predicted %d,%d stays %d,%d', k, o, sp:read_u8(o + 2), py, px, ay, ax) end
        else predn[k][2] = predn[k][2] + 1
          if predn[k][2] <= 5 then log('PREDMISS %s slot %06x st %02x predicted %d,%d is %d,%d', k, o, sp:read_u8(o + 2), py, px, sp:read_i16(o + 4), sp:read_i16(o + 8)) end
        end
      end
    end
    predq[frame] = nil
    local l = {}
    for o = 0x105b14, 0x107514 - 64, 64 do
      if sp:read_u16(o) ~= 0 then local q = predict(o, T, sy, sx)[T]; l[#l + 1] = {o, sp:read_u16(o), hi(q[1]), hi(q[2]), sp:read_i16(o + 4), sp:read_i16(o + 8), sp:read_u8(o + 2)} end
    end
    predq[frame + T] = l
    if frame % 100 == 0 then
      local t = {}
      for k, v in pairs(predn) do t[#t + 1] = string.format('%s %d/%d (skipped %d)', k, v[1], v[1] + v[2], v[3]) end
      table.sort(t); log('PRED %s', table.concat(t, ' '))
    end
  end
  if dbg and frame >= dbg[1] and frame <= dbg[2] then print(string.format('DBG %d %08x', frame, ramsum())) end
  if snapdir and snapevery > 0 and frame % snapevery == 0 then
    manager.machine.screens[':screen']:snapshot(string.format('%s/srch_%06d.png', snapdir, frame))
  end
  if snapdir and env('PUL_RING') and frame % 5 == 0 then
    manager.machine.screens[':screen']:snapshot(string.format('%s/ring_%02d.png', snapdir, (frame // 5) % 41))
  end
  if frame >= last then return finish() end
  -- PUL_AFTER_CLEAR=a,b: when the first player's stage count 0x101adc (0x388ee adds 1 when a stage is cleared; the stage
-- word 0x101320 is the table at 0x2a12 indexed by it, 0x29e2) goes above its value at frame S0 (3900, or PUL_RESUME), or,
  -- with PUL_UNTIL=ADDR (hex), when the byte at ADDR becomes non-zero: a more frames of search, then b frames without
  -- undoing (losses, the continue screen), then the end
  if frame == S0 then
    stage0, prog0 = sp:read_u16(0x101320), sp:read_u16(0x101adc)
    log('at %d: stage word %d, progress %d, lives %d, score %08x', S0, stage0, sp:read_u16(0x101adc), sp:read_u8(LIVES),
        sp:read_u32(0x101322))
  end
  if after and not cleared and frame > S0 and
     ((score and sp:read_u32(0x101322) >= score) or (untilw and sp:read_u16(untilw[1]) == untilw[2]) or (untilb and sp:read_u8(untilb[1]) == untilb[2]) or (not untilw and not untilb and untiladdr and sp:read_u8(untiladdr) ~= 0) or
      (not untiladdr and not score and sp:read_u16(0x101adc) > prog0)) then
    cleared = frame; free = frame + after[1]; last = free + after[2]
    log('stage word %d, trigger: free from %d, end at %d', sp:read_u16(0x101320), free, last)
  end
  if frame < P0 then apply(frame, opening(frame)); return end
  if frame < P0 + #plan then local d = plan[frame - P0 + 1]; apply(frame, {d[1], d[2], d[3], d[4], ((frame - P0 + 1) // 2) % 2, 0}); return end
  -- the continue screen (BIOS player status 0x10fdb6 = 2, 0x3681c): START is tapped at once (its countdown runs out
  -- fast, A speeds it up, 0x36a1c; then GAME OVER), and the segment counts as a loss
  local cont = sp:read_u8(0x10fdb6) == 2
  if cont then saw2 = true end
  -- after an accepted loss: the free part's inputs with START taps (the continue) until the BIOS player status
  -- 0x10fdb6 is 1 (playing) again and at least PUL_RECOVER frames (default 300) have gone by, then the search goes on
  -- from there, never undoing to before that point
  if recover_end then
    -- GAME OVER (the status 0 after the continue ran out) would start a new game at stage 1 with the START taps
    if sp:read_u8(0x10fdb6) == 0 then log('no way through near frame %d: stopping (GAME OVER)', frame); return finish() end
    if frame < recover_end or sp:read_u8(0x10fdb6) ~= 1 then
      apply(frame, {0, 0, 0, 0, cont and 0 or (frame // 2) % 2, (cont and (frame // 4) % 2 == 0 or frame % 60 < 6) and 1 or 0}); return
    end
    recover_end = nil; seg = seg + 1; segstart = frame; fails = {}; skipcheck = true; floorseg = seg
    for k = deleted, floorseg - 1 do os.remove(stadir .. '/' .. sname(k) .. '.sta') end
    deleted = floorseg
    log('search again from %d: lives %d, status %d, ramsum %08x', frame, sp:read_u8(LIVES), sp:read_u8(0x10fdb6), ramsum())
  end
  if frame >= free then
    local v = {0, 0, 0, 0, (frame // 2) % 2, (not nostart and frame % 120 < 6) and 1 or 0}
    if frame % 600 < 200 then v[5] = 1 end            -- a charge now and then
    if (frame // 90) % 4 == 0 then v[1] = 1 elseif (frame // 90) % 4 == 2 then v[2] = 1 end
    -- PUL_FREE_IDLE=1: nothing pressed in the free part (the ending and the credits as they run on their own)
    if env('PUL_FREE_IDLE') then v = {0, 0, 0, 0, 0, 0} end
    if sp:read_u8(LIVES) < (lives0 or 0) then losses = losses + 1 end
    lives0 = sp:read_u8(LIVES)
    apply(frame, v); return
  end
  if frame == segstart then
    -- end of the previous segment: a loss undoes it
    local lv, st = sp:read_u8(LIVES), sp:read_u8(0x10fdb6)
    -- a loss: the lives counter went down, or the BIOS player status 0x10fdb6 left 1 (playing; 0x3681c sets 2 when
    -- the last ship is lost: the continue)
    local lost = seg > 0 and not skipcheck and (lv < states[seg - 1].lives or (states[seg - 1].st == 1 and (st ~= 1 or saw2)))
    if hitseg and seg > 0 and not skipcheck then lost = true end
    hitseg = nil   -- (global)
    -- PUL_HP=ADDR,N (hex address of a boss's hit points word, e.g. 0x0607's (26)): also a loss when the word has not
    -- gone down since the segment N back (the boss is not being hurt: the branch is given up like a lost ship)
    local hpw = env('PUL_HP') and {env('PUL_HP'):match('(%x+),(%d+)')}
    local hp = hpnow()
    if hpw and hp and not lost and seg > 0 and not skipcheck and states[seg - tonumber(hpw[2])] and states[seg - tonumber(hpw[2])].hp
      and hp > 0 and hp < 0x8000 and hp >= states[seg - tonumber(hpw[2])].hp then lost = true end
    -- PUL_PROG=N: also a loss when the first player's score (BCD long 0x101322) has not gone up since the segment N back
    local pn = tonumber(env('PUL_PROG') or '')
    if pn and not lost and seg > 0 and not skipcheck and states[seg - pn] and states[seg - pn].sc
      and sp:read_u32(0x101322) <= states[seg - pn].sc then lost = true end
    saw2 = false
    if lost then
      -- undo the last 4 segments; every 8 losses ending the same segment, 4 more (up to 60)
      fails[seg] = (fails[seg] or 0) + 1
      if snapdir and loads % 25 == 0 then
        manager.machine.screens[':screen']:snapshot(string.format('%s/loss_%06d_%d.png', snapdir, frame, loads))
        -- PUL_RING=1: the ring of snapshots of the last 200 frames (every 5) kept for this loss
        if env('PUL_RING') then
          for f = frame - 200, frame, 5 do
            os.rename(string.format('%s/ring_%02d.png', snapdir, (f // 5) % 41), string.format('%s/L%d_%06d.png', snapdir, loads, f))
          end
        end
      end
      local depth = 4 + 4 * (fails[seg] // 8)
      -- PUL_BACKMAX=N: the undo is bounded to the last N segments before the furthest one reached (maxseg): the
      -- depth cycles 4, 8, ... up to N instead of growing until it is back at segment 0
      local bm = tonumber(env('PUL_BACKMAX') or '')
      -- (the window widens by N every 2000 loads with no new furthest frame)
      if bm then bm = bm * (1 + (loads - loads_at_max) // 2000) end
      if bm then
        depth = 4 + 4 * ((fails[seg] // 8) % (bm // 4))
        if seg - depth < (maxseg or 0) - bm then depth = math.max(1, seg - ((maxseg or 0) - bm)) end
      end
      -- PUL_STUCK=N (with PUL_ACCEPT): also a loss after N loads without reaching a frame further than any before
      -- is accepted (the undo otherwise walks far back, losses spread over many segments)
      if (not bm and depth > maxdepth) or (bm and loads - loads_at_max > tonumber(env('PUL_BACKLOADS') or '30000')) or (accept and stuck and loads - loads_at_max > stuck) then
        if not accept then log('no way through near frame %d: stopping', frame); return finish() end
        -- PUL_ACCEPT=1: the loss stays (the game goes on as it does after it: the ship's restart, or the continue)
        accepted = accepted + 1
        log('no way through near frame %d: loss accepted (%d), lives %d, status %d, ramsum %08x', frame, accepted, lv, st, ramsum())
        recover_end = frame + tonumber(env('PUL_RECOVER') or '300')
        loads_at_max = loads
        apply(frame, kept[frame - 1] or {0, 0, 0, 0, 0, 0})
        return
      end
      local back = math.max(floorseg, seg - depth)   -- (not before the last accepted loss)
      while back > floorseg and states[back].bad do back = back - 1 end
      if states[back].bad then log('no way through near frame %d: stopping (no good save state to go back to)', frame); return finish() end
      seg = back; segstart = states[back].frame; loads = loads + 1
      if loads % 50 == 0 then log('loads %d, back to segment %d (frame %d), PUL_HP word %s', loads, seg, segstart, tostring(hpnow())) end
      -- from the save point to the next frame_done the machine runs with the inputs it had when it was saved
      apply(frame, kept[segstart])
      kept[frame] = nil        -- (this frame of the branch left is not one of the game's)
      pending = segstart + 1   -- (the state was saved after the frame_done of segstart)
      loadreq, loadreq_name = manager.machine.time:as_double(), sname(seg)
      predq = nil   -- (PUL_PREDCHECK: the predictions were for the branch left)
      manager.machine:load(sname(seg))
      return
    end
    skipcheck = nil
    states[seg] = {frame = frame, lives = lv, st = st, hp = hpnow(), sc = sp:read_u32(0x101322)}
    if frame > maxframe then maxframe = frame; loads_at_max = loads; maxseg = seg end   -- (maxseg: global)
    -- the furthest point reached so far, every 1000 frames: its inputs to KOF_RECORD.best (to resume a search that
    -- got stuck further on, or to look at the place)
    if frame // 1000 > (best or 0) // 1000 then best = frame; write_rec(os.getenv('KOF_RECORD') .. '.best', frame) end
    -- the inputs stay those of the previous segment for this frame (the save happens after this frame_done)
    apply(frame, kept[frame - 1] or {0, 0, 0, 0, 0, 0})
    savereq = {stadir .. '/' .. sname(seg) .. '.sta', seg}; os.remove(savereq[1])
    manager.machine:save(sname(seg))
    act = nil
    return
  end
  if frame == segstart + 1 then act = choose() end
  local v = seg_inputs(act, frame - segstart - 1)
  if cont then v[5] = 0; v[6] = (frame // 4) % 2 == 0 and 1 or 0 end
  apply(frame, v)
  if frame == segstart + L then seg = seg + 1; segstart = frame + 1 end
end)
