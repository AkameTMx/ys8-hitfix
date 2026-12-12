-- Ys VIII high-FPS bug: enemy HP logger for Cheat Engine 7.x
-- Puts a hardware write breakpoint on the enemy's HP and logs every change to a CSV file:
--   t_ms, old, new, damage, writer, rip, entity (RDI), callers (ys8.exe offsets found on the stack)
-- Each damage application is caught individually, however fast the game runs.
-- Optional extras (off by default, see LOG_CALLS / DUMP_STACKS below): damage-handler call log and raw
-- stack dumps for offline unwinding. If research/rehit_throttle.cea is enabled, its decision ring is
-- saved to <label>_ring.csv on Stop.
-- Supported build only (Steam ys8.exe 1.0.0.1). Enemy HP is a float at <entity>+0x1088.
-- Load it in Cheat Engine: Table > Show Cheat Table Lua Script > paste > Execute script.

-- Folder for the CSV logs (must exist). Default: your TEMP folder. Change it to any existing folder.
local LOGDIR = (os.getenv("TEMP") or ".") .. "\\"

local S = { addr = nil, isFloat = false, last = nil, file = nil, cfile = nil, t0 = 0, n = 0, base = 0, seq = 0, dmgfn = 0 }
local DMG_HANDLER = 0x214270   -- take-damage handler (rcx, rdx = victim, r8, r9 = hit info)

local function readHP()
  if S.isFloat then return readFloat(S.addr) end
  return readInteger(S.addr)
end

