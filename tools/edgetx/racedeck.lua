-- TNS|DRL Race Deck|TNE
-- The remote control of a DRL Racer4 with the CTM receiver (firmware 1.4.0 or newer), over the
-- ELRS radio link: the channel, the power and the output of its VTX, and the colors of its
-- LEDs. When it opens, it asks for the VTX's current frequency.
--
-- The LED page gives the LEDs the color of a pilot of a season or any other built-in color, and has the
-- pilot mode. All of it goes through the drone's EC, which cannot tell what is set now, so the
-- receiver remembers the LEDs.
--
-- Copy this file to /SCRIPTS/TOOLS/ on the SD card, and drone.png to /SCRIPTS/RACEDECK/. Start "DRL
-- Race Deck" from the Tools page. For radios with a color screen of any size, EdgeTX 2.6 or newer.
--
-- The seasons and the pilots come from the folders on the SD card, nothing here has to change:
--   /SCRIPTS/RACEDECK/<season>/<number of a color> <any text>/<name of the pilot>.png
-- such as /SCRIPTS/RACEDECK/2025/54 Red-Blue Half-Arm/AlexFPV.png, best with 176 x 189 pixels. The numbers
-- are those of COLORS below.
--
-- Wheel: move   ENTER: choose   PAGE: next row, or from a list to the buttons   RTN: back.
-- Touch works too.

if not lcd.RGB then -- a black and white screen
  return { run = function(event)
    lcd.clear()
    lcd.drawText(2, 2, "DRL Race Deck", 0)
    lcd.drawText(2, 24, "Needs a color screen", 0)
    return event == EVT_VIRTUAL_EXIT and 1 or 0
  end }
end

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

local FOLDER = "/SCRIPTS/RACEDECK" -- of the pictures. The radio does not open a folder with a / at the end

-- The look: carbon black and red, split by a steep diagonal. Red only decorates. White frames
-- the selected button, yellow is on its way, green is confirmed.
--
-- On a TX16S with EdgeTX 2.6, filled rectangles in a color with a red of 239 or more from
-- lcd.RGB() stayed invisible. Those with the constant WHITE, and with less red, were fine. So
-- no color here has more red than 0xD0, except WHITE.
local MAX_RED = 0xD0
local function rgb(red, green, blue)
  if red == 255 and green == 255 and blue == 255 then
    return WHITE
  end
  return lcd.RGB(math.min(red, MAX_RED), green, blue)
end

local BACKGROUND = rgb(0x0A, 0x0A, 0x0C)
local STRIPE = rgb(0x3A, 0x3B, 0x40)
local RED = rgb(0xD0, 0x12, 0x2C)
local DARK_RED = rgb(0x8C, 0x0A, 0x1C)
local BUTTON = rgb(0x2E, 0x30, 0x37)
local WANTED = rgb(0xD0, 0xAC, 0x10)
local CONFIRMED_COLOR = rgb(0x2E, 0xCC, 0x71)
local LED_OFF = rgb(0x1C, 0x1D, 0x22)

-- What the LED controller does with the two colors of an entry.
local SOLID = 1    -- the arms have the first, the body the second
local BLINK = 2    -- the same, and the body blinks
local SWAP = 4     -- the same, and they swap all the time
local CROSS = 5    -- two arms have the first, the other two and the body the second, and they swap
local HALVES = 6   -- the outer half of each arm has the first, the inner half and the body the second, and they swap
local DISCO = 7    -- the arms flash, the body sparkles
local SPARKLE = 10 -- everything sparkles

-- How the colors look on the screen, chosen to match their names. DRL's own values for the LEDs, behind each,
-- look different here: red with a little green is amber on an LED, but red on a screen.
local SHOWN = {
  RED = rgb(0xD0, 0x00, 0x00),                -- 255, 0, 0
  DIM_RED = rgb(0x40, 0x00, 0x00),            -- 64, 0, 0
  MAROON = rgb(0x68, 0x04, 0x18),             -- 73, 1, 3
  SALMON = rgb(0xD0, 0x48, 0x30),             -- 255, 7, 0
  ORANGE = rgb(0xD0, 0x58, 0x00),             -- 255, 24, 0
  AMBER = rgb(0xD0, 0x88, 0x00),              -- 255, 48, 0
  YELLOW = rgb(0xD0, 0xB8, 0x00),             -- 255, 129, 0
  LIME = rgb(0x98, 0xF8, 0x00),               -- 51, 255, 0
  GREEN = rgb(0x00, 0xC8, 0x00),              -- 0, 255, 0
  TEAL = rgb(0x00, 0xC8, 0x98),               -- 0, 255, 96
  LIGHT_BLUE = rgb(0x30, 0xD0, 0xFF),         -- 0, 220, 241
  BLUE = rgb(0x00, 0x68, 0xFF),               -- 0, 51, 255
  DARK_BLUE = rgb(0x00, 0x00, 0xB0),          -- 0, 0, 255
  BRIGHTER_DARK_BLUE = rgb(0x00, 0x00, 0xF0), -- 0, 0, 255
  BLUE_PURPLE = rgb(0x58, 0x00, 0xFF),        -- 64, 0, 255
  VIOLET = rgb(0x90, 0x30, 0xFF),             -- 129, 10, 255
  PURPLE = rgb(0xB0, 0x00, 0xC8),             -- 255, 0, 255
  HOT_PINK = rgb(0xD0, 0x10, 0xB0),           -- 239, 8, 255
  PINK = rgb(0xD0, 0x58, 0x90),               -- 255, 0, 77
  BRIGHTER_PINK = rgb(0xD0, 0x78, 0xA8),      -- 255, 0, 77
  WHITE = WHITE,                              -- 255, 255, 255
  DIM_WHITE = rgb(0x40, 0x40, 0x40),          -- 64, 64, 64
  DARK = rgb(0x00, 0x00, 0x00),               -- off, or almost
}

