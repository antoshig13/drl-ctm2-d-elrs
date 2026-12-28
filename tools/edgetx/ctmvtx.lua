-- TNS|CTM VTX|TNE
-- Sets the channel, the power and the output of the VTX on a drone with the CTM
-- receiver (firmware 1.3.1 or newer), over the ELRS radio link. When it opens, it
-- asks for the VTX's current frequency.
--
-- The pilot page gives the LEDs the colors of a pilot. The LED page changes the rest of the
-- LEDs and the pilot mode, all through the drone's EC. The EC cannot tell what is set now,
-- so these pages start with the values below.
--
-- Copy this file to /SCRIPTS/TOOLS/ on the SD card, and pictures of the pilots, if you have
-- them, to /SCRIPTS/CTMVTX/<season>/. Start "CTM VTX" from the Tools page. For radios with a color screen of 480 x 272, EdgeTX 2.6 or newer.
--
-- Wheel: move   ENTER: choose   PAGE: next row   RTN: leave.   Touch works too.

-- ---------------------------------------------------------------- what to edit

-- The same table as config/vtx_channels.h of the receiver.
local BANDS = {
  { "A", 5865, 5845, 5825, 5805, 5785, 5765, 5745, 5725 },
  { "B", 5733, 5752, 5771, 5790, 5809, 5828, 5847, 5866 },
  { "E", 5705, 5685, 5665, 5645, 5885, 5905, 5925, 5945 },
  { "F", 5740, 5760, 5780, 5800, 5820, 5840, 5860, 5880 },
  { "R", 5658, 5695, 5732, 5769, 5806, 5843, 5880, 5917 },
}

-- The same limits as in config/user_config.h. The receiver checks them again.
local MIN_MHZ, MAX_MHZ = 5645, 5945

-- The pilots of every season with the red, green and blue of their arms and body, 0 to 255.
-- The picture of a pilot is the name in small letters, such as /SCRIPTS/CTMVTX/2025/amari.png,
-- with 176 x 189 pixels. A pilot without one gets a card in the colors.
local SEASONS = {
  { name = "2025",
    { "Halowalker", arms = { 255, 0, 170 }, body = { 255, 0, 170 } },
    { "MrChaus", arms = { 80, 255, 0 }, body = { 255, 255, 255 } },
    { "Killian", arms = { 255, 200, 0 }, body = { 255, 200, 0 } },
    { "Amari", arms = { 255, 255, 255 }, body = { 255, 255, 255 } },
    { "Headsup", arms = { 0, 110, 255 }, body = { 0, 110, 255 } },
    { "AlexFPV", arms = { 0, 70, 255 }, body = { 255, 0, 0 } },
    { "MCKFPV", arms = { 120, 0, 255 }, body = { 120, 0, 255 } },
    { "Noical", arms = { 0, 110, 255 }, body = { 255, 150, 0 } },
    { "Propsicle", arms = { 255, 255, 255 }, body = { 255, 255, 255 } },
    { "Pawelos", arms = { 255, 60, 0 }, body = { 255, 60, 0 } },
    { "ChrisM", arms = { 255, 0, 0 }, body = { 255, 0, 0 } },
    { "Leviathann", arms = { 130, 255, 0 }, body = { 130, 255, 0 } },
  },
}
local PICTURES = "/SCRIPTS/CTMVTX/"

-- What the LED page starts with. The brightness in percent and the pattern apply to the pilots'
-- colors. Speed 100 is DRL's own.
local led = { color = 3, brightness = 100, pattern = 1, speed = 100 }

-- The look: carbon black and red, split by a steep diagonal. Red only decorates. White frames
-- the selected button, yellow is on its way, green is confirmed.
local BACKGROUND = lcd.RGB(0x0A, 0x0A, 0x0C)
local STRIPE = lcd.RGB(0x3A, 0x3B, 0x40)
local RED = lcd.RGB(0xD0, 0x12, 0x2C)
local DARK_RED = lcd.RGB(0x8C, 0x0A, 0x1C)
local BUTTON = lcd.RGB(0x2E, 0x30, 0x37)
local WANTED = lcd.RGB(0xFF, 0xD2, 0x1E)
local CONFIRMED_COLOR = lcd.RGB(0x2E, 0xCC, 0x71)