-- Return-address candidates: qwords on the stack that point into ys8.exe's code section.
-- A heuristic stack walk (stale values can show up too), but it tells different callers apart.
local TEXT_LO, TEXT_HI = 0x1000, 0x5A6B88
local function callers(rsp, want)
  local out = {}
  for i = 0, 127 do
    local q = readQword(rsp + i * 8)
    if q and q > S.base + TEXT_LO and q < S.base + TEXT_HI then
      out[#out + 1] = string.format('%X', q - S.base)
      if #out >= want then break end
    end
  end
  return table.concat(out, ' ')
end

-- Raw stack + non-volatile registers for offline unwinding (tools/unwind.py)
local STACK_QWORDS = 1024
local LOG_CALLS = false     -- set true to log damage-handler calls (misses some; prefer stacks)
local DUMP_STACKS = false   -- set true to save stacks for tools/unwind.py (slows the game during bursts)
local function dumpStack(n)
  local regs = string.format('%X %X %X %X %X %X %X %X %X %X %X', RIP or 0, RSP or 0, RBX or 0, RBP or 0, RSI or 0,
    RDI or 0, R12 or 0, R13 or 0, R14 or 0, R15 or 0, S.base)
  local st = {}
  for i = 0, STACK_QWORDS - 1 do st[#st + 1] = string.format('%X', readQword(RSP + i * 8) or 0) end
  S.sfile:write(n .. ',' .. regs .. ',' .. table.concat(st, ' ') .. '\n')
end

local function onHPWrite()
  local v = readHP()
  if v ~= nil and S.file ~= nil and v ~= S.last then
    if S.sfile then dumpStack(S.n) end
    local old = S.last or v
    local rip = RIP or 0
    S.file:write(string.format("%d,%s,%s,%s,%s,%X,%X,%s,%d\n", getTickCount() - S.t0, tostring(old), tostring(v),
      tostring(old - v), (getNameFromAddress(rip):gsub(',', ';')), rip, RDI or 0, callers(RSP or 0, 8), S.seq))
    S.file:flush()
    S.n = S.n + 1
  end
  S.last = v
  debug_continueFromBreakpoint(co_run)
  return 1
end

local function q(a) local v = a and a ~= 0 and readQword(a); return v or 0 end

local function onDamageCall()
  if S.cfile and RDX == S.addr - 0x1088 then
    S.seq = S.seq + 1
    local hit = {}
    for i = 0, 11 do hit[#hit + 1] = string.format('%X', q(R9 + i * 8)) end
    S.cfile:write(string.format('%d,%d,%X,%X,%X,%X,%X,%X,%s\n', getTickCount() - S.t0, S.seq,
      q(RSP) - S.base, RCX, R8, q(R8), R9, q(R9 + 0x18), table.concat(hit, ' ')))
    S.cfile:flush()
  end
  debug_continueFromBreakpoint(co_run)
  return 1
end

local f = createForm(false)
f.Caption = 'Ys8 HP logger'
f.Width, f.Height = 380, 235
f.Position = 'poScreenCenter'
f.FormStyle = 'fsStayOnTop'

local function addLabel(text, x, y) local l = createLabel(f); l.Caption = text; l.Left, l.Top = x, y; return l end
local function addEdit(text, x, y, w) local e = createEdit(f); e.Text = text; e.Left, e.Top, e.Width = x, y, w; return e end

addLabel('HP address:', 10, 14)
local eAddr = addEdit('', 110, 10, 150)
local cType = createComboBox(f)
cType.Left, cType.Top, cType.Width = 270, 10, 95
cType.Items.add('4 Bytes'); cType.Items.add('Float'); cType.ItemIndex = 1; cType.Style = 'csDropDownList'

addLabel('Run label:', 10, 48)
local eLabel = addEdit('tornado_60fps', 110, 44, 255)

local bStart = createButton(f); bStart.Caption = 'Start run'; bStart.Left, bStart.Top, bStart.Width = 110, 80, 120
local bStop = createButton(f); bStop.Caption = 'Stop run'; bStop.Left, bStop.Top, bStop.Width = 245, 80, 120
bStop.Enabled = false

local lStatus = addLabel('Idle. Attach Cheat Engine to ys8.exe first.', 10, 125)
local lHP = addLabel('', 10, 150)
local lRH = addLabel('', 10, 172)

local tick = createTimer(f)
tick.Interval = 250
tick.OnTimer = function()
  if S.addr then
    local v = readHP()
    lHP.Caption = string.format('Current HP: %s    rows logged this run: %d', tostring(v), S.n)
    local ra, rb = getAddressSafe('rh_allowed'), getAddressSafe('rh_blocked')
    lRH.Caption = (ra and rb) and string.format('Throttle ON   allowed %d   held back %d', readQword(ra) or 0, readQword(rb) or 0)
      or 'Throttle off (script not enabled)'
  end
end

local function stopRun()
  if S.addr and S.file then debug_removeBreakpoint(S.addr) end
  if S.cfile then debug_removeBreakpoint(S.dmgfn); S.cfile:close(); S.cfile = nil end
  -- throttle decision ring (rehit_throttle.cea): every decision since Start, to <label>_ring.csv
  local ring, ridx, rfreq = getAddressSafe('rh_ring'), getAddressSafe('rh_ring_idx'), getAddressSafe('rh_freq')
  if S.file and ring and ridx and rfreq and S.path then
    local last, freq = readQword(ridx) or 0, readQword(rfreq) or 1
    local first = math.max(S.ring0 or 0, last - 4096)
    local rf = io.open((S.path:gsub('%.csv$', '_ring.csv')), 'w')
    rf:write(string.format('# entries %d-%d freq=%d target_of_interest=%X\n', first, last, freq, S.addr - 0x1088))
    rf:write('i,t_ms,hitbox,target,attack,decision,root\n')
    local t0
    for i = first, last - 1 do
      local e = ring + (i % 4096) * 0x30
      local qpc = readQword(e) or 0
      t0 = t0 or qpc
      rf:write(string.format('%d,%.3f,%X,%X,%X,%d,%X\n', i, (qpc - t0) * 1000 / freq, readQword(e + 8) or 0,
        readQword(e + 0x10) or 0, readQword(e + 0x18) or 0, readQword(e + 0x20) or 0, readQword(e + 0x28) or 0))
    end
    rf:close()
  end
  if S.file then
    local ra, rb = getAddressSafe('rh_allowed'), getAddressSafe('rh_blocked')
    S.file:write(string.format('# end throttle=%s allowed=%d blocked=%d\n', (ra and rb) and 'on' or 'off',
      ra and readQword(ra) or 0, rb and readQword(rb) or 0))
    S.file:close(); S.file = nil
  end
  if S.sfile then S.sfile:close(); S.sfile = nil end
  bStart.Enabled, bStop.Enabled = true, false
  lStatus.Caption = string.format('Stopped. %d rows written.', S.n)
end

bStart.OnClick = function()
  if getOpenedProcessID() == 0 then openProcess('ys8.exe') end
  if getOpenedProcessID() == 0 then lStatus.Caption = 'ys8.exe is not running.'; return end
  local a = getAddressSafe(eAddr.Text)
  if a == nil or a == 0 then lStatus.Caption = 'Bad address.'; return end
  S.addr, S.isFloat = a, (cType.ItemIndex == 1)
  S.base = getAddress('ys8.exe')
  S.last, S.n, S.t0 = readHP(), 0, getTickCount()
  local label = eLabel.Text:gsub('[^%w_%-]', '_')
  local path = LOGDIR .. label .. '_' .. os.date('%H%M%S') .. '.csv'
  S.file = io.open(path, 'w')
  S.path = path
  do local ridx = getAddressSafe('rh_ring_idx'); S.ring0 = ridx and readQword(ridx) or 0 end
  if not S.file then lStatus.Caption = 'Cannot write ' .. path; return end
  S.file:write(string.format('# label=%s addr=%X type=%s start_hp=%s base=%X\n', label, a, cType.Text, tostring(S.last), S.base))
  do local ra, rb = getAddressSafe('rh_allowed'), getAddressSafe('rh_blocked')
    S.file:write(string.format('# start throttle=%s allowed=%d blocked=%d\n', (ra and rb) and 'on' or 'off',
      ra and readQword(ra) or 0, rb and readQword(rb) or 0)) end
  S.file:write('t_ms,old,new,damage,writer,rip,entity,callers,seq\n')
  if LOG_CALLS then
    S.cfile = io.open((path:gsub('%.csv$', '_calls.csv')), 'w')
    S.cfile:write('t_ms,seq,ret,rcx,r8,r8_vtbl,r9,r9_18,hit_qwords\n')
  end
  S.seq, S.dmgfn = 0, S.base + DMG_HANDLER
  if DUMP_STACKS then S.sfile = io.open((path:gsub('%.csv$', '_stacks.txt')), 'w') end
  debug_setBreakpoint(a, 4, bptWrite, bpmDebugRegister, onHPWrite)
  if LOG_CALLS then debug_setBreakpoint(S.dmgfn, 1, bptExecute, bpmDebugRegister, onDamageCall) end
  bStart.Enabled, bStop.Enabled = false, true
  lStatus.Caption = 'Logging to ' .. path
end

bStop.OnClick = stopRun
f.OnClose = function() stopRun(); return caFree end
f.show()
