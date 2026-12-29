-- TNS|DRL OTA Pit Stop|TNE
-- Updates the firmware of the CTM receiver over the ELRS radio link. The drone on the screen
-- flies its course through the gates as far as the update has come.
--
-- Copy this file and elrs-rx-mk22_ota.bin (renamed to ctm_rx.bin) to
-- /SCRIPTS/TOOLS/ on the SD card, connect to the receiver, disarm, and start
-- "DRL OTA Pit Stop" from the Tools page. ENTER starts the update.
--
-- It fits any color screen, also an upright one. On a black and white screen it shows only text.
--
-- Three quick taps on the checkered gate play a demo: the same flight in 15 seconds, without a
-- file, a receiver or anything being sent.

local IMAGE_PATH = "/SCRIPTS/TOOLS/ctm_rx.bin"

local FRAME_TYPE = 0x7E
local RECEIVER = 0xEC
local THIS_SCRIPT = 0xEF

local BEGIN, DATA, FINISH, STATUS = 0x01, 0x02, 0x03, 0x80
local RECEIVING, READY = 1, 2
local INCOMPLETE = 6
local ERRORS = {
  [1] = "Disarm first",
  [2] = "Wrong file size",
  [3] = "Flash error",
  [4] = "Damaged file or transfer",
  [5] = "File is for another receiver",
}

local BLOCK_SIZE = 48
local WINDOW = 4              -- blocks on their way at the same time
local CHECKSUM_BYTES_PER_RUN = 384
local REPEAT_AFTER = 200      -- in units of 10 ms, like getTime()
local GIVE_UP_AFTER = 3000
local ASSUME_RESTARTED_AFTER = 1000
local DEMO_LASTS = 1500
local TAPS_FOR_DEMO = 3
local NEXT_TAP_WITHIN = 100
local NO_START_WITHIN = 80    -- of opening, or a double press in the Tools menu starts an update
local PRESS_AGAIN_WITHIN = 300

local file
local imageSize = 0
local crc = 0xFFFFFFFF
local crcTable = {}

local step                    -- function that does the current part of the work
local message = ""
local confirmedBlocks = 0
local nextToSend = 0
local lastRequestTime = 0
local lastAnswerTime = 0
local finishSince
local isFinished = false
local isDone = false           -- finished, and it worked

local demoSince               -- when the demo has started, nil without one
local openedTime = 0
local askedToStop             -- when RTN was pressed during an update, nil when that is over
local gateTaps = 0
local lastTapTime = 0

-- ------------------------------------------------------------------- helpers

local function stop(text)
  message = text
  isFinished = true
  if file then
    io.close(file)
    file = nil
  end
end

local function makeCrcTable()
  for i = 0, 255 do
    local value = i
    for _ = 1, 8 do
      if bit32.band(value, 1) == 1 then
        value = bit32.bxor(bit32.rshift(value, 1), 0xEDB88320)
      else
        value = bit32.rshift(value, 1)
      end
    end
    crcTable[i] = value
  end
end

local function addToCrc(text)
  for i = 1, #text do
    local index = bit32.band(bit32.bxor(crc, string.byte(text, i)), 0xFF)
    crc = bit32.bxor(bit32.rshift(crc, 8), crcTable[index])
  end
end