-- The colors that DRL has built into the LED controller, and the pattern. The LED controller also has
-- a brightness for each. Nothing but the names and how they are shown can be changed.
local COLORS = {
  [3] = { "Red", SHOWN.RED, SHOWN.RED, SOLID },
  [4] = { "Red, White Blinking", SHOWN.RED, SHOWN.WHITE, BLINK },
  [5] = { "Red Half-Arm", SHOWN.RED, SHOWN.DARK, HALVES },
  [6] = { "White", SHOWN.WHITE, SHOWN.WHITE, SOLID },
  [7] = { "White Half-Arm", SHOWN.WHITE, SHOWN.DARK, HALVES },
  [8] = { "Maroon", SHOWN.MAROON, SHOWN.MAROON, SOLID },
  [9] = { "Maroon, White Blinking", SHOWN.MAROON, SHOWN.WHITE, BLINK },
  [10] = { "Violet", SHOWN.VIOLET, SHOWN.VIOLET, SOLID },
  [11] = { "Violet, White Blinking", SHOWN.VIOLET, SHOWN.WHITE, BLINK },
  [12] = { "Purple", SHOWN.PURPLE, SHOWN.PURPLE, SOLID },
  [13] = { "Purple, White Blinking", SHOWN.PURPLE, SHOWN.WHITE, BLINK },
  [14] = { "Blue Purple", SHOWN.BLUE_PURPLE, SHOWN.BLUE_PURPLE, SOLID },
  [15] = { "Blue Purple, White Blinking", SHOWN.BLUE_PURPLE, SHOWN.WHITE, BLINK },
  [16] = { "Purple Half-Arm", SHOWN.PURPLE, SHOWN.DARK, HALVES },
  [17] = { "Violet, Purple Blinking", SHOWN.VIOLET, SHOWN.PURPLE, BLINK },
  [18] = { "Dark Blue", SHOWN.DARK_BLUE, SHOWN.DARK_BLUE, SOLID },
  [19] = { "Dark Blue, White Blinking", SHOWN.DARK_BLUE, SHOWN.WHITE, BLINK },
  [20] = { "Blue", SHOWN.BLUE, SHOWN.BLUE, SOLID },
  [21] = { "Blue, White Blinking", SHOWN.BLUE, SHOWN.WHITE, BLINK },
  [22] = { "Brighter Dark Blue", SHOWN.BRIGHTER_DARK_BLUE, SHOWN.BRIGHTER_DARK_BLUE, SOLID },
  [23] = { "Brighter Dark Blue, White Blinking", SHOWN.BRIGHTER_DARK_BLUE, SHOWN.WHITE, BLINK },
  [24] = { "Dark Blue Half-Arm", SHOWN.DARK_BLUE, SHOWN.DARK, HALVES },
  [25] = { "Light Blue", SHOWN.LIGHT_BLUE, SHOWN.LIGHT_BLUE, SOLID },
  [26] = { "Light Blue, White Blinking", SHOWN.LIGHT_BLUE, SHOWN.WHITE, BLINK },
  [27] = { "Teal", SHOWN.TEAL, SHOWN.TEAL, SOLID },
  [28] = { "Teal, White Blinking", SHOWN.TEAL, SHOWN.WHITE, BLINK },
  [29] = { "Green", SHOWN.GREEN, SHOWN.GREEN, SOLID },
  [30] = { "Green, White Blinking", SHOWN.GREEN, SHOWN.WHITE, BLINK },
  [31] = { "Lime Green, White Blinking", SHOWN.LIME, SHOWN.WHITE, BLINK },
  [32] = { "Lime Green Half-Arm", SHOWN.LIME, SHOWN.DARK, HALVES },
  [33] = { "Lime Green", SHOWN.LIME, SHOWN.LIME, SOLID },
  [34] = { "Lime Green/White Half-Arm", SHOWN.LIME, SHOWN.WHITE, HALVES },
  [35] = { "Yellow", SHOWN.YELLOW, SHOWN.YELLOW, SOLID },
  [36] = { "Yellow, White Blinking", SHOWN.YELLOW, SHOWN.WHITE, BLINK },
  [37] = { "Yellow Half-Arm", SHOWN.YELLOW, SHOWN.DARK, HALVES },
  [38] = { "Amber", SHOWN.AMBER, SHOWN.AMBER, SOLID },
  [39] = { "Amber, White Blinking", SHOWN.AMBER, SHOWN.WHITE, BLINK },
  [40] = { "Amber Half-Arm", SHOWN.AMBER, SHOWN.DARK, HALVES },
  [41] = { "Orange", SHOWN.ORANGE, SHOWN.ORANGE, SOLID },
  [42] = { "Orange, White Blinking", SHOWN.ORANGE, SHOWN.WHITE, BLINK },
  [43] = { "Salmon", SHOWN.SALMON, SHOWN.SALMON, SOLID },
  [44] = { "Salmon, White Blinking", SHOWN.SALMON, SHOWN.WHITE, BLINK },
  [45] = { "Pink", SHOWN.PINK, SHOWN.PINK, SOLID },
  [46] = { "Pink, White Blinking", SHOWN.PINK, SHOWN.WHITE, BLINK },
  [47] = { "Pink, White Body", SHOWN.PINK, SHOWN.WHITE, SOLID },
  [48] = { "Brighter Pink, White Blinking", SHOWN.BRIGHTER_PINK, SHOWN.WHITE, BLINK },
  [49] = { "Pink Half-Arm", SHOWN.PINK, SHOWN.DARK, HALVES },
  [50] = { "Hot Pink", SHOWN.HOT_PINK, SHOWN.HOT_PINK, SOLID },
  [51] = { "Hot Pink, White Blinking", SHOWN.HOT_PINK, SHOWN.WHITE, BLINK },
  [52] = { "Red/White Alternating", SHOWN.RED, SHOWN.WHITE, SWAP },
  [53] = { "Blue/Yellow Alternating", SHOWN.BLUE, SHOWN.YELLOW, SWAP },
  [54] = { "Red/Blue Half-Arm", SHOWN.RED, SHOWN.BLUE, HALVES },
  [55] = { "Red/White X", SHOWN.RED, SHOWN.WHITE, CROSS },
  [56] = { "Blue/Yellow X", SHOWN.BLUE, SHOWN.YELLOW, CROSS },
  [57] = { "Red/Blue X", SHOWN.RED, SHOWN.BLUE, CROSS },
  [58] = { "Purple/Yellow Half-Arm", SHOWN.PURPLE, SHOWN.YELLOW, HALVES },
  [59] = { "Purple/Yellow X", SHOWN.PURPLE, SHOWN.YELLOW, CROSS },
  [60] = { "Lime Green/White X", SHOWN.LIME, SHOWN.WHITE, CROSS },
  [61] = { "Green/Blue X", SHOWN.BLUE, SHOWN.GREEN, CROSS },
  [62] = { "White Disco", SHOWN.WHITE, SHOWN.WHITE, DISCO },
  [63] = { "Green Disco", SHOWN.GREEN, SHOWN.GREEN, DISCO },
  [64] = { "Blue Disco", SHOWN.BLUE, SHOWN.BLUE, DISCO },
  [65] = { "Green/Blue Disco", SHOWN.GREEN, SHOWN.BLUE, DISCO },
  [66] = { "White Starlight", SHOWN.WHITE, SHOWN.WHITE, SPARKLE },
  [68] = { "Red, Dimmed", SHOWN.DIM_RED, SHOWN.DIM_RED, SOLID },
  [69] = { "White, Dimmed", SHOWN.DIM_WHITE, SHOWN.DIM_WHITE, SOLID },
  [70] = { "Purple/White Half-Arm", SHOWN.PURPLE, SHOWN.WHITE, HALVES },
  [71] = { "Yellow/Orange Half-Arm", SHOWN.YELLOW, SHOWN.ORANGE, HALVES },
  [72] = { "Yellow/White Half-Arm", SHOWN.YELLOW, SHOWN.WHITE, HALVES },
  [73] = { "Light Blue/White Half-Arm", SHOWN.LIGHT_BLUE, SHOWN.WHITE, HALVES },
  [74] = { "Green/Yellow Half-Arm", SHOWN.GREEN, SHOWN.YELLOW, HALVES },
}

