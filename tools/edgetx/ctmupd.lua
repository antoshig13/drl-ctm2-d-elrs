-- TNS|CTM RX update|TNE
-- Updates the CTM receiver over the ELRS radio link.
--
-- Copy this file and elrs-rx-mk22_ota.bin (renamed to ctm_rx.bin) to
-- /SCRIPTS/TOOLS/ on the SD card, connect to the receiver, disarm, and start
-- "CTM RX update" from the Tools page.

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
  return crossfireTelemetryPush(FRAME_TYPE, payload)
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
    stop("No answer. Check the firmware version in the ELRS script")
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

-- ------------------------------------------------------------------- answers

local function handleStatus(state, block, errorCode)
  lastAnswerTime = getTime()
  if errorCode ~= 0 and errorCode ~= INCOMPLETE then
    stop(ERRORS[errorCode] or ("Error " .. errorCode))
  elseif state == READY then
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

-- ------------------------------------------------------------------- EdgeTX

local function init()
  makeCrcTable()
  file = io.open(IMAGE_PATH, "r")
  if file then
    step = readFile
  else
    stop("Missing " .. IMAGE_PATH)
  end
end

local function draw()
  lcd.clear()
  lcd.drawText(2, 2, "CTM RX update", 0)
  lcd.drawText(2, 24, message, 0)
  lcd.drawText(2, 46, isFinished and "Press EXIT" or "Keep the power on", 0)
end

local function run(event)
  if not isFinished then
    readAnswers()
  end
  if not isFinished then
    step()
  end
  if not isFinished and step ~= readFile and getTime() - lastAnswerTime > GIVE_UP_AFTER then
    stop("No answer from the receiver")
  end
  draw()
  if event == EVT_VIRTUAL_EXIT then
    if not isFinished then
      stop("")
    end
    return 1
  end
  return 0
end

return { init = init, run = run }