-- ------------------------------ frames, see vtx_remote.h, ec_remote.h and ec_settings.h

local FRAME_TYPE = 0x7E
local RECEIVER = 0xEC
local TRANSMITTER = 0xEE
local THIS_SCRIPT = 0xEF

local GET, SET, STATUS = 0x10, 0x11, 0x90
local SET_FREQUENCY, SET_POWER, SET_ON = 1, 2, 4
local EC_SET, EC_RESULT = 0x12, 0x91
local NEXT_COLOR, COLOR, PARAMETERS, PILOT_MODE, LOOK = 1, 2, 4, 5, 6
local BUSY, ANSWERS, CONFIRMED, ON, TRANSMITTING, ARMED, POWER_CUT = 1, 2, 4, 8, 16, 32, 64
local LOOK_COLOR = 0 -- where the LED controller keeps the colors of a pilot
local FIRST_COLOR, LAST_COLOR = 3, 74 -- 1 and 2 are its failsafe and beacon lights
local SOLID, LAST_PATTERN = 1, 10 -- 11 and 12 are its beacon and failsafe lights too
local SHOW_COLORS = 2 -- its state. With 0 or 5 the LEDs stay dark, with 5 even after a power cycle
local OUTPUT_OFF, OUTPUT_ON, OUTPUT_POWER_CUT = 0, 1, 2

-- What the ELRS script asks the transmitter for its status. The answer never leaves the radio's module port.
local PARAMETER_WRITE, TRANSMITTER_STATUS = 0x2D, 0x2E
local HEARS_RECEIVER = 1

local RESULTS = {
  [1] = "Refused: disarm first",
  [2] = "Refused: out of range",
  [3] = "The VTX does not answer",
  [4] = "The VTX refused it",
  [5] = "The VTX did not confirm it",
  [6] = "Choose a channel first",
  [7] = "Switch the video on first",
}

local EC_RESULTS = {
  [1] = RESULTS[1],
  [2] = RESULTS[2],
  [3] = "The EC does not answer",
  [4] = "The EC is still busy, try again",
}

-- In units of 10 ms, like getTime(). An answer takes seconds at a low telemetry ratio.
local REPEAT_AFTER = 300
local REFRESH_AFTER = 1000
local GIVE_UP_AFTER = 3000
local OUTDATED_AFTER = 2500
local NOTE_LASTS = 500
local ASK_TRANSMITTER_EVERY = 100
local TRANSMITTER_SILENT_AFTER = 400

local status                  -- the last answer of the receiver, nil before the first
local statusTime = 0
local request                 -- the change that is on its way, nil when there is none
local requestTime = 0
local lastSendTime = -REPEAT_AFTER
local requestNumber
local note                    -- a text about the last action, nil when it is old
local noteTime = 0
local pilotMode               -- 1 or 0 once the EC has taken it from here, nil before
local look                    -- what the LEDs got from here: a pilot, "off", or nil for something else

local isCrossfire = true      -- whether the radio's module speaks CRSF
local hearsReceiver           -- whether the transmitter gets telemetry, nil before its first status
local transmitterTime         -- of its last status, or of the start
local askedTransmitterTime = 0

-- ------------------------------------------------------------------ radio link

local function say(text)
  note = text
  noteTime = getTime()
end

local function has(flag)
  return status ~= nil and bit32.band(status.flags, flag) ~= 0
end

local function isOutdated()
  return status == nil or getTime() - statusTime > OUTDATED_AFTER
end

