-- Pulstar scenarios for tools/mame/cov_drive.lua (KOF_SCEN_FILE=cov_scen_pulstar.lua, KOF_GAME=pulstar with
-- tools/cov_run.sh). A scenario is only the test stimulus: it decides the inputs, which cov_drive.lua records in
-- inputs.txt; the captures and traces replayed from that file are what counts (docs/COVERAGE.md,
-- docs/PULSTAR_ROM.md). Times here are frame counts of the stimulus, not of the game.
local S = {}
local J1, ST = ':edge:joy:JOY1', ':edge:joy:START'
local function hold(a, p, f, n) a.set(p, f, 1); a.wait(n); a.set(p, f, 0) end
S.hold = hold

-- no input at all: power-on, BIOS, attract (with KOF_SNAP_DIR, a snapshot every 60 frames)
function S.idle(a)
  while true do
    if a.frame() % (tonumber(os.getenv('PUL_SNAP_EVERY') or '60')) == 0 then a.snap('idle') end
    a.wait(1)
  end
end

-- exploration (development): START at PUL_START, then shots tapped on A, a charge every 300 frames (A held 120
-- frames), slow up/down sweeps; a snapshot every PUL_SNAP_EVERY frames
function S.probe(a)
  local every = tonumber(os.getenv('PUL_SNAP_EVERY') or '30')
  local t0 = tonumber(os.getenv('PUL_START') or '2400')
  local function tick() if a.frame() % every == 0 then a.snap('probe') end a.wait(1) end
  while a.frame() < t0 do tick() end
  a.set(ST, '1 Player Start', 1); for _ = 1, 6 do tick() end; a.set(ST, '1 Player Start', 0)
  local k = 0
  while true do
    k = k + 1
    local ph = k % 300
    if ph < 120 then a.set(J1, 'P1 A', 1) else a.set(J1, 'P1 A', (ph // 4) % 2) end
    local sw = (k // 90) % 4
    a.set(J1, 'P1 Up', sw == 0 and 1 or 0); a.set(J1, 'P1 Down', sw == 2 and 1 or 0)
    if (k // 600) % 7 == 3 and k % 600 < 8 then a.set(ST, '1 Player Start', 1) else a.set(ST, '1 Player Start', 0) end
    tick()
  end
end

-- one player game: START (Free Play) at PUL_START, A after PUL_SELECT_WAIT frames (ends the how-to-play screen),
-- A again 156 frames later on the stage select (its first entry, STAGE 1, the cursor untouched),
-- then shots tapped on A with a charge (A held 120 frames) every 300 frames and up/down sweeps; START tapped every
-- 120 frames (the continue screen); stops at the frame limit of tools/cov_run.sh. Snapshots every PUL_SNAP_EVERY.
function S.play1(a)
  local every = tonumber(os.getenv('PUL_SNAP_EVERY') or '60')
  local t0 = tonumber(os.getenv('PUL_START') or '2400')
  -- PUL_RAMLOG=FILE (development): the work RAM every 10 frames from frame 3000, prefixed by the frame number
  local rl = os.getenv('PUL_RAMLOG') and assert(io.open(os.getenv('PUL_RAMLOG'), 'wb'))
  local function tick(n) for _ = 1, (n or 1) do
    if a.frame() % every == 0 then a.snap('play') end
    if rl and a.frame() >= 3000 and a.frame() % 10 == 0 then
      local t = {string.pack('>I4', a.frame())}
      for ad = 0x100000, 0x10fffc, 4 do t[#t + 1] = string.pack('>I4', a.r32(ad)) end
      rl:write(table.concat(t)); rl:flush()
    end
    a.wait(1) end end
  while a.frame() < t0 do tick() end
  a.set(ST, '1 Player Start', 1); tick(6); a.set(ST, '1 Player Start', 0)
  tick(tonumber(os.getenv('PUL_SELECT_WAIT') or '300'))
  -- A ends the how-to-play screen; A again on the stage select takes its first entry (STAGE 1)
  a.set(J1, 'P1 A', 1); tick(6); a.set(J1, 'P1 A', 0); tick(150)
  a.set(J1, 'P1 A', 1); tick(6); a.set(J1, 'P1 A', 0); tick(60)
  local k = 0
  while true do
    k = k + 1
    local ph = k % 300
    if ph < 120 then a.set(J1, 'P1 A', 1) else a.set(J1, 'P1 A', (ph // 4) % 2) end
    local sw = (k // 70) % 6
    a.set(J1, 'P1 Up', (sw == 0 or sw == 1) and 1 or 0); a.set(J1, 'P1 Down', (sw == 3 or sw == 4) and 1 or 0)
    a.set(ST, '1 Player Start', (k % 120 < 6) and 1 or 0)
    tick()
  end
end

-- exploration (development): START at PUL_START, nothing else
function S.start_only(a)
  local t0 = tonumber(os.getenv('PUL_START') or '2400')
  while a.frame() < t0 do a.wait(1) end
  a.set(ST, '1 Player Start', 1); a.wait(6); a.set(ST, '1 Player Start', 0)
  while true do a.wait(1) end
end

-- the opening of tools/mame/pul_search.lua alone (START at 2400, A at 2856 ends the how-to-play screen, A at 3012
-- takes STAGE 1), then no input; logs every change of the game state word 0x101320
function S.opening(a)
  local last = -1
  local function tick()
    local v = a.r16(0x101320)
    if v ~= last then a.log('0x101320 = %d', v); last = v end
    a.wait(1)
  end
  while a.frame() < 2400 do tick() end
  a.set(ST, '1 Player Start', 1); for _ = 1, 6 do tick() end; a.set(ST, '1 Player Start', 0)
  while a.frame() < 2856 do tick() end
  a.set(J1, 'P1 A', 1); for _ = 1, 6 do tick() end; a.set(J1, 'P1 A', 0)
  -- PUL_STAGE_DOWN=n: n taps of Down on the stage select (frames 2984, 3004, ...: 6 frames each; the select
  -- takes no input before about frame 2980), then A 10 frames after the last
  local n = tonumber(os.getenv('PUL_STAGE_DOWN') or '0')
  for k = 1, n do
    while a.frame() < 2984 + 20 * (k - 1) do tick() end
    a.set(J1, 'P1 Down', 1); for _ = 1, 6 do tick() end; a.set(J1, 'P1 Down', 0)
  end
  while a.frame() < (n > 0 and 2984 + 20 * n - 10 or 3012) do tick() end
  a.set(J1, 'P1 A', 1); for _ = 1, 6 do tick() end; a.set(J1, 'P1 A', 0)
  while true do tick() end
end

-- no input; logs every change of the stage word 0x101320 and of the raster flags 0x101a9a / 0x101aa9 (tested by the
-- IRQ1 routine 0x1ef6 before it turns IRQ2 on, docs/PULSTAR_ROM.md)
function S.watch(a)
  local w = {}
  while true do
    for _, ad in ipairs({0x101320, 0x101a9a, 0x101aa9}) do
      local v = ad == 0x101320 and a.r16(ad) or a.r8(ad)
      if v ~= w[ad] then a.log('%06x = %d', ad, v); w[ad] = v end
    end
    a.wait(1)
  end
end

return S