-- ------------------------------ frames, see vtx_remote.h, ec_remote.h and ec_settings.h

local FRAME_TYPE = 0x7E
local RECEIVER = 0xEC
local TRANSMITTER = 0xEE
local THIS_SCRIPT = 0xEF

local GET, SET, STATUS = 0x10, 0x11, 0x90
local SET_FREQUENCY, SET_POWER, SET_ON = 1, 2, 4
local EC_SET, EC_RESULT = 0x12, 0x91
local ASK_LEDS, COLOR, PILOT_MODE, LEDS_ON = 0, 2, 5, 7
local BUSY, ANSWERS, CONFIRMED, ON, TRANSMITTING, ARMED = 1, 2, 4, 8, 16, 32
local FIRST_COLOR, LAST_COLOR = 3, 74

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
}

local EC_RESULTS = {
  [1] = RESULTS[1],
  [2] = RESULTS[2],
  [3] = "The EC does not answer",
  [4] = "The EC is still busy, try again",
}

local NEEDS_FIRMWARE = "No answer. Does the receiver have firmware 1.4.0?"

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
local leds                    -- their color and whether they are on, nil until the receiver has told
local askedLedsTime = -REPEAT_AFTER

local isCrossfire = true      -- whether the radio's module speaks CRSF
local openedTime = 0          -- when the script was started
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
  if status == nil then -- a press by accident right after opening must not change a channel nobody has seen yet
    say("Asking the receiver, try again")
    return
  end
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

local function changeEc(setting, value)
  start({ setting = setting, value = value }, { EC_SET, setting, value })
end

-- With a text when it did not work. When it did, the button has turned green.
local function finish(problem)
  request = nil
  if problem then
    say(problem)
  else
    note = nil
  end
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
    return getTime() - openedTime > GIVE_UP_AFTER and "No answer from the receiver" or "Asking the receiver"
  elseif isOutdated() then
    return "No answer from the receiver"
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

local startAtCurrentChannel -- see below

local function handleStatus(data)
  local number, result = data[4], data[5]
  status = { flags = data[6], mhz = data[7] + data[8] * 256, power = bit32.band(data[9], 15),
             maxPower = bit32.rshift(data[9], 4) }
  statusTime = getTime()
  startAtCurrentChannel()
  if request == nil or number ~= request.number then
    return -- an answer to GET or to something older
  end
  request.isAccepted = true
  if result ~= 0 then
    finish(RESULTS[result] or ("Error " .. result))
  elseif has(BUSY) then
    say("Waiting for the VTX")
  elseif has(CONFIRMED) then
    finish()
  end
end

local function handleEcResult(data)
  local number, result = data[4], data[5]
  leds = { color = data[6], isOn = data[7] == 1 }
  if request == nil or number ~= request.number then
    return
  elseif result ~= 0 then
    finish(EC_RESULTS[result] or ("Error " .. result))
    return
  elseif request.setting == PILOT_MODE then
    pilotMode = request.value
  end
  finish()
end

local function readAnswers()
  local frameType, data = crossfireTelemetryPop()
  while frameType do
    if frameType == FRAME_TYPE and data[2] == RECEIVER and data[3] == STATUS and data[9] then
      handleStatus(data)
    elseif frameType == FRAME_TYPE and data[2] == RECEIVER and data[3] == EC_RESULT and data[7] then
      handleEcResult(data)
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
    return NEEDS_FIRMWARE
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
  elseif now - lastSendTime >= REPEAT_AFTER
      and (isOutdated() or not has(CONFIRMED) or now - statusTime >= REFRESH_AFTER) then
    send({ GET })
  elseif leds == nil and not isOutdated() and now - askedLedsTime >= REPEAT_AFTER then
    if push(FRAME_TYPE, RECEIVER, { EC_SET, 0, ASK_LEDS, 0 }) then
      askedLedsTime = now -- a time of its own, so that the VTX's status does not have to wait
    end
  end
  if now - askedTransmitterTime >= ASK_TRANSMITTER_EVERY then
    askTransmitter()
  end
end

-- ------------------------------------------------------------------ the screen

-- Two layouts: one for 480 x 272 pixels, and an upright one for 320 x 480. They stretch to the
-- screen of the radio. Everything that comes from LAYOUT is in the pixels of the layout, and atX()
-- and atY() turn it into those of the screen.
local IS_UPRIGHT = LCD_H > LCD_W
local IS_ORIGINAL_SIZE = LCD_W == 480 and LCD_H == 272

local LAYOUT
if IS_UPRIGHT then
  LAYOUT = {
    width = 320, height = 480, header = 58, footer = 446, edge = 210, lean = 70,
    title = { x = 32, y = 0, w = 280, h = 32 },
    headline = { x = 8, y = 28, w = 304, h = 28 },
    band = function(band) return { x = 8 + (band - 1) * 62, y = 62, w = 56, h = 22 } end,
    channel = function(band, channel) return 8 + (band - 1) * 62, 86 + (channel - 1) * 33, 56, 29 end,
    typeMhz = { x = 8, y = 356, w = 148, h = 36 },
    leds = { x = 164, y = 356, w = 148, h = 36 },
    power = { x = 8, y = 402, w = 34, h = 36, step = 38 },
    vtx = { x = 164, y = 402, w = 148, h = 36 },
    secondRow = 1,
    key = { x = 20, y = 130, w = 88, h = 54, columnStep = 96, rowStep = 62 },
    cancel = { x = 20, y = 384, w = 280, h = 48 },
    typed = { x = 20, y = 66, w = 180, h = 56 },
    unit = { x = 210, y = 66, w = 90, h = 56 },
    seasons = { x = 8, y = 66, w = 143, h = 44, columnStep = 151, rowStep = 52, columns = 2, rows = 4 },
    ledButtons = {
      { x = 8, y = 284, w = 148, h = 40 },
      { x = 164, y = 284, w = 148, h = 40 },
      { x = 8, y = 334, w = 148, h = 40 },
      { x = 164, y = 334, w = 148, h = 40 },
      { x = 8, y = 384, w = 304, h = 40 },
    },
    drone = { x = 160, y = 124, scale = 0.75 },
    pilots = { x = 8, y = 194, w = 94, h = 97, columnStep = 100, rowStep = 103, columns = 3, rows = 2 },
    colors = { x = 9, y = 194, w = 30, h = 21, columnStep = 34, rowStep = 25 },
    setColor = { x = 8, y = 404, w = 184, h = 34 },
    back = { x = 200, y = 404, w = 112, h = 34 },
  }