-- Returns whether the radio took the frame. It holds only one at a time.
local function push(frameType, destination, payload)
  local frame = { destination, THIS_SCRIPT }
  for i = 1, #payload do
    frame[#frame + 1] = payload[i]
  end
  local isQueued = crossfireTelemetryPush(frameType, frame)
  isCrossfire = isQueued ~= nil
  return isQueued
end

local function send(payload)
  if push(FRAME_TYPE, RECEIVER, payload) then
    lastSendTime = getTime()
  end
end

local function askTransmitter()
  if push(PARAMETER_WRITE, TRANSMITTER, { 0, 0 }) then
    askedTransmitterTime = getTime()
  end
end

local function sendRequest()
  send(request.payload)
end

-- Sends a request until the receiver answers it. The payload still lacks the number.
local function start(newRequest, payload)
  if has(ARMED) and not isOutdated() then
    say(RESULTS[1])
    return
  end
  requestNumber = requestNumber % 255 + 1
  table.insert(payload, 2, requestNumber)
  request = newRequest
  request.number, request.payload, request.isAccepted = requestNumber, payload, false
  requestTime = getTime()
  say("Sending")
  sendRequest()
end

local function change(what, mhz, power, on)
  mhz, power, on = mhz or 0, power or 0, on or 0
  start({ what = what, mhz = mhz, power = power, on = on },
        { SET, what, bit32.band(mhz, 0xFF), bit32.rshift(mhz, 8), power, on })
end

local function changeEc(setting, a, b, c, d)
  start({ setting = setting, value = a }, { EC_SET, setting, a or 0, b or 0, c or 0, d or 0 })
end

-- Dims a part of a color here, because the LED controller's own brightness command does nothing.
local function dim(part)
  return math.floor(part * led.brightness / 100 + 0.5)
end

local function showPilot(pilot)
  local arms, body = pilot.arms, pilot.body
  start({ setting = LOOK, look = pilot },
        { EC_SET, LOOK, led.pattern, dim(arms[1]), dim(arms[2]), dim(arms[3]), dim(body[1]), dim(body[2]), dim(body[3]) })
end

local function switchLedsOff()
  start({ setting = LOOK, look = "off" }, { EC_SET, LOOK, SOLID, 0, 0, 0, 0, 0, 0 })
end

local function finish(text)
  request = nil
  say(text)
end

-- Why nothing can come back from the receiver, nil when no reason is known.
local function linkProblem()
  if not isCrossfire then
    return "Set the radio's module to CRSF in the model setup"
  elseif getTime() - transmitterTime > TRANSMITTER_SILENT_AFTER then
    return "The ELRS transmitter does not answer the radio"
  elseif hearsReceiver == false then
    return "The transmitter gets no telemetry from the receiver"
  end
end

local function describeState()
  if status == nil then
    return "Asking the receiver"
  elseif isOutdated() then
    return "No answer from the receiver"
  elseif has(POWER_CUT) then
    return "The video has no power, ON brings it back"
  elseif not has(ANSWERS) then
    return RESULTS[3]
  elseif has(BUSY) then
    return "The receiver is setting up the VTX"
  elseif has(ARMED) then
    return "Armed: no changes"
  elseif has(ON) and not has(TRANSMITTING) then
    return "Warning: the VTX has switched its output off"
  end
  return "Ready"
end

local function handleStatus(data)
  local number, result = data[4], data[5]
  status = { flags = data[6], mhz = data[7] + data[8] * 256, power = bit32.band(data[9], 15),
             maxPower = bit32.rshift(data[9], 4) }
  statusTime = getTime()
  if request == nil or number ~= request.number then
    return -- an answer to GET or to something older
  end
  request.isAccepted = true
  if result ~= 0 then
    finish(RESULTS[result] or ("Error " .. result))
  elseif has(BUSY) then
    say("Waiting for the VTX")
  elseif has(POWER_CUT) then
    finish("Done, the video has no power")
  elseif has(CONFIRMED) and request.on == OUTPUT_OFF and request.what == SET_ON then
    finish("Done. Still a picture? OFF again cuts its power")
  elseif has(CONFIRMED) then
    finish("Done, confirmed by the VTX")
  end
end

local function handleEcResult(number, result)
  if request == nil or number ~= request.number then
    return
  elseif result ~= 0 then
    finish(EC_RESULTS[result] or ("Error " .. result))
  elseif request.setting == PILOT_MODE then
    pilotMode = request.value
    finish("Done, the EC saves it and restarts")
  else
    if request.setting ~= PARAMETERS then
      look = request.look
    end
    finish("Done, the EC passed it on to the LEDs")
  end
end

local function readAnswers()
  local frameType, data = crossfireTelemetryPop()
  while frameType do
    if frameType == FRAME_TYPE and data[2] == RECEIVER and data[3] == STATUS and data[9] then
      handleStatus(data)
    elseif frameType == FRAME_TYPE and data[2] == RECEIVER and data[3] == EC_RESULT and data[5] then
      handleEcResult(data[4], data[5])
    elseif frameType == TRANSMITTER_STATUS and data[2] == TRANSMITTER and data[6] then
      hearsReceiver = bit32.band(data[6], HEARS_RECEIVER) ~= 0
      transmitterTime = getTime()
    end
    frameType, data = crossfireTelemetryPop()
  end
end

local function describeSilence()
  if request.isAccepted then
    return "The change was not confirmed"
  elseif request.setting and status and hearsReceiver then
    return "No answer. Does the receiver have firmware 1.3.1?"
  end
  return "No answer from the receiver"
end

local function talk()
  local now = getTime()
  readAnswers()
  if request and now - requestTime > GIVE_UP_AFTER then
    finish(describeSilence())
  end
  if request then
    if now - lastSendTime >= REPEAT_AFTER then
      if request.isAccepted then
        send({ GET })
      else
        sendRequest() -- the receiver carries out a repeated request only once
      end
    end
  elseif now - lastSendTime >= ((isOutdated() or not (has(CONFIRMED) or has(POWER_CUT))) and REPEAT_AFTER or REFRESH_AFTER) then
    send({ GET })
  end
  if now - askedTransmitterTime >= ASK_TRANSMITTER_EVERY then
    askTransmitter()
  end
end

-- ------------------------------------------------------------- buttons on pages

-- A page is a list of buttons: x, y, w, h, text, action, and optionally mhz, power, on,
-- pilotMode or look, which it stands for. "row" is what PAGE jumps over.
local mainPage = {}
local keypad = {}
local ledPage = {}
local pilotPage = {} -- without buttons, see further down
local page = mainPage
local cursor = { [mainPage] = 1, [keypad] = 1, [ledPage] = 1 }
local typed = ""
local shown = { season = #SEASONS, pilot = 1 } -- on the pilot page
local pageBeforePilots = mainPage

local function add(target, button)
  target[#target + 1] = button
end

local function open(target)
  page = target
end

local function pressDigit(digit)
  if #typed < 4 then
    typed = typed .. digit
  end
end

local function acceptTyped()
  local mhz = tonumber(typed)
  if mhz and mhz >= MIN_MHZ and mhz <= MAX_MHZ then
    open(mainPage)
    change(SET_FREQUENCY, mhz)
  else
    say(string.format("Only %d to %d MHz", MIN_MHZ, MAX_MHZ))
    typed = ""
  end
end

local function openKeypad()
  typed = ""
  open(keypad)
end

local function openPilots()
  pageBeforePilots = page
  open(pilotPage)
end

local function switchVideoOff()
  local isOff = not isOutdated() and has(CONFIRMED) and not has(ON)
  change(SET_ON, nil, nil, isOff and OUTPUT_POWER_CUT or OUTPUT_OFF)
end

local function setPilotMode(value)
  if has(POWER_CUT) then
    say(RESULTS[7]) -- the EC restarts, and hangs when it does not find the OSD chip
  else
    changeEc(PILOT_MODE, value)
  end
end

local function makeMainPage()
  for row = 1, #BANDS do
    for channel = 1, 8 do
      local mhz = BANDS[row][channel + 1]
      add(mainPage, { x = 30 + (channel - 1) * 56, y = 40 + (row - 1) * 31, w = 53, h = 28, row = row,
                      text = tostring(mhz), mhz = mhz, action = function() change(SET_FREQUENCY, mhz) end })
    end
  end
  local y, row = 200, #BANDS + 1
  add(mainPage, { x = 30, y = y, w = 78, h = 32, row = row, text = "Type MHz", action = openKeypad })
  add(mainPage, { x = 112, y = y, w = 48, h = 32, row = row, text = "LEDs", action = function() open(ledPage) end })
  add(mainPage, { x = 164, y = y, w = 56, h = 32, row = row, text = "Pilots", action = openPilots })
  for power = 1, 4 do
    add(mainPage, { x = 224 + (power - 1) * 34, y = y, w = 31, h = 32, row = row, text = "P" .. power,
                    power = power, action = function() change(SET_POWER, nil, power) end })
  end
  add(mainPage, { x = 361, y = y, w = 55, h = 32, row = row, text = "ON", on = true,
                  action = function() change(SET_ON, nil, nil, OUTPUT_ON) end })
  add(mainPage, { x = 420, y = y, w = 55, h = 32, row = row, text = "OFF", on = false,
                  action = switchVideoOff })
end

local function makeKeypad()
  local keys = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "Del", "0", "OK" }
  for i = 1, #keys do
    local key = keys[i]
    local action = function() pressDigit(key) end
    if key == "Del" then
      action = function() typed = string.sub(typed, 1, -2) end
    elseif key == "OK" then
      action = acceptTyped
    end
    add(keypad, { x = 180 + (i - 1) % 3 * 82, y = 44 + math.floor((i - 1) / 3) * 47, w = 78, h = 43,
                  row = math.floor((i - 1) / 3) + 1, text = key, action = action })
  end
  add(keypad, { x = 30, y = 185, w = 120, h = 43, row = 5, text = "Cancel",
                action = function() open(mainPage) end })
end

-- The brightness and the pattern belong to the colors of a pilot, so these are sent again.
local function setLook()
  showPilot(SEASONS[shown.season][shown.pilot])
end

local function setSpeed()
  changeEc(PARAMETERS, look and LOOK_COLOR or led.color, SHOW_COLORS, 255, led.speed)
end

local LED_ROWS = {
  { name = "Color", key = "color", step = 1, min = FIRST_COLOR, max = LAST_COLOR, set = function() changeEc(COLOR, led.color) end },
  { name = "Brightness %", key = "brightness", step = 10, min = 10, max = 100, set = setLook },
  { name = "Pattern", key = "pattern", step = 1, min = SOLID, max = LAST_PATTERN, set = setLook },
  { name = "Speed", key = "speed", step = 5, min = 5, max = 255, set = setSpeed },
}

local function ledRowY(row)
  return 40 + (row - 1) * 38
end

local function addStep(row, x, text, step)
  local setting = LED_ROWS[row]
  add(ledPage, { x = x, y = ledRowY(row), w = 70, h = 32, row = row, text = text, action = function()
    led[setting.key] = math.max(setting.min, math.min(setting.max, led[setting.key] + step))
  end })
end

local function makeLedPage()
  for row = 1, #LED_ROWS do
    addStep(row, 130, "-", -LED_ROWS[row].step)
    addStep(row, 280, "+", LED_ROWS[row].step)
    add(ledPage, { x = 365, y = ledRowY(row), w = 110, h = 32, row = row, text = "Set", action = LED_ROWS[row].set })
  end
  local y, row = 200, #LED_ROWS + 1
  add(ledPage, { x = 4, y = y, w = 54, h = 32, row = row, text = "Back", action = function() open(mainPage) end })
  add(ledPage, { x = 62, y = y, w = 62, h = 32, row = row, text = "Pilots", action = openPilots })
  add(ledPage, { x = 128, y = y, w = 90, h = 32, row = row, text = "Next color",
                 action = function() changeEc(NEXT_COLOR) end })
  add(ledPage, { x = 222, y = y, w = 86, h = 32, row = row, text = "LEDs OFF", look = "off", action = switchLedsOff })
  add(ledPage, { x = 312, y = y, w = 78, h = 32, row = row, text = "Mode ON", pilotMode = 1,
                 action = function() setPilotMode(1) end })
  add(ledPage, { x = 394, y = y, w = 82, h = 32, row = row, text = "Mode OFF", pilotMode = 0,
                 action = function() setPilotMode(0) end })
end

local function isVisible(button)
  return button.power == nil or button.power <= (status and status.maxPower or 3)
end

-- --------------------------------------------------------------------- drawing

-- "confirmed": the VTX is there, "wanted": on its way.
local function stateOf(button)
  local on = button.on
  if request then
    if (button.mhz and request.what == SET_FREQUENCY and button.mhz == request.mhz)
        or (button.power and request.what == SET_POWER and button.power == request.power)
        or (on ~= nil and request.what == SET_ON and on == (request.on == OUTPUT_ON))
        or (button.pilotMode and request.setting == PILOT_MODE and button.pilotMode == request.value)
        or (button.look and button.look == request.look) then
      return "wanted"
    end
  end
  if button.pilotMode then
    return button.pilotMode == pilotMode and "confirmed" or nil
  elseif button.look then
    return button.look == look and "confirmed" or nil
  elseif has(POWER_CUT) and not isOutdated() then
    return on == false and "confirmed" or nil
  end
  if isOutdated() or not has(CONFIRMED) then
    return nil
  end
  if (button.mhz and button.mhz == status.mhz) or (button.power and button.power == status.power)
      or (on ~= nil and on == has(ON)) then
    return "confirmed"
  end
end

-- A rectangle that leans to the right by "slant" pixels.
local function drawSlanted(x, y, w, h, slant, color)
  local left, right, bottom = x + slant, x + w - 1 - slant, y + h - 1
  lcd.drawFilledTriangle(left, y, left, bottom, x, bottom, color)
  lcd.drawFilledTriangle(right, y, x + w - 1, y, right, bottom, color)
  lcd.drawFilledRectangle(left, y, right - left + 1, h, color)
end

local function drawButton(button, isSelected)
  local background, foreground = BUTTON, WHITE
  local state = stateOf(button)
  if state == "confirmed" then
    background, foreground = CONFIRMED_COLOR, BLACK
  elseif state == "wanted" then
    background, foreground = WANTED, BLACK
  end
  if isSelected then
    drawSlanted(button.x - 4, button.y - 3, button.w + 8, button.h + 6, 7, WHITE)
  end
  drawSlanted(button.x, button.y, button.w, button.h, 6, background)
  local size = button.h > 40 and MIDSIZE or 0
  local offset = button.h > 40 and 5 or button.h > 30 and 6 or 4
  lcd.drawText(button.x + math.floor(button.w / 2), button.y + offset, button.text, CENTER + size + foreground)
end

local function nameOf(mhz)
  for row = #BANDS, 1, -1 do
    for channel = 1, 8 do
      if BANDS[row][channel + 1] == mhz then
        return BANDS[row][1] .. channel .. "  "
      end
    end
  end
  return ""
end

local function describeChannel()
  if status.mhz == 0 then
    return "Channel unknown"
  end
  return nameOf(status.mhz) .. status.mhz .. " MHz"
end

local function headline()
  if page == ledPage then
    return "LEDs and pilot mode"
  elseif page == pilotPage then
    return "Season " .. SEASONS[shown.season].name .. "   " .. shown.pilot .. " / " .. #SEASONS[shown.season]
  elseif status == nil then
    return "Reading the VTX"
  elseif isOutdated() then
    return "Contact lost"
  elseif has(POWER_CUT) then
    return "Video power cut"
  elseif has(BUSY) then
    return "Changing"
  elseif not has(CONFIRMED) then
    return describeChannel() .. "  not confirmed"
  end
  return describeChannel() .. (status.power > 0 and "  P" .. status.power or "") .. (has(ON) and "  ON" or "  OFF")
end

local function footer()
  if note and request == nil and getTime() - noteTime > NOTE_LASTS then
    note = nil
  end
  local problem = isOutdated() and linkProblem()
  if problem then
    return problem
  elseif note then
    return note
  elseif page == keypad then
    return string.format("Type %d to %d MHz, then OK", MIN_MHZ, MAX_MHZ)
  elseif isOutdated() or has(ARMED) then
    return describeState()
  elseif page == ledPage then
    return "Brightness and Pattern are for the colors of " .. SEASONS[shown.season][shown.pilot][1]
  elseif page == pilotPage then
    return "Swipe or turn, then tap or ENTER" .. (#SEASONS > 1 and ".  PAGE: season" or "")
  end
  return describeState()
end

-- The edge of the red side at a height.
local function edgeAt(y)
  return 272 - math.floor(y * 100 / 238)
end

local function drawRedSide(top, bottom, color)
  local upper, lower = edgeAt(top), edgeAt(bottom)
  lcd.drawFilledTriangle(upper, top, upper, bottom, lower, bottom, color)
  lcd.drawFilledRectangle(upper, top, LCD_W - upper, bottom - top + 1, color)
end

local function drawBackground()
  lcd.clear(BACKGROUND)
  local top, bottom = edgeAt(0), edgeAt(237)
  lcd.drawFilledTriangle(top - 16, 0, top, 0, bottom, 237, STRIPE)
  lcd.drawFilledTriangle(top - 16, 0, bottom - 16, 237, bottom, 237, STRIPE)
  drawRedSide(0, 31, DARK_RED)
  drawRedSide(32, 237, RED)
  lcd.drawFilledTriangle(8, 16, 24, 9, 24, 23, RED)
end

-- ------------------------------------------------------------- the pilot page

local CARD = { x = 152, y = 38, w = 176, h = 189 }
local SMALL_PERCENT = 55
local SMALL = { left = 24, right = 359, y = 62, w = 97, h = 104 }

local pictures = {} -- by pilot: a bitmap, or false when there is none
local hasLoaded     -- one picture per run() at most, because the SD card is slow

local function pictureOf(pilot, season)
  if pictures[pilot] == nil and not hasLoaded then
    hasLoaded = true
    local picture = Bitmap.open(PICTURES .. season.name .. "/" .. string.lower(pilot[1]) .. ".png")
    pictures[pilot] = Bitmap.getSize(picture) > 0 and picture
  end
  return pictures[pilot]
end

local function colorOf(part)
  return lcd.RGB(part[1], part[2], part[3])
end

local function drawPilot(pilot, x, y, w, h, percent)
  local picture = pictureOf(pilot, SEASONS[shown.season])
  if picture then
    lcd.drawBitmap(picture, x, y, percent)
    return
  end
  lcd.drawFilledRectangle(x, y, w, h, BUTTON)
  lcd.drawFilledRectangle(x, y, w, math.floor(h / 4), colorOf(pilot.arms))
  lcd.drawFilledRectangle(x, y + h - math.floor(h / 4), w, math.floor(h / 4), colorOf(pilot.body))
  lcd.drawText(x + math.floor(w / 2), y + math.floor(h / 2) - 10, pilot[1], CENTER + WHITE)
end

-- The first pilot follows the last one.
local function neighbor(step)
  return (shown.pilot - 1 + step) % #SEASONS[shown.season] + 1
end

local function drawPart(x, name, part)
  lcd.drawText(x + 48, 176, name, CENTER + WHITE)
  drawSlanted(x, 198, 97, 28, 7, WHITE)
  drawSlanted(x + 3, 200, 91, 24, 6, colorOf(part))
end

local function drawPilotPage()
  local season = SEASONS[shown.season]
  local pilot = season[shown.pilot]
  local frame = WHITE
  if request and request.look == pilot then
    frame = WANTED
  elseif look == pilot then
    frame = CONFIRMED_COLOR
  end
  hasLoaded = false
  lcd.drawFilledRectangle(CARD.x - 4, CARD.y - 4, CARD.w + 8, CARD.h + 8, frame)
  drawPilot(pilot, CARD.x, CARD.y, CARD.w, CARD.h, 100)
  if #season > 1 then
    drawPilot(season[neighbor(-1)], SMALL.left, SMALL.y, SMALL.w, SMALL.h, SMALL_PERCENT)
    drawPilot(season[neighbor(1)], SMALL.right, SMALL.y, SMALL.w, SMALL.h, SMALL_PERCENT)
    lcd.drawFilledTriangle(6, 114, 18, 102, 18, 126, WHITE)
    lcd.drawFilledTriangle(473, 114, 461, 102, 461, 126, WHITE)
  end
  drawPart(SMALL.left, "Arms", pilot.arms)
  drawPart(SMALL.right, "Body", pilot.body)
end

local function changeSeason(step)
  shown.season = (shown.season - 1 + step) % #SEASONS + 1
  shown.pilot = 1
end

local function tapPilotPage(x)
  if x < CARD.x then
    shown.pilot = neighbor(-1)
  elseif x >= CARD.x + CARD.w then
    shown.pilot = neighbor(1)
  else
    setLook()
  end
end

local function handlePilotEvent(event, touchState)
  if event == EVT_VIRTUAL_EXIT then
    open(pageBeforePilots)
  elseif event == EVT_VIRTUAL_NEXT then
    shown.pilot = neighbor(1)
  elseif event == EVT_VIRTUAL_PREV then
    shown.pilot = neighbor(-1)
  elseif event == EVT_VIRTUAL_NEXT_PAGE then
    changeSeason(1)
  elseif event == EVT_VIRTUAL_PREV_PAGE then
    changeSeason(-1)
  elseif event == EVT_VIRTUAL_ENTER then
    setLook()
  elseif event == EVT_TOUCH_TAP and touchState then
    tapPilotPage(touchState.x)
  elseif event == EVT_TOUCH_SLIDE and touchState then
    if touchState.swipeLeft then
      shown.pilot = neighbor(1)
    elseif touchState.swipeRight then
      shown.pilot = neighbor(-1)
    end
  end
end

-- ------------------------------------------------------------------ every page

local function draw()
  drawBackground()
  lcd.drawText(32, 6, "CTM VTX", BOLD + WHITE)
  lcd.drawText(LCD_W - 8, 6, headline(), RIGHT + WHITE)
  if page == mainPage then
    for row = 1, #BANDS do
      lcd.drawText(10, 44 + (row - 1) * 31, BANDS[row][1], BOLD + WHITE)
    end
  elseif page == ledPage then
    for row = 1, #LED_ROWS do
      lcd.drawText(10, ledRowY(row) + 6, LED_ROWS[row].name, BOLD + WHITE)
      drawSlanted(204, ledRowY(row), 72, 32, 6, BACKGROUND)
      lcd.drawText(240, ledRowY(row) + 6, tostring(led[LED_ROWS[row].key]), CENTER + WHITE)
    end
  elseif page == pilotPage then
    drawPilotPage()
  else
    lcd.drawText(30, 60, typed .. string.rep("_", 4 - #typed), DBLSIZE + WHITE)
    lcd.drawText(30, 110, "MHz", WHITE)
  end
  for i = 1, #page do
    if isVisible(page[i]) then
      drawButton(page[i], i == cursor[page])
    end
  end
  lcd.drawFilledTriangle(10, 246, 10, 260, 22, 253, RED)
  lcd.drawText(30, 244, footer(), WHITE)
end

-- ----------------------------------------------------------------------- input

local function move(direction)
  local index = cursor[page]
  repeat
    index = (index - 1 + direction) % #page + 1
  until isVisible(page[index])
  cursor[page] = index
end

-- To the first button of the next row, or of the previous one.
local function moveRow(direction)
  local rows = page[#page].row
  local row = (page[cursor[page]].row - 1 + direction) % rows + 1
  for i = 1, #page do
    if page[i].row == row then
      cursor[page] = i
      return
    end
  end
end

local function press(index)
  cursor[page] = index
  page[index].action()
end

local function touched(x, y)
  for i = 1, #page do
    local b = page[i]
    if isVisible(b) and x >= b.x and x < b.x + b.w and y >= b.y and y < b.y + b.h then
      press(i)
      return
    end
  end
end

-- Returns true to leave the script.
local function handleEvent(event, touchState)
  if event == nil or event == 0 then
    return false
  elseif page == pilotPage then
    handlePilotEvent(event, touchState)
  elseif event == EVT_VIRTUAL_EXIT then
    if page == mainPage then
      return true
    end
    open(mainPage)
  elseif event == EVT_VIRTUAL_NEXT then
    move(1)
  elseif event == EVT_VIRTUAL_PREV then
    move(-1)
  elseif event == EVT_VIRTUAL_NEXT_PAGE then
    moveRow(1)
  elseif event == EVT_VIRTUAL_PREV_PAGE then
    moveRow(-1)
  elseif event == EVT_VIRTUAL_ENTER then
    press(cursor[page])
  elseif event == EVT_TOUCH_TAP and touchState then
    touched(touchState.x, touchState.y)
  end
  return false
end

local function init()
  transmitterTime = getTime()
  requestNumber = getTime() % 255 + 1 -- not where the last run started
  makeMainPage()
  makeKeypad()
  makeLedPage()
end

local function run(event, touchState)
  talk()
  if handleEvent(event, touchState) then
    return 1
  end
  draw()
  return 0
end

return { init = init, run = run }
