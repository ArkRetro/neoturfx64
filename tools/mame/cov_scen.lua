-- Coverage scenarios for tools/mame/cov_drive.lua (docs/COVERAGE.md). Each one is a function of the driver's api.
local S = {}
local J = {':edge:joy:JOY1', ':edge:joy:JOY2'}
local ST, CO = ':edge:joy:START', ':AUDIO_COIN'
local STN = {'1 Player Start', '2 Players Start'}

-- press a field of player p (1/2) for n frames, then release; returns after the release frame
local function tap(a, p, name, n)
  a.set(J[p], 'P' .. p .. ' ' .. name, 1); a.wait(n or 4); a.set(J[p], 'P' .. p .. ' ' .. name, 0)
end
local function coin(a, p) a.set(CO, 'Coin ' .. p, 1); a.wait(15); a.set(CO, 'Coin ' .. p, 0) end
local function start(a, p, n) a.set(ST, STN[p], 1); a.wait(n or 6); a.set(ST, STN[p], 0) end
S.tap, S.coin, S.start = tap, coin, start

function S.explore(a)
  a.wait(899); coin(a, 1); a.wait(85); start(a, 1)
  for i = 1, 60 do
    a.wait(16); if i % 3 == 0 then tap(a, 1, 'A') end
    a.snap('x')
  end
end