local function appendNumber(bytes, value, count)
  for _ = 1, count do
    bytes[#bytes + 1] = bit32.band(value, 0xFF)
    value = bit32.rshift(value, 8)
  end
end

local function send(payload)
  table.insert(payload, 1, THIS_SCRIPT)
  table.insert(payload, 1, RECEIVER)
  local isQueued = crossfireTelemetryPush(FRAME_TYPE, payload)
  if isQueued == nil then
    stop("The radio's module is not set to CRSF")
  end
  return isQueued
end

local function blockCount()
  return math.ceil(imageSize / BLOCK_SIZE)
end

local function sendRepeatedly(payload)
  local now = getTime()
  if now - lastRequestTime >= REPEAT_AFTER and send(payload) then
    lastRequestTime = now
  end
end

-- --------------------------------------------------------------------- steps

local function finishUpdate()
  message = "Checking"
  finishSince = finishSince or getTime()
  sendRepeatedly({ FINISH })
  if getTime() - finishSince > ASSUME_RESTARTED_AFTER then
    stop("No answer. Check its version in ELRS")
  end
end

local function sendBlocks()
  local now = getTime()
  message = string.format("Sending %d %%", math.floor(100 * confirmedBlocks / blockCount()))
  if confirmedBlocks >= blockCount() then
    lastRequestTime = 0
    step = finishUpdate
    return
  end
  if now - lastRequestTime >= REPEAT_AFTER and now - lastAnswerTime >= REPEAT_AFTER then
    nextToSend = confirmedBlocks -- something got lost
  end
  if nextToSend < blockCount() and nextToSend < confirmedBlocks + WINDOW then
    io.seek(file, nextToSend * BLOCK_SIZE)
    local block = io.read(file, BLOCK_SIZE)
    local payload = { DATA }
    appendNumber(payload, nextToSend, 2)
    for i = 1, #block do
      payload[#payload + 1] = string.byte(block, i)
    end
    if send(payload) then
      nextToSend = nextToSend + 1
      lastRequestTime = now
    end
  end
end

local function begin()
  message = "Asking the receiver"
  local payload = { BEGIN }
  appendNumber(payload, imageSize, 4)
  appendNumber(payload, bit32.bnot(crc), 4)
  sendRepeatedly(payload)
end

local function readFile()
  message = "Reading the file"
  local text = io.read(file, CHECKSUM_BYTES_PER_RUN)
  addToCrc(text)
  imageSize = imageSize + #text
  if #text < CHECKSUM_BYTES_PER_RUN then
    lastAnswerTime = getTime()
    lastRequestTime = 0
    step = begin
  end
end

local function waitForStart()
  message = "Ready to update the receiver"
end

local function isRunning()
  return step ~= waitForStart and not isFinished
end

-- ------------------------------------------------------------------- answers

local function handleStatus(state, block, errorCode)
  lastAnswerTime = getTime()
  if errorCode ~= 0 and errorCode ~= INCOMPLETE then
    stop(ERRORS[errorCode] or ("Error " .. errorCode))
  elseif state == READY then
    isDone = true
    stop("Done, the receiver restarts now")
  elseif state == RECEIVING and (step == begin or step == sendBlocks or errorCode == INCOMPLETE) then
    if step ~= sendBlocks then
      nextToSend = block
    elseif block == confirmedBlocks and nextToSend > block then
      nextToSend = block -- the receiver reports a gap
    end
    confirmedBlocks = block
    nextToSend = math.max(nextToSend, block)
    finishSince = nil
    step = sendBlocks
  end
end

local function readAnswers()
  local frameType, data = crossfireTelemetryPop()
  while frameType do
    if frameType == FRAME_TYPE and data[2] == RECEIVER and data[3] == STATUS and not isFinished then
      handleStatus(data[4], data[5] + data[6] * 256, data[7])
    end
    frameType, data = crossfireTelemetryPop()
  end
end

-- ---------------------------------------------------------------- the course

-- Not more red than 0xD0, except in WHITE: see racedeck.lua. Small screens have no colors.
local rgb = lcd.RGB or function() return 0 end
local BACKGROUND = rgb(0x0A, 0x0A, 0x0C)
local STRIPE = rgb(0x3A, 0x3B, 0x40)
local RED = rgb(0xD0, 0x12, 0x2C)
local DARK_RED = rgb(0x8C, 0x0A, 0x1C)
local CARBON = rgb(0x2E, 0x30, 0x37)
local CYAN = rgb(0x00, 0xC8, 0xFF)
local MAGENTA = rgb(0xD0, 0x10, 0xE0)
local GREEN = rgb(0x2E, 0xE0, 0x50)
local YELLOW = rgb(0xD0, 0xB0, 0x10)

-- Everything is laid out for 480 x 272 pixels, or for 320 x 480 on an upright screen, and stretched to the
-- screen of the radio.
local IS_UPRIGHT = LCD_H > LCD_W
local IS_ORIGINAL_SIZE = LCD_W == 480 and LCD_H == 272
local LAYOUT_W, LAYOUT_H = IS_UPRIGHT and 320 or 480, IS_UPRIGHT and 480 or 272
local COURSE_TOP, COURSE_BOTTOM = IS_UPRIGHT and 58 or 32, IS_UPRIGHT and 404 or 238
local SCALE = math.min(LCD_W / LAYOUT_W, LCD_H / LAYOUT_H) * (IS_UPRIGHT and 0.8 or 1) -- of the gates and the drone

local function atX(x)
  return math.floor(x * LCD_W / LAYOUT_W + 0.5)
end

local function atY(y)
  return math.floor(y * LCD_H / LAYOUT_H + 0.5)
end

-- Where the course goes on a screen of 480 x 272, with a gate at most of the points: its number of
-- corners, its size, and the two colors of its frame.
local COURSE = {
  { 24, 210 },
  { 84, 196, corners = 4, size = 25, RED, WHITE },
  { 158, 212 },
  { 214, 168, corners = 5, size = 23, MAGENTA, MAGENTA },
  { 158, 126 },
  { 88, 134, corners = 4, size = 25, CYAN, WHITE },
  { 42, 100 },
  { 88, 62, corners = 5, size = 23, GREEN, GREEN },
  { 168, 72 },
  { 240, 62, corners = 4, size = 25, RED, YELLOW },
  { 306, 100 },
  { 300, 172, corners = 5, size = 23, YELLOW, YELLOW },
  { 350, 212 },
  { 404, 190 },
  { 424, 132, corners = 6, size = 36, WHITE, BLACK }, -- the finish
}
local STEPS = 10 -- of the drone from one point to the next

-- To the screen of the radio. On an upright one the drone flies up instead of to the right.
local function placeCourse()
  for i = 1, #COURSE do
    local point = COURSE[i]
    local x, y = point[1], point[2]
    if IS_UPRIGHT then
      x, y = (y - 32) * 320 / 206, COURSE_BOTTOM - x * (COURSE_BOTTOM - COURSE_TOP) / 480
    end
    point[1], point[2] = x * LCD_W / LAYOUT_W, y * LCD_H / LAYOUT_H
    if point.size then
      point.size = point.size * SCALE
    end
  end
end

local track = {} -- x and y of every step

-- A smooth curve through the points (Catmull-Rom).
local function makeTrack()
  local count = #COURSE
  for i = 1, count - 1 do
    local a, b = COURSE[math.max(i - 1, 1)], COURSE[i]
    local c, d = COURSE[i + 1], COURSE[math.min(i + 2, count)]
    for step = 0, STEPS - 1 do
      local t = step / STEPS
      local point = {}
      for axis = 1, 2 do
        point[axis] = b[axis] + t / 2 * (c[axis] - a[axis] + t * (2 * a[axis] - 5 * b[axis] + 4 * c[axis] - d[axis]
                      + t * (3 * b[axis] - a[axis] - 3 * c[axis] + d[axis])))
      end
      track[#track + 1] = point
    end
  end
  local finish = COURSE[count]
  track[#track + 1] = { finish[1], finish[2] }
end

local function round(value)
  return math.floor(value + 0.5)
end

-- Four corners, one after the other around the shape.
local function drawQuad(x1, y1, x2, y2, x3, y3, x4, y4, color)
  x1, y1, x2, y2 = round(x1), round(y1), round(x2), round(y2)
  x3, y3, x4, y4 = round(x3), round(y3), round(x4), round(y4)
  lcd.drawFilledTriangle(x1, y1, x2, y2, x3, y3, color)
  lcd.drawFilledTriangle(x1, y1, x3, y3, x4, y4, color)
end

-- One ring of a gate's frame, in pieces that take turns with the two colors.
local function drawRing(gate, outer, inner, pieces, shift)
  local x, y = gate[1], gate[2]
  local turn = gate.corners == 4 and math.pi / 4 or gate.corners == 5 and -math.pi / 2 or 0
  for corner = 0, gate.corners - 1 do
    local from, to = turn + corner * 2 * math.pi / gate.corners, turn + (corner + 1) * 2 * math.pi / gate.corners
    local x1, y1, x2, y2 = math.cos(from), math.sin(from), math.cos(to), math.sin(to)
    for piece = 0, pieces - 1 do
      local a, b = piece / pieces, (piece + 1) / pieces
      local ax, ay = x1 + (x2 - x1) * a, y1 + (y2 - y1) * a
      local bx, by = x1 + (x2 - x1) * b, y1 + (y2 - y1) * b
      local color = gate[3 + (corner * pieces + piece + shift) % 2]
      drawQuad(x + ax * outer, y + ay * outer, x + bx * outer, y + by * outer,
               x + bx * inner, y + by * inner, x + ax * inner, y + ay * inner, color)
    end
  end
end

-- A gate lights up inside once the drone is through.
local function drawGate(gate, isPassed)
  local size = gate.size
  if gate.corners == 6 then -- checkered
    drawRing(gate, size, size - 6 * SCALE, 2, 0)
    drawRing(gate, size - 6 * SCALE, size - 12 * SCALE, 2, 1)
    size = size - 6 * SCALE
  elseif gate.corners == 4 then
    drawRing(gate, size, size - 7 * SCALE, 3, 0)
  else
    drawRing(gate, size, size - 7 * SCALE, 1, 0)
  end
  if isPassed then
    local light = gate.corners == 6 and GREEN or WHITE
    local lit = { gate[1], gate[2], light, light, corners = gate.corners }
    drawRing(lit, size - 7 * SCALE, size - 10 * SCALE, 1, 0)
  end
end

-- The drone from above, turned to where it flies.
local function drawDrone(x, y, heading, LED)
  local function at(right, down, along, across)
    return x + (right * along - down * across) * SCALE, y + (down * along + right * across) * SCALE
  end
  for arm = 0, 3 do
    local angle = heading + math.pi / 4 + arm * math.pi / 2
    local right, down = math.cos(angle), math.sin(angle)
    local x1, y1 = at(right, down, 0, 2)
    local x2, y2 = at(right, down, 13, 2)
    local x3, y3 = at(right, down, 13, -2)
    local x4, y4 = at(right, down, 0, -2)
    drawQuad(x1, y1, x2, y2, x3, y3, x4, y4, LED)
    local motorX, motorY = at(right, down, 14, 0)
    lcd.drawCircle(round(motorX), round(motorY), round(6 * SCALE), WHITE)
  end
  local right, down = math.cos(heading), math.sin(heading)
  local x1, y1 = at(right, down, 10, 4)
  local x2, y2 = at(right, down, 10, -4)
  local x3, y3 = at(right, down, -9, -4)
  local x4, y4 = at(right, down, -9, 4)
  drawQuad(x1, y1, x2, y2, x3, y3, x4, y4, WHITE)
  local noseX, noseY = at(right, down, 9, 0)
  lcd.drawFilledCircle(round(noseX), round(noseY), math.max(1, round(2 * SCALE)), RED)
end

local function drawCourse(progress, isThrough)
  local position = 1 + progress * (#track - 1)
  local index = math.min(math.floor(position), #track - 1)
  local here, ahead = track[index], track[index + 1]
  local part = position - index
  local x, y = here[1] + (ahead[1] - here[1]) * part, here[2] + (ahead[2] - here[2]) * part
  local heading = math.atan2(ahead[2] - here[2], ahead[1] - here[1])

  local middle = math.max(1, round(SCALE)) -- of a dot
  for i = 1, #track, 3 do
    lcd.drawFilledRectangle(round(track[i][1]) - middle, round(track[i][2]) - middle, 2 * middle + 1, 2 * middle + 1,
                            i < position and CYAN or STRIPE)
  end
  for i = 1, #COURSE do
    if COURSE[i].corners then
      drawGate(COURSE[i], position > (i - 1) * STEPS + 1)
    end
  end
  if isThrough then
    drawGate(COURSE[#COURSE], true)
  end
  drawDrone(x, y, heading, isThrough and GREEN or CYAN)
end

local function demoProgress()
  return math.min((getTime() - demoSince) / DEMO_LASTS, 1)
end

local function isAskedToStop()
  return askedToStop ~= nil and getTime() - askedToStop <= PRESS_AGAIN_WITHIN
end

-- Of the update or of the demo: from 0 to 1, whether it is through the finish, a headline, and
-- the texts at the bottom.
local function describe()
  if demoSince then
    local progress = demoProgress()
    local text = progress < 1 and string.format("Demo %d %%", math.floor(100 * progress)) or "Demo finished"
    return progress, progress == 1, "DEMO, nothing is sent", text, "RTN: end the demo"
  elseif step == waitForStart then
    return 0, false, "RX firmware updater", message, "ENTER: start"
  end
  local hint = isFinished and "Press RTN" or isAskedToStop() and "RTN again: stop" or "Keep the power on"
  local progress = isDone and 1 or imageSize > 0 and step ~= readFile and confirmedBlocks / blockCount() or 0
  return progress, isDone, "RX firmware updater", message, hint
end

-- The button at the bottom, on radios with a touch screen.
local START = IS_UPRIGHT and { x = atX(8), y = atY(440), w = atX(304), h = atY(34) }
              or { x = atX(336), y = atY(239), w = atX(140), h = atY(30) }

-- Takes a smaller font, or in the end shortens the text, when it is wider than "w". On other screens than the original
-- the fonts have other sizes too, so there it also has to fit into the height "h", and gets into the middle of it.
local function drawTextIn(x, y, w, h, offset, text, font, align)
  local width, height = lcd.sizeText(text, font)
  local wantedHeight = height
  local limit = IS_ORIGINAL_SIZE and w + 16 or w -- there is some room between the texts
  for _, smaller in ipairs({ SMLSIZE, TINSIZE or SMLSIZE }) do
    if width > limit or height > h and not IS_ORIGINAL_SIZE then
      font = smaller -- BOLD is a font of its own, not to be added to a size
      width, height = lcd.sizeText(text, font)
    end
  end
  local short = text
  while width > limit and #short > 1 do
    short = string.sub(short, 1, -2)
    text = short .. ".."
    width = lcd.sizeText(text, font)
  end
  offset = IS_ORIGINAL_SIZE and offset + math.floor((wantedHeight - height) / 2) or math.max(0, math.floor((h - height) / 2))
  local anchor = align == CENTER and x + math.floor(w / 2) or align == RIGHT and x + w or x
  lcd.drawText(anchor, y + offset, text, (align or 0) + font + WHITE)
end

local function drawOnColorScreen()
  local progress, isThrough, headline, text, hint = describe()
  local header, edge, lean, stripe = atY(32), atX(272), atX(14), atX(16)
  lcd.clear(BACKGROUND)
  lcd.drawFilledRectangle(edge, 0, LCD_W - edge, header, DARK_RED)
  lcd.drawFilledTriangle(edge, 0, edge, header - 1, edge - lean, header - 1, DARK_RED)
  lcd.drawFilledTriangle(edge - stripe, 0, edge - 1, 0, edge - lean - 1, header - 1, STRIPE)
  lcd.drawFilledTriangle(edge - stripe, 0, edge - lean - 1, header - 1, edge - lean - stripe, header - 1, STRIPE)
  lcd.drawFilledTriangle(atX(8), atY(16), atX(24), atY(9), atX(24), atY(23), RED)
  if IS_UPRIGHT then
    drawTextIn(atX(32), 0, atX(200), header, 0, "DRL OTA Pit Stop", BOLD)
    drawTextIn(atX(8), header, atX(304), atY(22), 0, headline, 0)
  else
    drawTextIn(atX(32), 0, atX(208), header, 6, "DRL OTA Pit Stop", BOLD)
    drawTextIn(atX(280), 0, atX(472) - atX(280), header, 6, headline, 0, RIGHT)
  end
  drawCourse(progress, isThrough)

  local isStart = step == waitForStart and not isFinished and not demoSince
  local top = COURSE_BOTTOM
  lcd.drawFilledTriangle(atX(10), atY(top + 8), atX(10), atY(top + 22), atX(22), atY(top + 15), RED)
  drawTextIn(atX(30), atY(top), atX(IS_UPRIGHT and 282 or 300), atY(30), 6, text, 0)
  if isStart then
    lcd.drawFilledRectangle(START.x, START.y, START.w, START.h, DARK_RED)
    drawTextIn(START.x, START.y, START.w, START.h, 5, hint, 0, CENTER)
  elseif IS_UPRIGHT then
    drawTextIn(START.x, START.y, START.w, START.h, 0, hint, 0, CENTER)
  else
    drawTextIn(START.x, atY(top), atX(472) - START.x, atY(30), 6, hint, 0, RIGHT)
  end
end

local function drawOnSmallScreen()
  local hint = isFinished and "Press EXIT" or step == waitForStart and "Press ENTER to start"
               or isAskedToStop() and "EXIT again: stop" or "Keep the power on"
  lcd.clear()
  lcd.drawText(2, 2, "RX firmware updater", 0)
  lcd.drawText(2, 24, message, 0)
  lcd.drawText(2, 46, hint, 0)
end

-- ------------------------------------------------------------------- input

-- Three quick taps on the finish. Not while an update runs.
local function tapFinish()
  local now = getTime()
  gateTaps = now - lastTapTime <= NEXT_TAP_WITHIN and gateTaps + 1 or 1
  lastTapTime = now
  if gateTaps == TAPS_FOR_DEMO then
    gateTaps = 0
    demoSince = now
  end
end

local function isAtFinish(x, y)
  local gate = COURSE[#COURSE]
  return math.abs(x - gate[1]) <= gate.size + 6 * SCALE and math.abs(y - gate[2]) <= gate.size + 6 * SCALE
end

-- Returns true to leave the script.
local function handleEvent(event, touchState)
  local isTap = event ~= nil and event ~= 0 and event == EVT_TOUCH_TAP and touchState
  if event == EVT_VIRTUAL_EXIT then
    if demoSince then
      demoSince = nil
      return false
    end
    if isRunning() and not isAskedToStop() then
      askedToStop = getTime() -- one press by accident doesn't throw the update away
      return false
    end
    if not isFinished then
      stop("")
    end
    return true
  elseif isRunning() then
    return false
  elseif isTap and isAtFinish(touchState.x, touchState.y) then
    tapFinish()
    return false
  elseif not demoSince and step == waitForStart and not isFinished and getTime() - openedTime >= NO_START_WITHIN
      and (event == EVT_VIRTUAL_ENTER or (isTap and touchState.x >= START.x and touchState.y >= START.y)) then
    step = readFile
  end
  if isTap then
    gateTaps = 0 -- somewhere else
  end
  return false
end

-- ------------------------------------------------------------------- EdgeTX

local function init()
  openedTime = getTime()
  makeCrcTable()
  placeCourse()
  makeTrack()
  file = io.open(IMAGE_PATH, "r")
  if file then
    step = waitForStart
  else
    stop("Missing " .. IMAGE_PATH)
  end
end

local function run(event, touchState)
  if isRunning() then
    readAnswers()
  end
  if not isFinished then
    step()
  end
  if isRunning() and step ~= readFile and getTime() - lastAnswerTime > GIVE_UP_AFTER then
    stop("No answer from the receiver")
  end
  if handleEvent(event, touchState) then
    return 1
  end
  if lcd.RGB then
    drawOnColorScreen()
  else
    drawOnSmallScreen()
  end
  return 0
end

return { init = init, run = run }