else
  LAYOUT = {
    width = 480, height = 272, header = 32, footer = 238, edge = 272, lean = 100,
    title = { x = 32, y = 0, w = 158, h = 32 },
    headline = { x = 196, y = 0, w = 276, h = 32 },
    band = function(band) return { x = 10, y = 40 + (band - 1) * 31, w = 18, h = 28 } end,
    channel = function(band, channel) return 30 + (channel - 1) * 56, 40 + (band - 1) * 31, 53, 28 end,
    typeMhz = { x = 30, y = 200, w = 78, h = 32 },
    leds = { x = 112, y = 200, w = 108, h = 32 },
    power = { x = 224, y = 200, w = 31, h = 32, step = 34 },
    vtx = { x = 361, y = 200, w = 114, h = 32 },
    secondRow = 0,
    key = { x = 180, y = 44, w = 78, h = 43, columnStep = 82, rowStep = 47 },
    cancel = { x = 30, y = 185, w = 120, h = 43 },
    typed = { x = 30, y = 60, w = 140, h = 44 },
    unit = { x = 30, y = 110, w = 140, h = 24 },
    seasons = { x = 8, y = 38, w = 154, h = 43, columnStep = 160, rowStep = 49, columns = 2, rows = 4 },
    ledButtons = {
      { x = 344, y = 38, w = 130, h = 33 },
      { x = 344, y = 77, w = 130, h = 33 },
      { x = 344, y = 116, w = 130, h = 33 },
      { x = 344, y = 155, w = 130, h = 33 },
      { x = 344, y = 194, w = 130, h = 33 },
    },
    drone = { x = 119, y = 117, scale = 1 },
    pilots = { x = 246, y = 38, w = 71, h = 91, columnStep = 76, rowStep = 97, columns = 3, rows = 2 },
    colors = { x = 246, y = 38, w = 22, h = 21, columnStep = 26, rowStep = 25 },
    setColor = { x = 8, y = 204, w = 136, h = 28 },
    back = { x = 150, y = 204, w = 80, h = 28 },
  }
end

local SCALE_X, SCALE_Y = LCD_W / LAYOUT.width, LCD_H / LAYOUT.height
local SCALE = math.min(SCALE_X, SCALE_Y)

local function atX(x)
  return math.floor(x * SCALE_X + 0.5)
end

local function atY(y)
  return math.floor(y * SCALE_Y + 0.5)
end

-- For what must not disappear or get out of shape: frames, margins and slants.
local function thick(pixels)
  return math.max(1, math.floor(pixels * SCALE + 0.5))
end

local HEADER, FOOTER = atY(LAYOUT.header), atY(LAYOUT.footer) -- where the one ends and the other begins

-- On the screen. The edges are rounded, not the size, so that the gaps stay even.
local function placed(x, y, w, h)
  local left, top = atX(x), atY(y)
  return left, top, atX(x + w) - left, atY(y + h) - top
end

-- From small to large, with the height that a line may have in the layout. BOLD is a font of its own
-- in EdgeTX, not to be added to a size.
local FONTS = { TINSIZE or SMLSIZE, SMLSIZE, 0, MIDSIZE, DBLSIZE }
local LINE_HEIGHTS = { 12, 17, 21, 31, 41 }
local fittedTexts, fittedCount = {}, 0

-- The font for a text in a space on the screen: the wanted one, a larger one when the radio's fonts
-- are small for its screen, or a smaller one when it does not fit. In the end the text gets shorter.
local function fit(text, font, w, h)
  local key = font .. " " .. w .. " " .. h .. " " .. text
  local fitted = fittedTexts[key]
  if fitted then
    return fitted
  end
  local size = 3
  for i = 1, #FONTS do
    if FONTS[i] == font then
      size = i
    end
  end
  local limit = LINE_HEIGHTS[size] * SCALE
  local width, height = lcd.sizeText(text, font)
  local wantedHeight = height
  while size < #FONTS and not IS_ORIGINAL_SIZE do
    local largerWidth, largerHeight = lcd.sizeText(text, FONTS[size + 1])
    if largerHeight > limit or largerHeight > h or largerWidth > w then
      break
    end
    size = size + 1
    font, width, height = FONTS[size], largerWidth, largerHeight
  end
  while size > 1 and (width > w or height > h) do
    size = size - 1
    font = FONTS[size]
    width, height = lcd.sizeText(text, font)
  end
  local short = text
  while width > w and #short > 1 do
    local shorter = string.gsub(short, "[^\128-\191][\128-\191]*$", "") -- a whole letter, also one of several bytes
    short = shorter ~= short and shorter or string.sub(short, 1, -2)
    width = lcd.sizeText(short .. "..", font)
  end
  if short ~= text then
    text = short .. ".."
  end
  if fittedCount >= 200 then
    fittedTexts, fittedCount = {}, 0
  end
  fittedCount = fittedCount + 1
  fitted = { text = text, font = font, height = height, lower = math.floor((wantedHeight - height) / 2) }
  fittedTexts[key] = fitted
  return fitted
end

-- A text in a space on the screen, in the middle of its height. In the original size it is "offset" pixels from
-- the top.
local function drawTextIn(x, y, w, h, offset, text, font, color, align)
  local anchor = align == CENTER and x + math.floor(w / 2) or align == RIGHT and x + w or x
  if IS_ORIGINAL_SIZE then -- made for it, only the names of seasons and pilots can be too long
    local fitted = fit(text, font, w + 6, LCD_H)
    text, font, offset = fitted.text, fitted.font, offset + fitted.lower
  else
    local fitted = fit(text, font, w, h)
    text, font, offset = fitted.text, fitted.font, math.max(0, math.floor((h - fitted.height) / 2))
  end
  lcd.drawText(anchor, y + offset, text, (align or 0) + font + color)
end

local function drawTextAt(place, offset, text, font, align)
  local x, y, w, h = placed(place.x, place.y, place.w, place.h)
  drawTextIn(x, y, w, h, offset, text, font, WHITE, align)
end