local function objs(a)
  local t = {}
  for o = 0x100300, 0x107f00, 0x200 do
    local r = a.r32(o); if r ~= 0 then t[#t + 1] = string.format('%06x:%06x', o, r) end
  end
  for _, o in ipairs({0x108100, 0x108300}) do t[#t + 1] = string.format('%06x:%06x', o, a.r32(o)) end
  return table.concat(t, ' ')
end
S.objs = objs
function S.explore2(a)
  a.wait(899); coin(a, 1); a.wait(85); start(a, 1)
  for i = 1, 60 do
    a.wait(16); if i % 3 == 0 then tap(a, 1, 'A') end
    if i % 4 == 0 then a.log('%s', objs(a)) end
  end
end
-- the select cursor of side p (0/1): the object running 0x0284c0 (docs/COVERAGE.md) with +0x170 == p
local function find_obj(a, routines, side)
  for o = 0x100300, 0x107f00, 0x200 do
    if routines[a.r32(o)] and (side == nil or a.r8(o + 0x170) == side) then return o end
  end
end
S.find_obj = find_obj
local SEL = {[0x0284c0] = true}
-- mode (0 Advanced, 1 Extra) and the pick of character c (grid table 0x0b4452), Ex with START held
function S.select(a, side, mode, picks)
  local p = side + 1
  local o
  a.wait_until(function() o = find_obj(a, SEL, side); return o end, 3000)
  -- mode select: (27623,a5) bit side+4 clear; directions toggle +0xd6 (214)
  while a.r8(0x108000 + 27623) & (1 << (side + 4)) == 0 do
    if a.r16(o + 214) ~= mode then tap(a, p, 'Right', 4); a.wait(8)
    else tap(a, p, 'A', 4); a.wait(8) end
  end
  for k, pk in ipairs(picks) do
    local c, ex, btn = pk[1], pk[2], pk[3] or 'A'
    local row, col
    for r = 0, 4 do
      local rp = a.r32(0x0b4452 + 4 * r)
      for k = 0, 8 do if a.r16(rp + 2 * k) == c then row, col = r, k end end
    end
    assert(row, 'char not in grid')
    -- no cursor any more: the side has its picks (one in single play and SURVIVOR)
    if not a.wait_until(function() o = find_obj(a, SEL, side); return o end, k > 1 and 120 or 3000) then break end
    local guard = 0
    while a.r16(o + 360) ~= row or a.r16(o + 356) ~= col do
      local r, k = a.r16(o + 360), a.r16(o + 356)
      -- row 4 (0x24 0x26 0x25) has only columns 3-5: to it, the column first
      if r ~= row and not (row == 4 and k ~= col) then tap(a, p, r < row and 'Down' or 'Up', 4)
      else tap(a, p, k < col and 'Right' or 'Left', 4) end
      a.wait(6); guard = guard + 1
      if guard >= 60 then a.log('cursor r%d c%d want r%d c%d', r, k, row, col) end
      assert(guard < 80, 'cursor stuck')
    end
    local team = a.r32(o + 198)
    local n0 = a.r8(team + 3)
    for try = 1, 5 do
      if ex then a.set(ST, STN[p], 1); a.wait(4) end
      tap(a, p, btn, 4)
      if ex then a.wait(2); a.set(ST, STN[p], 0) end
      if a.wait_until(function() return a.r8(team + 3) ~= n0 end, 20) then break end
      a.log('side %d pick %02x retry', side, c)
    end
    a.wait(8)
  end
end
local function fighter(a, side) return 0x108100 + 0x200 * side end
S.fighter = fighter
-- pad byte (the game's 0x10da46 format): bit0 up, 1 down, 2 left, 3 right, 4 A, 5 B, 6 C, 7 D
local PADN = {'Up', 'Down', 'Left', 'Right', 'A', 'B', 'C', 'D'}
local function pad(a, p, b)
  for i = 0, 7 do a.set(J[p], 'P' .. p .. ' ' .. PADN[i + 1], (b >> i) & 1) end
end
S.pad = pad
local function lowbit(x) for i = 0, 7 do if x & (1 << i) ~= 0 then return 1 << i end end return 0 end
-- the command list the game's matcher (0x01720e) uses for side s now: (26464/26468,a5) for P1, (26472/26476,a5)
-- for P2, the first when the fighter is right of the other one (0x01719e / 0x0171d6 with 0x016b5e)
local function cmd_table(a, side)
  local f, o = fighter(a, side), fighter(a, 1 - side)
  local own, opp = a.r16(f + 0x18), a.r16(o + 0x18)
  local base = 0x108000 + (side == 0 and 26464 or 26472)
  if own > opp then return a.r32(base), 0 end
  if own < opp then return a.r32(base + 4), 1 end
  if a.r8(f + 49) & 1 ~= 0 then return a.r32(base + 4), 1 end
  return a.r32(base), 0
end
local function cmd_list(a, t)
  local l = {}
  while true do local q = a.r32(t); if q & 0x80000000 ~= 0 then break end; l[#l + 1] = q; t = t + 4 end
  return l
end
S.cmd_table, S.cmd_list = cmd_table, cmd_list
-- the input of command definition q (n, window, hold, n steps of op/value; the step handlers of 0x0172d6 /
-- 0x017312) as {pad byte, raw frames} pairs, using button bit btn where a step accepts several
local function cmd_seq(a, q, btn)
  local n, hold = a.r8(q), a.r16(q + 2)
  if n & 0x80 ~= 0 then return nil end
  local function pickb(vb) if btn and vb & btn ~= 0 then return btn end return lowbit(vb) end
  local function byte(op, v)
    local vd, vb = v & 0x0f, v & 0xf0
    if op == 0 then return v
    elseif op == 4 then if vd ~= 0 then return lowbit(vd) end return pickb(vb)
    elseif op == 8 then return vb
    elseif op == 20 or op == 40 then return vd
    elseif op == 24 then return lowbit(vd)
    elseif op == 28 or op == 44 then return pickb(vb)
    elseif op == 32 then return lowbit(vd) | pickb(vb)
    elseif op == 36 then return vd | pickb(vb)
    end
    return nil
  end
  local out = {}
  local lop, lv = a.r8(q + 4 + 2 * (n - 1)), a.r8(q + 5 + 2 * (n - 1))
  local last = n
  if lop == 12 or lop == 16 then
    out[#out + 1] = {lop == 12 and (lv & 0x0f) or lowbit(lv & 0x0f), hold + 6}
    last = n - 1
  end
  for i = 0, last - 1 do
    local b = byte(a.r8(q + 4 + 2 * i), a.r8(q + 5 + 2 * i))
    if b == nil then return nil end
    out[#out + 1] = {b, (i == last - 1) and 3 or 2}
  end
  out[#out + 1] = {0, 2}
  return out
end
S.cmd_seq = cmd_seq
local function cmd_buttons(a, q)
  -- the single buttons a command accepts (one input per button), or {nil}
  local n = a.r8(q); local bs = 0
  for i = 0, n - 1 do
    local op, v = a.r8(q + 4 + 2 * i), a.r8(q + 5 + 2 * i)
    if op == 4 or op == 28 or op == 44 or op == 32 or op == 36 then if not (op == 4 and v & 0x0f ~= 0) then bs = bs | (v & 0xf0) end end
  end
  local t = {}
  for i = 4, 7 do if bs & (1 << i) ~= 0 then t[#t + 1] = 1 << i end end
  if #t == 0 then t[1] = false end
  return t
end
S.cmd_buttons = cmd_buttons
local function play_seq(a, p, sq)
  for _, st in ipairs(sq) do pad(a, p, st[1]); a.wait(st[2]) end
end
S.play_seq = play_seq
local NEUTRAL = 0x013ac8
local function neutral(a, side) return a.r32(fighter(a, side)) == NEUTRAL end
S.neutral = neutral
function S.cal1(a)
  a.wait(899); coin(a, 1); a.wait(25); coin(a, 2); a.wait(45); start(a, 1); a.wait(14); start(a, 2)
  a.wait(80); tap(a, 1, 'A'); a.wait(20); tap(a, 2, 'A')
  S.select(a, 0, 0, {{0}, {1}, {2}})
  S.select(a, 1, 1, {{0x1b}, {0x1c}, {0x1d}})
  a.wait_until(function() return find_obj(a, {[0x02cfc0] = true}) end, 2000)
  for i = 1, 3 do a.wait(25); tap(a, 1, 'A'); tap(a, 2, 'A') end
  a.wait_until(function() return neutral(a, 0) and neutral(a, 1) end, 3000)
  a.log('fight')
  local t, face = cmd_table(a, 0)
  local l = cmd_list(a, t)
  for idx, q in ipairs(l) do
    for _, b in ipairs(cmd_buttons(a, q)) do
      a.wait_until(function() return neutral(a, 0) end, 300)
      local sq = cmd_seq(a, q, b or nil)
      if sq then
        local f = fighter(a, 0)
        local acts, flags = {}, {}
        local co = coroutine.create(function() play_seq(a, 1, sq) end)
        local seen = {}
        for k = 1, 60 do
          if coroutine.status(co) ~= 'dead' then coroutine.resume(co) end
          local fl = string.format('%02x%02x%02x%02x', a.r8(0x10da4a), a.r8(0x10da4b), a.r8(0x10da4c), a.r8(0x10da4d))
          if fl ~= '00000000' then flags[#flags + 1] = k .. ':' .. fl end
          local ac = string.format('%06x/%x', a.r32(f), a.r16(f + 0x72))
          if not seen[ac] then seen[ac] = true; acts[#acts + 1] = k .. ':' .. ac end
          a.wait(1)
        end
        a.log('cmd %d %06x btn %02x face %d len %d flags %s acts %s pw %d st %d', idx - 1, q, b or 0, face, #sq,
          table.concat(flags, ','), table.concat(acts, ','), a.r16(f + 0xe8), a.r8(f + 0x1e3))
      end
    end
  end
end
-- ---------------------------------------------------------------------------------------------------------
-- All characters in versus (both sides human): docs/COVERAGE.md "vsall".
local TEAM = {0x10a84a, 0x10a85b}          -- team blocks (select 0x0284c0: (198,a4)); +2 mode, +3 picks, +4.. chars
local EXCH = {[0] = true, [3] = true, [4] = true, [5] = true, [6] = true, [7] = true, [8] = true, [0x10] = true,
  [0x15] = true, [0x16] = true, [0x17] = true, [0x1a] = true}   -- 0x0287be: START held picks these (0x24 only on AES)
local FLAGS = {0x10da4a, 0x10da62}          -- matcher flags (0x017342): bit 2*(i&3) of byte i>>2 for command i
local SELR = {[0x0284c0] = true}
local ORDR = {[0x02cfc0] = true}
local function human(a, side) return a.r8(fighter(a, side) + 0x170) & 0x80 == 0 end
local function dirs(a, side)   -- forward and back direction bits of side
  local dx = a.s16(fighter(a, 1 - side) + 0x18) - a.s16(fighter(a, side) + 0x18)
  if dx > 0 or (dx == 0 and a.r8(fighter(a, side) + 49) & 1 ~= 0) then return 8, 4, dx end
  return 4, 8, dx
end
local function in_fight(a)
  for side = 0, 1 do
    local f = fighter(a, side)
    local r = a.r32(f)
    if r < 0x010000 or r > 0x0fffff or a.r16(f + 0x70) > 0x25 then return false end
  end
  return not find_obj(a, SELR) and not find_obj(a, ORDR)
end
S.human, S.dirs, S.in_fight = human, dirs, in_fight
-- one attempt of a command: plays its input and watches the matcher's flag; true if it was recognized
local function try_cmd(a, side, idx, btn)
  local t = cmd_table(a, side)
  local l = cmd_list(a, t)
  local q = l[idx + 1]
  if not q then return false end
  local sq = cmd_seq(a, q, btn or nil)
  if not sq then return false end
  local fl, bit = FLAGS[side + 1] + (idx >> 2), 1 << (2 * (idx & 3))
  local hit = false
  local co = coroutine.create(function() play_seq(a, side + 1, sq) end)
  while coroutine.status(co) ~= 'dead' do
    coroutine.resume(co)
    if a.r8(fl) & bit ~= 0 then hit = true end
    coroutine.yield()
  end
  for _ = 1, 4 do if a.r8(fl) & bit ~= 0 then hit = true end coroutine.yield() end
  return hit
end
local function seq_frames(a, side, sq)   -- sq entries: {byte or function(fwd, back) -> byte, frames}
  for _, st in ipairs(sq) do
    local b = st[1]
    if type(b) == 'function' then local fw, bk = dirs(a, side); b = b(fw, bk) end
    pad(a, side + 1, b); for _ = 1, st[2] do coroutine.yield() end
  end
  pad(a, side + 1, 0)
end
local A_, B_, C_, D_ = 0x10, 0x20, 0x40, 0x80
local function F(x) return function(fw, bk) return fw | x end end
local function Bk(x) return function(fw, bk) return bk | x end end
-- basic controls (not command-table moves): normals, jumps, throws, CD, dodge/rolls, MAX activation, taunt
local BASICS = {
  {'sA', {{A_, 4}, {0, 24}}}, {'sB', {{B_, 4}, {0, 24}}}, {'sC', {{C_, 4}, {0, 30}}}, {'sD', {{D_, 4}, {0, 30}}},
  {'cA', {{2 | A_, 4}, {2, 20}}}, {'cB', {{2 | B_, 4}, {2, 20}}}, {'cC', {{2 | C_, 4}, {2, 26}}}, {'cD', {{2 | D_, 4}, {2, 26}}},
  {'jA', {{F(1), 4}, {F(0), 10}, {A_, 4}, {0, 40}}}, {'jB', {{F(1), 4}, {F(0), 10}, {B_, 4}, {0, 40}}},
  {'jC', {{F(1), 4}, {F(0), 10}, {C_, 4}, {0, 40}}}, {'jD', {{F(1), 4}, {F(0), 10}, {D_, 4}, {0, 40}}},
  {'nj', {{1, 4}, {0, 12}, {C_, 4}, {0, 40}}}, {'bj', {{Bk(1), 4}, {0, 12}, {D_, 4}, {0, 40}}},
  {'hop', {{F(1), 2}, {0, 8}, {B_, 4}, {0, 30}}}, {'jCD', {{F(1), 4}, {0, 12}, {C_ | D_, 4}, {0, 40}}},
  {'CD', {{C_ | D_, 4}, {0, 40}}}, {'AB', {{A_ | B_, 4}, {0, 40}}}, {'ABf', {{F(A_ | B_), 4}, {0, 40}}},
  {'ABb', {{Bk(A_ | B_), 4}, {0, 40}}}, {'walkb', {{Bk(0), 30}, {0, 6}}}, {'crouch', {{2, 20}, {0, 6}}},
}
local THROWS = {{'thC', {{F(C_), 4}, {0, 50}}}, {'thD', {{F(D_), 4}, {0, 50}}}}
local function approach(a, side, near, limit)
  for _ = 1, limit or 60 do
    local fw, bk, dx = dirs(a, side)
    if math.abs(dx) <= near or not neutral(a, side) and a.r32(fighter(a, side)) ~= 0x014258 then break end
    pad(a, side + 1, fw); coroutine.yield()
  end
  pad(a, side + 1, 0)
end
local function wait_neutral(a, side, limit)
  for _ = 1, limit do if neutral(a, side) then return true end coroutine.yield() end
  return false
end
local function guard(a, side, frames)
  -- away from the other side while close (stand guard), crouch guard when far
  for _ = 1, frames do
    local fw, bk, dx = dirs(a, side)
    pad(a, side + 1, math.abs(dx) < 200 and bk or (2 | bk)); coroutine.yield()
  end
  pad(a, side + 1, 0)
end
local function run_par(fns)   -- the programs in parallel, one frame each per api.wait(1), until all are done
  local cos = {}
  for _, f in ipairs(fns) do cos[#cos + 1] = coroutine.create(f) end
  return cos
end
local function item_key(c, ex, mode) return string.format('%02x/%d/%d', c, ex, mode) end
local function cur_item(a, side, items)
  local f = fighter(a, side)
  local c, ex, mode = a.r16(f + 0x70), a.r8(f + 0x1d6) & 1, a.r8(TEAM[side + 1] + 2) & 1
  return items[item_key(c, ex, mode)], c, ex, mode
end
local function make_tasks(a, side, it)
  -- Advanced items: the command-table moves and the basic controls, the DMs only when a stock happens to be there;
  -- Extra items: the DMs (power charged with A+B+C) and the SDM (low life), and Extra's own controls
  it.tasks = {}
  local l = cmd_list(a, (cmd_table(a, side)))
  for idx, q in ipairs(l) do
    local n = a.r8(q)
    if n & 0x80 == 0 and (it.mode == 0 or n >= 6) then
      for _, b in ipairs(cmd_buttons(a, q)) do
        if not (it.mode == 1 and b and b ~= 0x10 and b ~= 0x40 and b ~= 0x20) then
          it.tasks[#it.tasks + 1] = {kind = 'cmd', idx = idx - 1, btn = b, dm = n >= 6, tries = 0}
        end
      end
    end
  end
  local MODEB = {AB = true, ABf = true, ABb = true, CD = true, jCD = true}
  for _, b in ipairs(BASICS) do
    if (it.ex == 0 and it.mode == 0) or (it.mode == 1 and MODEB[b[1]]) then it.tasks[#it.tasks + 1] = {kind = 'basic', name = b[1], sq = b[2], tries = 0} end
  end
  if it.mode == 0 then
    for _, b in ipairs(THROWS) do it.tasks[#it.tasks + 1] = {kind = 'throw', name = b[1], sq = b[2], tries = 0} end
    it.tasks[#it.tasks + 1] = {kind = 'taunt', tries = 0}
  end
  it.tasks[#it.tasks + 1] = {kind = 'sdm', tries = 0}
end
local function pending(it)
  if not it or it.done then return nil end
  if not it.tasks then return true end
  for _, t in ipairs(it.tasks) do if not t.done then return t end end
  return nil
end
-- the next task: the moves without power first, then the desperation moves (DM) when there is power (Advanced:
-- a stock, +0x1e3; Extra: charged with A+B+C just before), then the SDM (Advanced: MAX activation with A+B+C and a
-- DM with a stock left; Extra: a DM with the life +0x138 low); {kind='power'} while waiting for stocks
-- KOF_COV_WAITPOWER=N: in Advanced, up to N 'power' turns per item (specials that fill the gauge) before a DM or
-- SDM without its stocks is skipped (default 0: skipped at once)
local function wait_power(it)
  local n = tonumber(os.getenv('KOF_COV_WAITPOWER') or '0')
  it.npw = (it.npw or 0) + 1
  return it.npw <= n
end
local function next_task(a, side, it)
  local f = fighter(a, side)
  local mode = a.r8(TEAM[side + 1] + 2) & 1
  local stock, life = a.r8(f + 0x1e3), a.s16(f + 0x138)
  for _, t in ipairs(it.tasks) do if not t.done and t.kind ~= 'sdm' and not t.dm then return t end end
  for _, t in ipairs(it.tasks) do
    if not t.done and t.dm then
      if mode == 1 or stock >= 1 then return t end
      if wait_power(it) then return {kind = 'power'} end
      t.done = true; t.skipped = true
    end
  end
  for _, t in ipairs(it.tasks) do
    if not t.done and t.kind == 'sdm' then
      if mode == 0 then
        if stock >= 2 then return t end
        if wait_power(it) then return {kind = 'power'} end
        t.done = true; t.skipped = true; return {kind = 'none'}
      end
      if life <= 0x18 then it.want_damage = nil; return t end
      it.want_damage = true
      it.ndmg = (it.ndmg or 0) + 1
      if it.ndmg > 400 then t.done = true; t.skipped = true; it.want_damage = nil end
      return {kind = 'none'}
    end
  end
  return nil
end
local function finish_item(a, it, log)
  if it.done or pending(it) then return end
  it.done = true; it.done_frame = a.frame()
  local nf, ns = 0, 0
  for _, u in ipairs(it.tasks) do if u.failed then nf = nf + 1 end if u.skipped then ns = ns + 1 end end
  log('done %s tasks=%d failed=%d skipped=%d', it.key, #it.tasks, nf, ns)
end
-- one action of side for item it; returns when done (the round may have ended meanwhile)
local function act(a, side, it, log)
  local f = fighter(a, side)
  -- both sides at rest first (the other side guards meanwhile): no trades
  for _ = 1, 240 do if neutral(a, side) and neutral(a, 1 - side) then break end coroutine.yield() end
  if not neutral(a, side) then return end
  if not it.tasks then make_tasks(a, side, it) end
  local t = next_task(a, side, it)
  if t == nil then finish_item(a, it, log) return end
  local mode = a.r8(TEAM[side + 1] + 2) & 1
  if os.getenv('KOF_COV_DEBUG') then
    local left = 0 for _, u in ipairs(it.tasks) do if not u.done then left = left + 1 end end
    log('act side %d %s %s %s btn %s left %d', side, it.key, t.kind, tostring(t.idx or t.name), tostring(t.btn), left)
  end
  if t.kind == 'none' then coroutine.yield() return end
  if t.kind == 'power' then
    -- the specials again, in turn (they fill the power gauge), close to the other side
    local sp = {}
    for _, u in ipairs(it.tasks) do if u.kind == 'cmd' and not u.dm and u.idx >= 3 then sp[#sp + 1] = u end end
    it.pw = ((it.pw or 0) % math.max(#sp, 1)) + 1
    approach(a, side, 90, 40)
    if sp[it.pw] then try_cmd(a, side, sp[it.pw].idx, sp[it.pw].btn) else seq_frames(a, side, {{C_, 4}, {0, 20}}) end
    return
  end
  t.tries = t.tries + 1
  if t.kind == 'cmd' then
    if t.dm and mode == 1 then seq_frames(a, side, {{A_ | B_ | C_, 150}}); wait_neutral(a, side, 60) end
    local ok = try_cmd(a, side, t.idx, t.btn)
    if ok then t.done = true elseif t.tries >= 3 then t.done = true; t.failed = true end
  elseif t.kind == 'throw' then
    approach(a, side, 40, 90); seq_frames(a, side, t.sq); t.done = true
  elseif t.kind == 'sdm' then
    local dmt
    for _, u in ipairs(it.tasks) do if u.kind == 'cmd' and u.dm then dmt = u end end
    if dmt then
      if mode == 0 then seq_frames(a, side, {{A_ | B_ | C_, 4}, {0, 2}}) else seq_frames(a, side, {{A_ | B_ | C_, 150}}) end
      wait_neutral(a, side, 120)
      try_cmd(a, side, dmt.idx, dmt.btn)
    end
    t.done = true
  elseif t.kind == 'taunt' then
    a.set(ST, STN[side + 1], 1); for _ = 1, 4 do coroutine.yield() end; a.set(ST, STN[side + 1], 0)
    for _ = 1, 50 do coroutine.yield() end; t.done = true
  else
    seq_frames(a, side, t.sq); t.done = true
  end
  finish_item(a, it, log)
end
-- kill mode: close in and hit. KOF_COV_ATTACK: 'heavy' (default: crouching C and D), 'light' (crouching B three
-- times, then a step back), 'jump' (a forward jump with D, then crouching B twice), 'none' (no input: P1 loses)
local function attack(a, side)
  if not wait_neutral(a, side, 120) then return end
  local k = os.getenv('KOF_COV_ATTACK') or 'heavy'
  if k == 'none' then a.wait(30); return end
  if k == 'light' then
    approach(a, side, 60, 60)
    seq_frames(a, side, {{2 | B_, 3}, {2, 8}, {2 | B_, 3}, {2, 8}, {2 | B_, 3}, {2, 8}, {Bk(0), 10}})
  elseif k == 'jump' then
    approach(a, side, 160, 60)
    seq_frames(a, side, {{F(1), 4}, {F(0), 14}, {D_, 4}, {0, 20}, {2 | B_, 3}, {2, 8}, {2 | B_, 3}, {2, 10}})
  else
    approach(a, side, 70, 60)
    seq_frames(a, side, {{2 | C_, 4}, {2, 16}, {2 | D_, 4}, {2, 18}})
  end
end
function S.vsall(a)
  local items, order = {}, {}
  local nextra = tonumber(os.getenv('KOF_COV_EXTRA') or '6')
  for mode = 0, 1 do
    for c = 0, (mode == 0 and 0x25 or nextra - 1) do
      for ex = 0, ((EXCH[c] and mode == 0) and 1 or 0) do
        local it = {c = c, ex = ex, mode = mode, key = item_key(c, ex, mode)}
        items[it.key] = it; order[#order + 1] = it
      end
    end
  end
  local limit = tonumber(os.getenv('KOF_COV_LIMIT') or '0')
  if limit > 0 then for k = limit + 1, #order do order[k].done = true end end
  -- KOF_COV_ONLY: only these items (keys 'cc/ex/mode', comma separated; KOF_COV_EXTRA=38 for any in Extra)
  if os.getenv('KOF_COV_ONLY') then
    local only = {}
    for k in os.getenv('KOF_COV_ONLY'):gmatch('[^,]+') do only[k] = true end
    for _, it in ipairs(order) do if not only[it.key] then it.done = true end end
  end
  local function log(...) a.log(...) end
  local function picks_for(side)
    local mode, picks, used = nil, {}, {}
    for _, it in ipairs(order) do
      if not it.done and not it.assigned then
        if mode == nil then mode = it.mode end
        if it.mode == mode and not used[it.c] and #picks < 3 then picks[#picks + 1] = it; used[it.c] = true end
      end
    end
    mode = mode or 0
    for _, it in ipairs(order) do   -- fillers: done characters
      if #picks >= 3 then break end
      if it.mode == mode and it.ex == 0 and not used[it.c] then picks[#picks + 1] = it; used[it.c] = true end
    end
    for _, it in ipairs(picks) do it.assigned = true end
    return mode, picks
  end
  local idle = 0
  local nextst = 0
  local turn
  local snapwin
  if os.getenv('KOF_COV_SNAPWIN') then local x, y, z = os.getenv('KOF_COV_SNAPWIN'):match('(%d+):(%d+):(%d+)'); snapwin = {tonumber(x), tonumber(y), tonumber(z)} end
  while true do
    if a.frame() >= nextst then
      nextst = a.frame() + (tonumber(os.getenv('KOF_COV_STATUS') or '0') > 0 and tonumber(os.getenv('KOF_COV_STATUS')) or 1e9)
      local f1, f2 = fighter(a, 0), fighter(a, 1)
      log('status fight=%s %06x c%02x h%d st%d | %06x c%02x h%d st%d timer %02x sel=%s ord=%s', tostring(in_fight(a)),
        a.r32(f1), a.r16(f1 + 0x70), a.s16(f1 + 0x138), a.r8(f1 + 0x1e3), a.r32(f2), a.r16(f2 + 0x70), a.s16(f2 + 0x138),
        a.r8(f2 + 0x1e3), a.r8(0x10a83a), tostring((find_obj(a, SELR))), tostring((find_obj(a, ORDR))))
      a.snap('st')
    end
    local left = 0
    for _, it in ipairs(order) do if not it.done then left = left + 1 end end
    if left == 0 then log('all done'); break end
    if in_fight(a) then
      idle = 0
      local it = {}, nil
      local work = {}
      for side = 0, 1 do
        it[side] = human(a, side) and cur_item(a, side, items) or nil
        if it[side] and it[side].tasks then finish_item(a, it[side], log) end
        work[side] = pending(it[side]) ~= nil
      end
      local cos
      local wd
      for side = 0, 1 do if it[side] and it[side].want_damage and human(a, 1 - side) then wd = side end end
      if wd ~= nil and a.s16(fighter(a, wd) + 0x138) > 0x18 then
        cos = run_par({function() attack(a, 1 - wd) end})
      elseif work[0] or work[1] then
        -- one action at a time, the sides in turn; the other side guards
        local actor
        if work[0] and work[1] then turn = 1 - (turn or 1); actor = turn else actor = work[0] and 0 or 1 end
        cos = run_par({function() act(a, actor, it[actor], log) end,
                       function() if human(a, 1 - actor) then guard(a, 1 - actor, 100000) end end})
      else
        -- nobody has work: the character that finished first is knocked out by the other
        local v = 0
        if it[0] and it[1] and (it[1].done_frame or 0) < (it[0].done_frame or 0) then v = 1 end
        if not it[v] then v = 1 - v end
        cos = run_par({function() attack(a, 1 - v) end})
      end
      local nloop = 0
      while coroutine.status(cos[1]) ~= 'dead' do
        nloop = nloop + 1
        if snapwin and a.frame() >= snapwin[1] and a.frame() <= snapwin[2] and a.frame() % snapwin[3] == 0 then
          a.snap('w'); log('w h%d h%d %06x %06x pads %02x %02x', a.s16(0x108238), a.s16(0x108438), a.r32(0x108100), a.r32(0x108300), a.r8(0x10da46), a.r8(0x10da5e))
        end
        for _, co in ipairs(cos) do if coroutine.status(co) ~= 'dead' then local ok, e = coroutine.resume(co); assert(ok, e) end end
        a.wait(1)
        if not in_fight(a) then break end
      end
      if os.getenv('KOF_COV_DEBUG') then log('loop %d %s', nloop, coroutine.status(cos[1])) end
      pad(a, 1, 0); pad(a, 2, 0)
    else
      local did = false
      for side = 0, 1 do
        local o = find_obj(a, SELR, side)
        if o and a.r8(TEAM[side + 1] + 3) < 3 then
          local mode, picks = picks_for(side)
          local pl = {}
          for k = a.r8(TEAM[side + 1] + 3) + 1, 3 do local pk = picks[k] or picks[1]; pl[#pl + 1] = {pk.c, pk.ex == 1} end
          log('select side %d mode %d: %s', side, mode, (function() local t = {} for _, x in ipairs(picks) do t[#t + 1] = x.key end return table.concat(t, ' ') end)())
          S.select(a, side, mode, pl)
          did = true
        end
      end
      if not did then
        if find_obj(a, ORDR) then tap(a, 1, 'A'); tap(a, 2, 'A'); a.wait(10)
        else
          idle = idle + 1
          if idle % 4 == 0 then coin(a, 1); coin(a, 2); start(a, 1); a.wait(10); start(a, 2) end
          tap(a, 1, 'A'); tap(a, 2, 'A'); a.wait(20)
        end
      end
      -- release the assignment of characters not on a team any more
      if find_obj(a, SELR) == nil and not in_fight(a) then
        for _, it in ipairs(order) do it.assigned = nil end
      end
    end
  end
end
-- The console (AES) MODE SELECT menu (the BIOS in console mode: KOF_BIOS=unibios40 with its region menu in
-- KOF_COV_SCRIPT): the main task 0x011ee4 (0x108500), cursor (210,a4) = 0x1085d2, 0x012040 writes the mode from
-- table 0x011fac. spec "N" or "N+": cursor N (0 TEAM PLAY ... 4 SURVIVOR), "+": C held, then A and START in the
-- same frame (0x0139ae sets bit 0 of (27634,a5): held A+C, A new, with the cursor on 4).
function S.aesmode(a, spec)
  local want, secret = tonumber(spec:match('^%d+')), spec:sub(-1) == '+'
  assert(a.wait_until(function() return a.r32(0x108500) == 0x011ee4 end, 6000), 'no MODE SELECT')
  local guard = 0
  while a.r8(0x1085d2) ~= want do
    tap(a, 1, 'Down', 4); a.wait(8); guard = guard + 1
    if guard >= 20 then a.log('mode cursor %02x task %06x', a.r8(0x1085d2), a.r32(0x108500)) end
    assert(guard < 30, 'mode cursor')
  end
  if secret then
    a.set(J[1], 'P1 C', 1); a.wait(10)
    a.set(J[1], 'P1 A', 1); a.set(ST, STN[1], 1); a.wait(6)
    a.set(J[1], 'P1 A', 0); a.set(ST, STN[1], 0); a.set(J[1], 'P1 C', 0)
  else tap(a, 1, 'A', 4) end
  a.wait(30)
  a.log('aes mode %02x flags %02x', a.r8(0x10a849), a.r8(0x108000 + 27634))
end
-- ---------------------------------------------------------------------------------------------------------
-- Arcade (1P against the computer, docs/COVERAGE.md "arcade"): KOF_COV_TEAM (hex characters, '+' = Ex) in
-- KOF_COV_MODE (0 Advanced, 1 Extra); the team does its moves, then fights; on a loss it continues (coin and
-- START). Logs a phase line at each fight (opponent) and each screen change for the phase report.
function S.arcade(a)
  -- KOF_COV_SCRIPT first (S.script: e.g. the soft DIPs in the test mode), KOF_COV_NOTASKS: fight only
  if os.getenv('KOF_COV_SCRIPT') then S.script(a) end
  if os.getenv('KOF_COV_AESMODE') then S.aesmode(a, os.getenv('KOF_COV_AESMODE')) end
  local mode = tonumber(os.getenv('KOF_COV_MODE') or '0')
  local picks, keys = {}, {}
  for x in (os.getenv('KOF_COV_TEAM') or '00,01,02'):gmatch('[^,]+') do
    local ex = x:sub(-1) == '+'
    picks[#picks + 1] = {tonumber(ex and x:sub(1, -2) or x, 16), ex}
  end
  local items = {}
  local function log(...) a.log(...) end
  local phase, idle, nextst = nil, 0, 0
  local function setphase(n) if n ~= phase then phase = n; log('phase %s', n) end end
  local lost, lost_at, gameover = false, nil, false   -- P1 down (since lost_at): the continue screen next
  -- KOF_COV_FREEPLAY (the board's Free Play DIP on, tools/cov_run.sh KOF_DSW=bf): START with no coin
  local function credit1() if not os.getenv('KOF_COV_FREEPLAY') then coin(a, 1) end start(a, 1) end
  -- KOF_COV_CHALLENGER=N:TEAM (as KOF_COV_TEAM, in KOF_COV_MODE): 600 frames into the Nth fight against the CPU, P2
  -- puts a coin in and presses START (HERE COMES A CHALLENGER), picks TEAM and then does nothing
  local ch_n, ch_team = (os.getenv('KOF_COV_CHALLENGER') or ''):match('^(%d+):(.+)$')
  local ch_picks, nfight, ch_done = {}, 0, false
  for x in (ch_team or ''):gmatch('[^,]+') do
    local ex = x:sub(-1) == '+'
    ch_picks[#ch_picks + 1] = {tonumber(ex and x:sub(1, -2) or x, 16), ex}
  end
  while true do
    if a.frame() >= nextst then
      nextst = a.frame() + (tonumber(os.getenv('KOF_COV_STATUS') or '0') > 0 and tonumber(os.getenv('KOF_COV_STATUS')) or 1e9)
      log('status h%d h%d c%02x c%02x timer %02x %06x %06x', a.s16(0x108238), a.s16(0x108438), a.r16(0x108170), a.r16(0x108370),
        a.r8(0x10a83a), a.r32(0x108100), a.r32(0x108300))
      a.snap('st')
    end
    if in_fight(a) then
      idle = 0
      local f2 = fighter(a, 1)
      -- P1 down (a double KO with the last member loses too), or the time out with no more life than P2
      local h1, h2 = a.s16(fighter(a, 0) + 0x138), a.s16(f2 + 0x138)
      lost = h1 <= 0 or (a.r8(0x10a83a) == 0 and h1 <= h2)
      if not lost then lost_at = nil end
      if lost and not lost_at then lost_at = a.frame() end
      if lost and a.frame() - lost_at > 240 then
        -- the continue screen comes with the fighters still there: coin and START (any button runs the count down);
        -- with KOF_COV_GAMEOVER, the first time (every time with KOF_COV_GAMEOVER=all) no input until the game over
        setphase('continue')
        if os.getenv('KOF_COV_GAMEOVER') and (not gameover or os.getenv('KOF_COV_GAMEOVER') == 'all') then
          log('waiting out the continue'); a.wait(3000); gameover = true
        else credit1(); a.wait(30); tap(a, 1, 'A') end   -- A: stops the bonus roulette
        goto next
      end
      if lost then a.wait(1); goto next end
      local ph = string.format('fight vs %02x%s', a.r16(f2 + 0x70), human(a, 1) and ' (human)' or '')
      if ph ~= phase and not human(a, 1) then nfight = nfight + 1 end
      setphase(ph)
      if ch_n and not ch_done and nfight >= tonumber(ch_n) then
        a.wait(600); log('challenger'); coin(a, 2); start(a, 2); ch_done = true; goto next
      end
      local it, c, ex, m = cur_item(a, 0, items)
      if not it then it = {c = c, ex = ex, mode = m, key = item_key(c, ex, m)}; items[it.key] = it end
      if it.tasks then finish_item(a, it, log) end
      local co
      if pending(it) ~= nil and not os.getenv('KOF_COV_NOTASKS') then co = coroutine.create(function() act(a, 0, it, log) end)
      elseif a.s16(fighter(a, 0) + 0x138) > a.s16(f2 + 0x138) then
        co = coroutine.create(function() guard(a, 0, 30) end)   -- ahead on life: guard until the time runs out
      else co = coroutine.create(function() attack(a, 0) end) end
      while coroutine.status(co) ~= 'dead' do
        local ok, e = coroutine.resume(co); assert(ok, e)
        a.wait(1)
        if not in_fight(a) then break end
      end
      pad(a, 1, 0)
    else
      local o = find_obj(a, SELR, 0)
      if ch_done and find_obj(a, SELR, 1) and a.r8(TEAM[2] + 3) < 3 then
        setphase('select P2')
        local pl = {}
        for k = a.r8(TEAM[2] + 3) + 1, 3 do pl[#pl + 1] = ch_picks[k] end
        S.select(a, 1, mode, pl)
      elseif o and a.r8(TEAM[1] + 3) < 3 then
        setphase('select')
        lost = false
        local pl = {}
        for k = a.r8(TEAM[1] + 3) + 1, 3 do pl[#pl + 1] = picks[k] end
        S.select(a, 0, mode, pl)
      elseif find_obj(a, ORDR) then setphase('order'); tap(a, 1, 'A'); if ch_done then tap(a, 2, 'A') end; a.wait(10)
      elseif os.getenv('KOF_COV_AESMODE') and a.r32(0x108500) == 0x011ee4 then   -- back at MODE SELECT: the same mode
        setphase('mode'); S.aesmode(a, os.getenv('KOF_COV_AESMODE'))
      else
        setphase('other')
        if os.getenv('KOF_COV_SNAPOTHER') then a.snap('o') end
        idle = idle + 1
        if lost and (gameover or not os.getenv('KOF_COV_GAMEOVER')) and os.getenv('KOF_COV_GAMEOVER') ~= 'all' then
          credit1(); a.wait(30); tap(a, 1, 'A')   -- the continue screen without the fighters
        else
          if idle % 4 == 0 then credit1() end
          tap(a, 1, 'A'); a.wait(20)
        end
      end
    end
    ::next::
  end
end
-- ---------------------------------------------------------------------------------------------------------
-- Two players (docs/COVERAGE.md "vs2p"): P1 (KOF_COV_TEAM in KOF_COV_MODE) plays the CPU; 600 frames into the first
-- fight P2 puts a coin in and presses START (HERE COMES A CHALLENGER) and picks KOF_COV_TEAM2 (KOF_COV_MODE2). In the
-- odd versus P2 does its moves (the command tables' specials, DMs and basics with A-D, as vsall) and P1 attacks, in
-- the even ones the other way round; the winner goes on against the CPU and, 600 frames into that fight, the loser
-- comes back in with a coin and START for the next versus; KOF_COV_VERSUS versus (default 3), then 1200 frames of
-- the next fight against the CPU and the end.
-- A human side that loses to the CPU continues (coin, START, A). KOF_COV_FREEPLAY (the board's Free Play DIP on,
-- tools/cov_run.sh KOF_DSW=bf): START with no coin, everywhere. KOF_COV_ATTRACT=N: no input before frame N (the
-- attract).
local function team_picks(s)
  local t = {}
  for x in s:gmatch('[^,]+') do
    local ex = x:sub(-1) == '+'
    t[#t + 1] = {tonumber(ex and x:sub(1, -2) or x, 16), ex}
  end
  return t
end
function S.vs2p(a)
  if os.getenv('KOF_COV_SCRIPT') then S.script(a) end
  local fp = os.getenv('KOF_COV_FREEPLAY')
  local function join(p) if not fp then coin(a, p) end start(a, p) end
  if os.getenv('KOF_COV_ATTRACT') then a.wait(tonumber(os.getenv('KOF_COV_ATTRACT')) - a.frame()); a.log('attract end') end
  local picks = {team_picks(os.getenv('KOF_COV_TEAM') or '00,01,02'), team_picks(os.getenv('KOF_COV_TEAM2') or '1e,1f,20')}
  local modes = {tonumber(os.getenv('KOF_COV_MODE') or '0'), tonumber(os.getenv('KOF_COV_MODE2') or '0')}
  local nvs_max = tonumber(os.getenv('KOF_COV_VERSUS') or '3')
  local items = {{}, {}}
  local log = a.log
  local phase, idle, nvs = nil, 0, 0
  local joined = {false, false}
  local join_next, armed, cpu_since, lost_at = 2, 0, nil, nil
  local function setphase(n) if n ~= phase then phase = n; log('phase %s', n) return true end end
  local function item(side)
    local it, c, ex, m = cur_item(a, side, items[side + 1])
    if not it then it = {c = c, ex = ex, mode = m, key = item_key(c, ex, m)}; items[side + 1][it.key] = it end
    if it.tasks then finish_item(a, it, log) end
    return it
  end
  local nextst = 0
  while true do
    if a.frame() >= nextst then
      nextst = a.frame() + (tonumber(os.getenv('KOF_COV_STATUS') or '0') > 0 and tonumber(os.getenv('KOF_COV_STATUS')) or 1e9)
      log('status h%d h%d c%02x c%02x timer %02x %06x %06x', a.s16(0x108238), a.s16(0x108438), a.r16(0x108170), a.r16(0x108370),
        a.r8(0x10a83a), a.r32(0x108100), a.r32(0x108300))
      a.snap('st')
    end
    if in_fight(a) then
      idle = 0
      local hu = {human(a, 0), human(a, 1)}
      -- a versus: both sides human and both team blocks with their own picks (the challenger's entry, and the next
      -- fight against the CPU after a versus, flag both fighters human before that)
      local function own(side)
        for k, pk in ipairs(picks[side + 1]) do if a.r8(TEAM[side + 1] + 3 + k) ~= pk[1] then return false end end
        return true
      end
      if hu[1] and hu[2] and not (own(0) and own(1) and (phase == 'order' or phase == 'versus ' .. nvs)) then a.wait(1)
      elseif hu[1] and hu[2] then
        if phase ~= 'versus ' .. nvs then nvs = nvs + 1; setphase('versus ' .. nvs) end
        lost_at = nil
        local ts = nvs % 2 == 1 and 1 or 0   -- the side doing its moves: P2 in odd versus, P1 in even ones
        local it = item(ts)
        local mv = pending(it) ~= nil and function() act(a, ts, it, log) end or function() attack(a, ts) end
        local cos = run_par({mv, function() attack(a, 1 - ts) end})
        while true do
          local any = false
          for _, co in ipairs(cos) do
            if coroutine.status(co) ~= 'dead' then local ok, e = coroutine.resume(co); assert(ok, e); any = true end
          end
          if not any then break end
          a.wait(1)
          if not in_fight(a) then break end
        end
        pad(a, 1, 0); pad(a, 2, 0)
      elseif hu[1] or hu[2] then
        local h = hu[1] and 0 or 1
        local fh, fc = fighter(a, h), fighter(a, 1 - h)
        if setphase(string.format('P%d vs %02x', h + 1, a.r16(fc + 0x70))) then cpu_since = a.frame() end
        if nvs > armed then armed = nvs; join_next = 2 - h end   -- after a versus: its loser next
        if nvs >= nvs_max and a.frame() - cpu_since >= 1200 then log('end'); a.finish() end
        if join_next and nvs < nvs_max and a.frame() - cpu_since >= 600 then
          log('challenger P%d', join_next); join(join_next); joined[join_next] = true
          join_next = nil; goto next
        end
        local h1, h2 = a.s16(fh + 0x138), a.s16(fc + 0x138)
        local lost = h1 <= 0 or (a.r8(0x10a83a) == 0 and h1 <= h2)
        if not lost then lost_at = nil elseif not lost_at then lost_at = a.frame() end
        if lost and a.frame() - lost_at > 240 then
          setphase('continue P' .. (h + 1)); join(h + 1); a.wait(30); tap(a, h + 1, 'A'); goto next
        end
        if lost then a.wait(1); goto next end
        local co = h1 > h2 and coroutine.create(function() guard(a, h, 30) end) or coroutine.create(function() attack(a, h) end)
        while coroutine.status(co) ~= 'dead' do
          local ok, e = coroutine.resume(co); assert(ok, e)
          a.wait(1)
          if not in_fight(a) then break end
        end
        pad(a, h + 1, 0)
      else a.wait(1) end
    else
      local did = false
      for s = 1, 2 do
        if not did and (joined[s] or s == 1) and find_obj(a, SELR, s - 1) and a.r8(TEAM[s] + 3) < 3 then
          setphase('select P' .. s); joined[s] = true
          local pl = {}
          for k = a.r8(TEAM[s] + 3) + 1, 3 do pl[#pl + 1] = picks[s][k] end
          S.select(a, s - 1, modes[s], pl); did = true
        end
      end
      if not did then
        if find_obj(a, ORDR) then
          setphase('order'); for s = 1, 2 do if joined[s] then tap(a, s, 'A') end end; a.wait(10)
        else
          setphase('other'); idle = idle + 1
          if not joined[1] and idle % 4 == 0 then join(1) end
          for s = 1, 2 do if joined[s] or s == 1 then tap(a, s, 'A') end end
          a.wait(20)
        end
      end
    end
    ::next::
  end
end
function S.vs1(a)
  a.wait(899); coin(a, 1); a.wait(25); coin(a, 2); a.wait(45); start(a, 1); a.wait(14); start(a, 2)
  a.wait(80); tap(a, 1, 'A'); a.wait(20); tap(a, 2, 'A')
  local co1 = coroutine.create(function() end)
  S.select(a, 0, 0, {{0}, {1}, {2}})
  S.select(a, 1, 1, {{0x1b}, {0x1c}, {0x1d}})
  a.log('selected')
  local ORD = {[0x02cfc0] = true}
  a.wait_until(function() return find_obj(a, ORD) end, 2000)
  for i = 1, 3 do a.wait(25); tap(a, 1, 'A'); tap(a, 2, 'A') end
  for i = 1, 400 do
    a.wait(5)
    local t = {}
    for side = 0, 1 do
      local f = fighter(a, side)
      t[#t + 1] = string.format('%06x c%02x a%04x/%04x/%04x h%d p%d s%d', a.r32(f), a.r16(f + 0x70), a.r16(f + 0x72), a.r16(f + 0x76), a.r16(f + 0x78), a.s16(f + 0x138), a.r16(f + 0xe8), a.r8(f + 0x1e3))
    end
    a.log('%02x %s | %s', a.r8(0x10a83a), t[1], t[2])
    if i == 100 then tap(a, 1, 'Right', 30) end
    if i == 110 then tap(a, 1, 'Down', 20) end
    if i == 120 then tap(a, 1, 'Up', 4) end
    if i == 130 then tap(a, 1, 'A', 4) end
    if i == 140 then tap(a, 1, 'Left', 20) end
  end
end
-- ---------------------------------------------------------------------------------------------------------
-- A fixed input script (menus: the BIOS test mode and its soft DIP settings, docs/COVERAGE.md "service"):
-- KOF_COV_SCRIPT, tokens separated by spaces: wN wait N frames; U D L R A B C X (P1 up ... D button), 2U ... for P2;
-- T the test button (held 8 frames); S / S2 START; $ / $2 coin; snN a snapshot every N frames from here (0: off);
-- +X / -X press / release X (a button or S) with no wait (+A +B +C w200 -A -B -C: A+B+C held from power-on, the
-- Universe BIOS menu).
function S.script(a)
  local names = {U = 'Up', D = 'Down', L = 'Left', R = 'Right', A = 'A', B = 'B', C = 'C', X = 'D'}
  local every = 0
  local function w(n) for _ = 1, n do a.wait(1); if every > 0 and a.frame() % every == 0 then a.snap('s') end end end
  for tok in (os.getenv('KOF_COV_SCRIPT') or ''):gmatch('%S+') do
    local p = 1
    if tok:sub(1, 1) == '2' and #tok > 1 then p = 2; tok = tok:sub(2) end
    local hold = tok:match('^[+-]') and #tok > 1
    if hold then
      local v, k = tok:sub(1, 1) == '+' and 1 or 0, tok:sub(2)
      if k == 'S' then a.set(ST, STN[p], v) else a.set(J[p], 'P' .. p .. ' ' .. assert(names[k], tok), v) end
    elseif tok:match('^w%d+$') then w(tonumber(tok:sub(2)))
    elseif tok:match('^sn%d+$') then every = tonumber(tok:sub(3))
    elseif tok == 'T' then a.set(':TEST', 'Service Mode', 1); w(8); a.set(':TEST', 'Service Mode', 0); w(12)
    elseif tok == 'S' then a.set(ST, STN[p], 1); w(6); a.set(ST, STN[p], 0); w(10)
    elseif tok == '$' then a.set(CO, 'Coin ' .. p, 1); w(15); a.set(CO, 'Coin ' .. p, 0); w(10)
    elseif names[tok] then a.set(J[p], 'P' .. p .. ' ' .. names[tok], 1); w(4); a.set(J[p], 'P' .. p .. ' ' .. names[tok], 0); w(12)
    else error('script token ' .. tok) end
  end
  a.log('script end')
end
return S