-- ------------------------------------------------------------- buttons on pages

-- A page is a list of buttons: x, y, w, h, text, action, and optionally what it stands for: mhz,
-- power, pilotMode, color, or "switch" for one that turns "VTX" or "LEDs" on and off. "row" is
-- what PAGE jumps over.
local mainPage = {}
local keypad = {}
local ledPage = {}
local pilotPage = {}
local colorPage = {}
local page = mainPage
local cursor = { [mainPage] = 1, [keypad] = 1, [ledPage] = 1, [pilotPage] = 1, [colorPage] = 1 }
local typed = ""

local function add(target, button)
  target[#target + 1] = button
end

-- Puts a button on a page, with its place in the pixels of the layout.
local function addAt(target, place, button)
  button.x, button.y, button.w, button.h = placed(place.x, place.y, place.w, place.h)
  button.layoutHeight = place.h
  add(target, button)
end

local function open(target)
  page = target
end

local hasMoved = false -- whether the user has selected anything yet
local askedToSwitchOff -- when the first press on "VTX ON" was, nil when it is over

-- Until the user moves the selection, it is on the channel that is set, so that ENTER by accident changes
-- nothing. For a channel that is not in the table, or not known yet, it is on "Type MHz".
function startAtCurrentChannel()
  if hasMoved then
    return
  end
  local current
  for i = 1, #mainPage do
    if mainPage[i].mhz == status.mhz or mainPage[i].opensKeypad and not current then
      current = i
    end
  end
  cursor[mainPage] = current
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

-- Returns whether the VTX or the LEDs are on, or will be after the change on its way. nil: not known.
local function isOn(what)
  if request and what == "VTX" and request.what == SET_ON then
    return request.on == 1, true
  elseif request and what == "LEDs" and request.setting == LEDS_ON then
    return request.value == 1, true
  elseif what == "VTX" then
    if status then
      return has(ON)
    end
  elseif leds then
    return leds.isOn
  end
end

local function toggle(what)
  local on, isOnItsWay = isOn(what)
  if isOnItsWay then
    return -- pressed twice
  elseif on == nil or (what == "VTX" and isOutdated()) then
    say(what == "LEDs" and not isOutdated() and NEEDS_FIRMWARE or "Asking the receiver, try again")
  elseif what == "VTX" then
    if on and not has(ARMED) and not (askedToSwitchOff and getTime() - askedToSwitchOff <= NOTE_LASTS) then
      askedToSwitchOff = getTime()
      say("Press again to switch the video off")
      return
    end
    askedToSwitchOff = nil
    change(SET_ON, nil, nil, on and 0 or 1)
  else
    changeEc(LEDS_ON, on and 0 or 1)
  end
end

local function makeMainPage()
  for band = 1, #BANDS do
    for channel = 1, 8 do
      local mhz = BANDS[band][channel + 1]
      local x, y, w, h = LAYOUT.channel(band, channel)
      addAt(mainPage, { x = x, y = y, w = w, h = h },
            { row = band, text = tostring(mhz), mhz = mhz, action = function() change(SET_FREQUENCY, mhz) end })
    end
  end
  local row = #BANDS + 1
  addAt(mainPage, LAYOUT.typeMhz, { row = row, text = "Type MHz", opensKeypad = true, action = openKeypad })
  addAt(mainPage, LAYOUT.leds, { row = row, text = "LEDs", action = function() open(ledPage) end })
  row = row + LAYOUT.secondRow
  local place = LAYOUT.power
  for power = 1, 4 do
    addAt(mainPage, { x = place.x + (power - 1) * place.step, y = place.y, w = place.w, h = place.h },
          { row = row, text = "P" .. power, power = power, action = function() change(SET_POWER, nil, power) end })
  end
  addAt(mainPage, LAYOUT.vtx, { row = row, text = "VTX", switch = "VTX", action = function() toggle("VTX") end })
end

local function makeKeypad()
  local keys = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "Del", "0", "OK" }
  local place = LAYOUT.key
  for i = 1, #keys do
    local key = keys[i]
    local action = function() pressDigit(key) end
    if key == "Del" then
      action = function() typed = string.sub(typed, 1, -2) end
    elseif key == "OK" then
      action = acceptTyped
    end
    local column, row = (i - 1) % 3, math.floor((i - 1) / 3)
    addAt(keypad, { x = place.x + column * place.columnStep, y = place.y + row * place.rowStep, w = place.w,
                    h = place.h },
          { row = row + 1, text = key, action = action })
  end
  addAt(keypad, LAYOUT.cancel, { row = 5, text = "Cancel", action = function() open(mainPage) end })
end

local function setColor(color)
  changeEc(COLOR, color)
end

-- The one that the LEDs have, or will have after the change on its way. nil: not known.
local function currentColor()
  if request and request.setting == COLOR then
    return request.value
  end
  return leds and COLORS[leds.color] and leds.color
end

-- The color page and the pilot page have the drone on the left. It shows page.previewed, one of the
-- buttons with a color.
local function preview(target, index)
  cursor[target] = index
  target.previewed = target[index]
end

-- Starts at the color that the LEDs have, or else where it was.
local function openAtCurrentColor(target)
  local color = currentColor()
  for i = 1, #target do
    if color and target[i].color == color then
      preview(target, i)
      break
    end
  end
  open(target)
end

local function addPreviewButtons(target, row, previous)
  addAt(target, LAYOUT.setColor, { row = row, text = "Set color", isPreviewed = true,
                                   action = function() setColor(target.previewed.color) end })
  addAt(target, LAYOUT.back, { row = row, text = "Back", action = function() open(previous) end })
end

-- The first buttons of a page can be a list with more rows than fit, page.list. It has the number of
-- buttons, their places as in LAYOUT, and the rows scrolled away.
local function makeList(place, count)
  return { place = place, columns = place.columns, rows = place.rows, count = count, scrolled = 0 }
end

local function placeList(target)
  local list, place = target.list, target.list.place
  for i = 1, list.count do
    local row = math.floor((i - 1) / list.columns)
    local button = target[i]
    button.x, button.y, button.w, button.h = placed(place.x + (i - 1) % list.columns * place.columnStep,
                                                    place.y + (row - list.scrolled) * place.rowStep, place.w, place.h)
    button.layoutHeight = place.h
    button.row = row + 1
    button.isHidden = row < list.scrolled or row >= list.scrolled + list.rows
  end
end

local function rowsOf(list)
  return math.ceil(list.count / list.columns)
end

local function scroll(target, rows)
  local list = target.list
  list.scrolled = math.max(0, math.min(list.scrolled + rows, rowsOf(list) - list.rows))
  placeList(target)
end

local function scrollTo(target, index)
  local list = target.list
  if list and index <= list.count then
    local hidden = target[index].row - 1 - list.scrolled
    if hidden < 0 then
      scroll(target, hidden)
    elseif hidden >= list.rows then
      scroll(target, hidden - list.rows + 1)
    end
  end
end

-- The names in a folder of the SD card in alphabetical order. A folder that is not there is empty.
local function namesIn(folder)
  local names = {}
  for name in dir(folder) do
    if string.sub(name, 1, 1) ~= "." then -- hidden, macOS leaves some
      add(names, name)
    end
  end
  table.sort(names, function(a, b) return string.lower(a) < string.lower(b) end)
  return names
end

local function isFolder(path)
  local IS_FOLDER = 0x10
  local info = fstat(path)
  return info ~= nil and bit32.band(info.attrib, IS_FOLDER) ~= 0
end

local PICTURE_TYPES = { png = true, jpg = true, jpeg = true, bmp = true }

local function pilotsOf(season)
  local pilots = {}
  for _, folder in ipairs(namesIn(FOLDER .. "/" .. season)) do
    local color = tonumber(string.match(folder, "^%d+"))
    if COLORS[color or 0] then
      for _, file in ipairs(namesIn(FOLDER .. "/" .. season .. "/" .. folder)) do
        local name, extension = string.match(file, "^(.+)%.(%a+)$")
        if name and PICTURE_TYPES[string.lower(extension)] then
          add(pilots, { name = name, color = color, picture = season .. "/" .. folder .. "/" .. file })
        end
      end
    end
  end
  table.sort(pilots, function(a, b) return string.lower(a.name) < string.lower(b.name) end)
  return pilots
end

local pictures = {} -- by file: a bitmap, or false when there is none

local function openSeason(season)
  if pilotPage.season ~= season then
    pictures = {} -- the radio has room for about 30
    collectgarbage()
    local pilots = pilotsOf(season)
    for i = #pilotPage, 1, -1 do
      pilotPage[i] = nil
    end
    for number, pilot in ipairs(pilots) do
      add(pilotPage, { margin = 2, pilot = pilot, number = number, color = pilot.color,
                       action = function() setColor(pilot.color) end })
    end
    pilotPage.season = season
    pilotPage.list = makeList(LAYOUT.pilots, #pilots)
    placeList(pilotPage)
    addPreviewButtons(pilotPage, rowsOf(pilotPage.list) + 1, ledPage)
    preview(pilotPage, 1)
    if #pilots == 0 then
      cursor[pilotPage] = 2 -- "Back"
    end
  end
  openAtCurrentColor(pilotPage)
  scrollTo(pilotPage, cursor[pilotPage])
end

local function makeLedPage()
  local names = namesIn(FOLDER)
  for i = #names, 1, -1 do -- the newest season first
    local season = names[i]
    if isFolder(FOLDER .. "/" .. season) then
      add(ledPage, { text = season, action = function() openSeason(season) end })
    end
  end
  ledPage.list = makeList(LAYOUT.seasons, #ledPage)
  placeList(ledPage)
  local buttons = {
    { text = "LEDs", switch = "LEDs", action = function() toggle("LEDs") end },
    { text = "All colors", action = function() openAtCurrentColor(colorPage) end },
    { text = "Pilot mode ON", pilotMode = 1, action = function() changeEc(PILOT_MODE, 1) end },
    { text = "Pilot mode OFF", pilotMode = 0, action = function() changeEc(PILOT_MODE, 0) end },
    { text = "Back", action = function() open(mainPage) end },
  }
  for i = 1, #buttons do
    local place = LAYOUT.ledButtons[i]
    buttons[i].row = rowsOf(ledPage.list) + 1
    addAt(ledPage, place, buttons[i])
  end
end

local function makeColorPage()
  local place = LAYOUT.colors
  for color = FIRST_COLOR, LAST_COLOR do
    if COLORS[color] then
      local column, row = #colorPage % 9, math.floor(#colorPage / 9)
      addAt(colorPage, { x = place.x + column * place.columnStep, y = place.y + row * place.rowStep, w = place.w,
                         h = place.h },
            { margin = 2, row = row + 1, color = color, action = function() setColor(color) end })
    end
  end
  addPreviewButtons(colorPage, 9, ledPage)
  preview(colorPage, 1)
end

-- Not there: a power level that the receiver does not allow, and "Set color" in an empty season.
local function isThere(button)
  if button.isPreviewed then
    return page.previewed.color ~= nil
  end
  return button.power == nil or button.power <= (status and status.maxPower or 3)
end

local function isVisible(button)
  return isThere(button) and not button.isHidden
end

-- --------------------------------------------------------------------- drawing

-- "confirmed": the VTX is there, "wanted": on its way.
local function stateOf(button)
  if button.switch then
    local on, isOnItsWay = isOn(button.switch)
    if isOnItsWay then
      return "wanted"
    end
    return on and not isOutdated() and (button.switch == "LEDs" or has(CONFIRMED)) and "confirmed" or nil
  end
  if request then
    if (button.mhz and request.what == SET_FREQUENCY and button.mhz == request.mhz)
        or (button.power and request.what == SET_POWER and button.power == request.power)
        or (button.pilotMode and request.setting == PILOT_MODE and button.pilotMode == request.value) then
      return "wanted"
    end
  end
  if button.pilotMode then
    return button.pilotMode == pilotMode and "confirmed" or nil
  end
  local color = button.isPreviewed and page.previewed.color or button.color
  if color then
    if request and request.setting == COLOR then
      return request.value == color and "wanted" or nil
    end
    return leds and leds.isOn and leds.color == color and "confirmed" or nil
  end
  if isOutdated() or not has(CONFIRMED) then
    return nil
  end
  if (button.mhz and button.mhz == status.mhz) or (button.power and button.power == status.power) then
    return "confirmed"
  end
end

local function textOf(button)
  if not button.switch then
    return button.text
  end
  local on = isOn(button.switch)
  return button.text .. (on == nil and " ?" or on and " ON" or " OFF")
end

-- A rectangle that leans to the right by "slant" pixels.
local function drawSlanted(x, y, w, h, slant, color)
  local left, right, bottom = x + slant, x + w - 1 - slant, y + h - 1
  lcd.drawFilledTriangle(left, y, left, bottom, x, bottom, color)
  lcd.drawFilledTriangle(right, y, x + w - 1, y, right, bottom, color)
  lcd.drawFilledRectangle(left, y, right - left + 1, h, color)
end

local hasLoaded -- one picture per run() at most, because the SD card is slow

local function pictureOf(file)
  if pictures[file] == nil and not hasLoaded then
    hasLoaded = true
    local picture = Bitmap.open(FOLDER .. "/" .. file)
    pictures[file] = Bitmap.getSize(picture) > 0 and picture
  end
  return pictures[file]
end

-- The picture in its size or smaller, and the name below it. Without a picture, the colors.
local function drawPilot(button, frame)
  local x, y, w, h = button.x, button.y, button.w, button.h - atY(15)
  if frame then
    local border = thick(2)
    lcd.drawFilledRectangle(x - border, y - border, w + 2 * border, button.h + 2 * border, frame)
  end
  lcd.drawFilledRectangle(x, y, w, button.h, BUTTON)
  local picture = pictureOf(button.pilot.picture)
  if picture then
    local width, height = Bitmap.getSize(picture)
    local percent = math.min(math.floor(100 * math.max(1, SCALE)), math.floor(100 * w / width),
                             math.floor(100 * h / height))
    lcd.drawBitmap(picture, x + math.floor((w - width * percent / 100) / 2),
                   y + math.floor((h - height * percent / 100) / 2), percent)
  else
    local half = math.floor(h / 2)
    lcd.drawFilledRectangle(x, y, w, half, COLORS[button.color][2])
    lcd.drawFilledRectangle(x, y + half, w, h - half, COLORS[button.color][3])
  end
  drawTextIn(x, y + h, w, button.h - h, 0, button.pilot.name, SMLSIZE, WHITE, CENTER)
end

-- The picture of the drone has its middle at 119, 84. It is drawn in whole percents, and so is what lies below it.
local DRONE_PERCENT = math.floor(100 * SCALE * LAYOUT.drone.scale)

local function atDrone(pixels)
  return math.floor(pixels * DRONE_PERCENT / 100 + 0.5)
end

-- Four corners in a circle, as they come from the drawing below. x and y are those of the picture.
local function drawQuad(x, y, x1, y1, x2, y2, x3, y3, x4, y4, color)
  x1, y1, x2, y2 = x + atDrone(x1), y + atDrone(y1), x + atDrone(x2), y + atDrone(y2)
  x3, y3, x4, y4 = x + atDrone(x3), y + atDrone(y3), x + atDrone(x4), y + atDrone(y4)
  lcd.drawFilledTriangle(x1, y1, x2, y2, x3, y3, color)
  lcd.drawFilledTriangle(x1, y1, x3, y3, x4, y4, color)
end

-- The LEDs of one half of an arm, from one point of its middle line to another.
local function drawLeds(x, y, right, down, x1, y1, x2, y2, color)
  drawQuad(x, y, 119 + right * (x1 + 3), 84 + down * (y1 - 4), 119 + right * (x2 + 3), 84 + down * (y2 - 4),
           119 + right * (x2 - 3), 84 + down * (y2 + 4), 119 + right * (x1 - 3), 84 + down * (y1 + 4), color)
end

local DARK = { "Dark", LED_OFF, LED_OFF, SOLID }

-- The two colors at a step of the pattern.
local function colorsAt(color, step)
  local pattern = color[4]
  if (pattern == SWAP or pattern == CROSS or pattern == HALVES) and step % 2 == 1 then
    return color[3], color[2]
  end
  return color[2], color[3]
end

-- Colors of the inner and the outer half of an arm (1 to 4).
local function armColors(color, arm, step)
  local first, second = colorsAt(color, step)
  local pattern = color[4]
  if pattern == HALVES then
    return second, first
  elseif pattern == CROSS and (arm == 2 or arm == 3) then
    return second, second
  elseif pattern == DISCO and step % 2 == 1 then
    return LED_OFF, LED_OFF
  elseif pattern == SPARKLE then
    return (arm + step) % 3 > 0 and first or LED_OFF, (arm * 2 + step) % 3 > 0 and first or LED_OFF
  end
  return first, first
end

-- Color of a piece of the body (1 to 5).
local function bodyColor(color, piece, step)
  local _, second = colorsAt(color, step)
  local pattern = color[4]
  if (pattern == BLINK and step % 2 == 1)
      or ((pattern == DISCO or pattern == SPARKLE) and (piece * 2 + step) % 3 == 0) then
    return LED_OFF
  end
  return second
end

-- The drone from above, its nose up: plain areas of color, and over them a picture with holes for
-- the LEDs, see make_drone_picture.py. The patterns are slower than the real ones.
local function drawDrone(color)
  local x, y = atX(LAYOUT.drone.x) - atDrone(119), atY(LAYOUT.drone.y) - atDrone(84)
  local step = math.floor(getTime() / 35)
  for arm = 1, 4 do
    local right, down = arm % 2 == 1 and -1 or 1, arm < 3 and -1 or 1
    local inner, outer = armColors(color, arm, step)
    drawLeds(x, y, right, down, 12, 9, 32, 26, inner)
    drawLeds(x, y, right, down, 32, 26, 52, 42, outer)
  end
  for piece = 1, 5 do
    local left, top = atDrone(108), atDrone(38 + piece * 15)
    lcd.drawFilledRectangle(x + left, y + top, atDrone(130) - left, atDrone(53 + piece * 15) - top,
                            bodyColor(color, piece, step))
  end
  local picture = pictureOf("drone.png")
  if picture then
    if DRONE_PERCENT == 100 then
      lcd.drawBitmap(picture, x, y) -- faster
    else
      lcd.drawBitmap(picture, x, y, DRONE_PERCENT)
    end
  end
end

local function drawColor(button, frame)
  local half = math.floor(button.w / 2)
  if frame then
    local outer, inner = thick(3), thick(1)
    lcd.drawFilledRectangle(button.x - outer, button.y - outer, button.w + 2 * outer, button.h + 2 * outer, frame)
    lcd.drawFilledRectangle(button.x - inner, button.y - inner, button.w + 2 * inner, button.h + 2 * inner,
                            BACKGROUND)
  end
  lcd.drawFilledRectangle(button.x, button.y, half, button.h, COLORS[button.color][2])
  lcd.drawFilledRectangle(button.x + half, button.y, button.w - half, button.h, COLORS[button.color][3])
end

local function drawButton(button, isSelected)
  local state = stateOf(button)
  local background = state == "confirmed" and CONFIRMED_COLOR or state == "wanted" and WANTED
  if button.pilot then
    drawPilot(button, background or isSelected and WHITE)
    return
  elseif button.color then
    drawColor(button, background or isSelected and WHITE)
    return
  end
  if isSelected then
    local side, top = thick(4), thick(3)
    drawSlanted(button.x - side, button.y - top, button.w + 2 * side, button.h + 2 * top, thick(7), WHITE)
  end
  drawSlanted(button.x, button.y, button.w, button.h, thick(6), background or BUTTON)
  local isLarge = button.layoutHeight > 40
  local offset = isLarge and 5 or button.layoutHeight > 30 and 6 or 4
  local side = thick(3) -- of the slant, a text may use the rest
  drawTextIn(button.x + side, button.y, button.w - 2 * side, button.h, offset, textOf(button),
             isLarge and MIDSIZE or 0, background and BLACK or WHITE, CENTER)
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
    return "Seasons and LEDs"
  elseif page == pilotPage then
    return string.format("Season %s   %d / %d", page.season, page.previewed.number or 0, page.list.count)
  elseif page == colorPage then
    return "All colors"
  elseif status == nil then
    return "Reading the VTX"
  elseif isOutdated() then
    return "Contact lost"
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
  elseif page == ledPage and page.list.count == 0 then
    return "No seasons in " .. FOLDER
  elseif page == pilotPage and page.list.count == 0 then
    return "No pictures in " .. page.season .. "/<color>/"
  elseif page == pilotPage then
    return page.previewed.pilot.name .. ": " .. COLORS[page.previewed.color][1] .. ".  Tap again or ENTER"
  elseif page == ledPage and currentColor() then
    return "Color of the LEDs: " .. COLORS[currentColor()][1]
  elseif page == colorPage then
    return COLORS[page.previewed.color][1] .. ".  Tap again or ENTER to set it"
  elseif request then
    return "Sending"
  end
  return describeState()
end

-- The edge of the red side at a height.
local function edgeAt(y)
  return atX(LAYOUT.edge) - math.floor(y * atX(LAYOUT.lean) / FOOTER)
end

local function drawRedSide(top, bottom, color)
  local upper, lower = edgeAt(top), edgeAt(bottom)
  lcd.drawFilledTriangle(upper, top, upper, bottom, lower, bottom, color)
  lcd.drawFilledRectangle(upper, top, LCD_W - upper, bottom - top + 1, color)
end

local function drawBackground()
  lcd.clear(BACKGROUND)
  local top, bottom, stripe = edgeAt(0), edgeAt(FOOTER - 1), atX(16)
  lcd.drawFilledTriangle(top - stripe, 0, top, 0, bottom, FOOTER - 1, STRIPE)
  lcd.drawFilledTriangle(top - stripe, 0, bottom - stripe, FOOTER - 1, bottom, FOOTER - 1, STRIPE)
  drawRedSide(0, HEADER - 1, DARK_RED)
  drawRedSide(HEADER, FOOTER - 1, RED)
  if page.previewed then
    lcd.drawFilledRectangle(0, HEADER, LCD_W, FOOTER - HEADER, BACKGROUND)
  end
  lcd.drawFilledTriangle(atX(8), atY(16), atX(24), atY(9), atX(24), atY(23), RED)
end

-- Beside a list that does not fit, the part of it that shows.
local function drawScrollBar(list)
  local rows = rowsOf(list)
  if rows > list.rows then
    local place = list.place
    local x, y, w, h = placed(place.x + list.columns * place.columnStep, place.y, 4, list.rows * place.rowStep - 4)
    lcd.drawFilledRectangle(x, y, w, h, BUTTON)
    lcd.drawFilledRectangle(x, y + math.floor(h * list.scrolled / rows), w, math.floor(h * list.rows / rows), WHITE)
  end
end

-- ------------------------------------------------------------------ the pages

local function draw()
  hasLoaded = false
  drawBackground()
  drawTextAt(LAYOUT.title, 6, "DRL Race Deck", BOLD)
  drawTextAt(LAYOUT.headline, 6, headline(), 0, RIGHT)
  if page == mainPage then
    for band = 1, #BANDS do
      drawTextAt(LAYOUT.band(band), 4, BANDS[band][1], BOLD, IS_UPRIGHT and CENTER or nil)
    end
  elseif page.previewed then
    drawDrone(COLORS[page.previewed.color] or DARK)
  elseif page == keypad then
    drawTextAt(LAYOUT.typed, 0, typed .. string.rep("_", 4 - #typed), DBLSIZE)
    drawTextAt(LAYOUT.unit, 0, "MHz", 0)
  end
  for i = 1, #page do
    if isVisible(page[i]) then
      drawButton(page[i], i == cursor[page])
    end
  end
  if page.list then
    drawScrollBar(page.list)
  end
  local y = LAYOUT.footer
  lcd.drawFilledTriangle(atX(10), atY(y + 8), atX(10), atY(y + 22), atX(22), atY(y + 15), RED)
  drawTextAt({ x = 30, y = y, w = LAYOUT.width - 34, h = 30 }, 6, footer(), 0)
end

-- ----------------------------------------------------------------------- input

local function select(index)
  hasMoved = hasMoved or index ~= cursor[page]
  if page[index].switch ~= "VTX" then
    askedToSwitchOff = nil
  end
  if page[index].color then
    preview(page, index)
  end
  cursor[page] = index
  scrollTo(page, index)
end

local function move(direction)
  local index = cursor[page]
  repeat
    index = (index - 1 + direction) % #page + 1
  until isThere(page[index])
  select(index)
end

-- To the first button of the next row, or of the previous one.
local function moveRow(direction)
  local rows = page[#page].row
  local row = (page[cursor[page]].row - 1 + direction) % rows + 1
  for i = 1, #page do
    if page[i].row == row and isThere(page[i]) then
      select(i)
      return
    end
  end
end

local function press(index)
  select(index)
  page[index].action()
end

-- The first tap on a color or a pilot only shows it.
local function touched(x, y)
  for i = 1, #page do
    local b = page[i]
    local margin = b.margin or 0
    if isVisible(b) and x >= b.x - margin and x < b.x + b.w + margin
        and y >= b.y - margin and y < b.y + b.h + margin then
      if b.color and b ~= page.previewed then
        select(i)
      else
        press(i)
      end
      return
    end
  end
end

-- Returns true to leave the script.
local function handleEvent(event, touchState)
  if event == nil or event == 0 then
    return false
  end
  note = nil -- the user has moved on
  if event == EVT_VIRTUAL_EXIT then
    if page == mainPage then
      return true
    end
    open(page.previewed and ledPage or mainPage)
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
  elseif event == EVT_TOUCH_SLIDE and touchState and page.list then
    if touchState.swipeUp then
      scroll(page, page.list.rows)
    elseif touchState.swipeDown then
      scroll(page, -page.list.rows)
    end
  end
  return false
end

local function init()
  openedTime = getTime()
  transmitterTime = openedTime
  requestNumber = getTime() % 255 + 1 -- not where the last run started
  makeMainPage()
  makeKeypad()
  makeLedPage()
  makeColorPage()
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
