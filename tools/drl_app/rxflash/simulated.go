package rxflash

import (
	"bytes"
	"encoding/binary"
	"errors"
	"math/rand"
	"time"
)

// Kinds of receivers that Simulated knows.
const (
	SimulatedDRL     = "drl"
	SimulatedReborn  = "reborn"  // an older version of it
	SimulatedLocked  = "locked"  // cannot be read
	SimulatedUnknown = "unknown" // another firmware on the same chip
	SimulatedNoChip  = "no chip" // the battery is not plugged in
)

// Simulated returns a made-up probe with a made-up receiver, to show and test everything without
// hardware. The receiver remembers what was flashed. With isSlow it takes about as long as a real one.
func Simulated(probeKind string, receiver string, isSlow bool) ProbeInfo {
	chip := newFakeChip(receiver)
	if isSlow {
		chip.packetTime = time.Millisecond
	}
	return simulatedProbe(probeKind, chip)
}

func simulatedProbe(kind string, chip *fakeChip) ProbeInfo {
	probe := ProbeInfo{ID: "simulated " + kind, Name: "Simulated " + kind, Kind: kind}
	probe.open = func() (usbPort, error) {
		switch kind {
		case KindCmsisDap:
			return &fakeCmsisDap{chip: chip}, nil
		case KindStLink:
			return &fakeStLink{chip: chip}, nil
		}
		return nil, errors.New("this kind of probe cannot be simulated")
	}
	return probe
}

// ---------------------------------------------------------------- the chip

var errFakeFault = errors.New("fault")

// fakeChip behaves like an MK22FN512 as far as the debug port shows it.
type fakeChip struct {
	flash      []byte
	isGone     bool // no power
	isLocked   bool // decided at each reset
	packetTime time.Duration

	// Trouble that tests ask for.
	flashCommandsUntilPowerLoss int
	damagedReads                int
	needsResetWire              bool // the erase of a locked chip only works with nRESET held low
	protection                  uint32

	isWireLow     bool
	isHalted      bool
	wasReset      bool
	catch         uint32
	mdm           uint32
	eraseDone     bool
	selected      uint32
	csw, tar      uint32
	control       uint32
	hasFault      bool
	accesses      int // to memory, while it crashes
	power         byte
	ftfa          [16]byte // FSTAT, FCNFG, FSEC, FOPT, FCCOB3 to 0, 7 to 4, B to 8
	commands      int
	startErasedAt int // number of the command that erased the first sector
}

func newFakeChip(receiver string) *fakeChip {
	chip := &fakeChip{flash: bytes.Repeat([]byte{0xFF}, flashSize), protection: 0xFFFFFFFF, flashCommandsUntilPowerLoss: -1}
	random := rand.New(rand.NewSource(1))
	random.Read(chip.flash[:0x1C000])
	binary.LittleEndian.PutUint32(chip.flash[0:], 0x20010000)
	binary.LittleEndian.PutUint32(chip.flash[4:], 0x1C1)
	copy(chip.flash[configStart:], "\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff\xfe\xff\xff\xff")
	switch receiver {
	case SimulatedDRL, SimulatedLocked:
		// Only some of the texts, as if this were another revision.
		copy(chip.flash[0x19000:], "CTM2-D\x00SET_VTX_FREQ \x00Dan protocol overflow\x00No vTX connection\x00")
		if receiver == SimulatedLocked {
			chip.flash[configStart+12] = 0xFF
			chip.needsResetWire = true
		}
	case SimulatedReborn:
		info := chip.flash[bootSize+infoOffset:]
		for i, word := range []uint32{infoMagic, infoProduct, infoNoProtection, infoNotLocked, 0x010300, 0x8000} {
			binary.LittleEndian.PutUint32(info[i*4:], word)
		}
	case SimulatedNoChip:
		chip.isGone = true
	}
	chip.reset()
	return chip
}

func (chip *fakeChip) reset() {
	chip.isLocked = chip.flash[configStart+12]&3 != configUnlockedSEC
	chip.wasReset = true
	chip.isHalted = chip.catch&catchReset != 0 || chip.mdm&mdmHaltRequest != 0
	chip.ftfa = [16]byte{0: flashDone}
	chip.power = powerModeRun
	if !chip.isHalted {
		chip.power = 0x80 // the firmware switches to the high speed mode
	}
}

func (chip *fakeChip) setWire(isLow bool) {
	if chip.isWireLow && !isLow {
		chip.reset()
	}
	chip.isWireLow = isLow
}

func (chip *fakeChip) losePower() {
	chip.isGone = true
}

// returnPower is a new start with the flash as it is.
func (chip *fakeChip) returnPower() {
	chip.isGone, chip.catch, chip.mdm, chip.control = false, 0, 0, 0
	chip.flashCommandsUntilPowerLoss = -1
	chip.reset()
}

func (chip *fakeChip) runFlashCommand() {
	word := binary.LittleEndian.Uint32(chip.ftfa[4:])
	address := word & 0xFFFFFF
	chip.commands++
	if chip.flashCommandsUntilPowerLoss == 0 {
		chip.losePower()
		return
	}
	chip.flashCommandsUntilPowerLoss--
	chip.ftfa[0] = flashDone
	if chip.power != powerModeRun || address >= flashSize {
		chip.ftfa[0] |= 0x20
		return
	}
	switch word >> 24 {
	case commandEraseSector:
		if address == 0 {
			chip.startErasedAt = chip.commands
		}
		copy(chip.flash[address&^(sectorSize-1):][:sectorSize], bytes.Repeat([]byte{0xFF}, sectorSize))
		chip.ftfa[0] = 0 // busy, until somebody has looked once
	case commandProgram:
		for i := range 4 {
			at := address + uint32(i)
			if chip.flash[at] != 0xFF && chip.flash[at] != chip.ftfa[8+i] {
				chip.ftfa[0] |= 0x01 // was not erased
			}
			chip.flash[at] &= chip.ftfa[8+i]
		}
	default:
		chip.ftfa[0] |= 0x20
	}
}

func (chip *fakeChip) load(address uint32, size uint32) (uint32, bool) {
	var word [4]byte
	at := address &^ 3
	switch {
	case at < flashSize:
		copy(word[:], chip.flash[at:])
		if chip.damagedReads > 0 && at == 0x2000 {
			chip.damagedReads--
			word[1] ^= 1
		}
	case at == chipIdentity:
		binary.LittleEndian.PutUint32(word[:], 0x22001E93)
	case at >= chipSerial && at < chipSerial+12:
		binary.LittleEndian.PutUint32(word[:], 0x51A00000+at)
	case at == powerMode&^3:
		word[3] = chip.power
	case at >= flashStatus && at < flashStatus+16:
		copy(word[:], chip.ftfa[at-flashStatus:])
		if at == flashStatus {
			chip.ftfa[0] |= flashDone
		}
	case at == flashProtection:
		binary.LittleEndian.PutUint32(word[:], chip.protection)
	case at == coreControl:
		value := uint32(0)
		if chip.isHalted {
			value |= coreIsHalted
		}
		if chip.wasReset {
			value |= coreWasReset
			chip.wasReset = false
		}
		binary.LittleEndian.PutUint32(word[:], value)
	case at == catchControl:
		binary.LittleEndian.PutUint32(word[:], chip.catch)
	default:
		return 0, false
	}
	return binary.LittleEndian.Uint32(word[:]), true
}

func (chip *fakeChip) store(address uint32, value uint32, size uint32) bool {
	switch {
	case address == coreControl && size == 4 && value&0xFFFF0000 == coreKey:
		chip.isHalted = value&(coreDebug|coreHalt) == coreDebug|coreHalt
	case address == catchControl && size == 4:
		chip.catch = value
	case address == resetControl && size == 4 && value == resetSystem:
		chip.reset()
	case address == flashStatus && size == 1:
		status := byte(value)
		chip.ftfa[0] &^= status & flashOldErrors
		if status&flashDone != 0 && chip.ftfa[0]&(flashDone|flashOldErrors) == flashDone {
			chip.runFlashCommand()
		}
	case address >= flashCommandWords && address < flashStatus+16 && size == 4:
		binary.LittleEndian.PutUint32(chip.ftfa[address-flashStatus:], value)
	default:
		return false
	}
	return true
}

// access is one access to a debug register, as in dapAccess. ok is false when the chip is silent.
func (chip *fakeChip) access(request byte, value uint32) (result uint32, ack byte) {
	if chip.isGone {
		return 0, 7
	}
	isRead, register := request&requestRead != 0, uint32(request&0x0C)
	if request&requestAP == 0 {
		switch {
		case register == dpIDR && isRead:
			return debugPortID, dapAckOK
		case register == dpAbort:
			chip.hasFault = false
		case register == dpControl && isRead:
			result = chip.control | chip.control&powerUpRequest<<1
			if chip.hasFault {
				result |= 1 << 5
			}
			return result, dapAckOK
		case register == dpControl:
			chip.control = value
		case register == dpSelect:
			chip.selected = value
		}
		return 0, dapAckOK
	}
	if chip.hasFault || chip.control&powerUpRequest != powerUpRequest {
		return 0, dapAckFault
	}
	register |= chip.selected & 0xF0
	var err error
	switch chip.selected >> 24 {
	case memoryAP:
		result, err = chip.accessMemoryPort(isRead, register, value)
	case chipControlAP:
		result = chip.accessControlPort(isRead, register, value)
	}
	if err != nil {
		chip.hasFault = true
		return 0, dapAckFault
	}
	return result, dapAckOK
}

func (chip *fakeChip) accessMemoryPort(isRead bool, register uint32, value uint32) (uint32, error) {
	switch {
	case register == 0xFC:
		return 0x24770011, nil
	case register == apCSW && isRead:
		return chip.csw | 1<<6, nil
	case register == apCSW:
		chip.csw = value
	case register == apTAR && isRead:
		return chip.tar, nil
	case register == apTAR:
		chip.tar = value
	case register == apDRW:
		if chip.isLocked || chip.isWireLow {
			return 0, errFakeFault
		}
		if !chip.isHalted && isBlank(chip.flash[markSector:markSector+sectorSize]) {
			if chip.accesses++; chip.accesses%5 == 0 { // an empty or unfinished firmware crashes all the time
				chip.reset()
				return 0, errFakeFault
			}
		}
		size := uint32(1) << (chip.csw & 7)
		address, shift := chip.tar, chip.tar%4*8
		if chip.csw>>4&3 != 0 {
			chip.tar = address&^(addressWrap-1) | (address+size)%addressWrap
		}
		isDone := false
		if isRead {
			value, isDone = chip.load(address, size)
		} else {
			if size == 1 {
				value = value >> shift & 0xFF
			}
			isDone = chip.store(address, value, size)
		}
		if !isDone {
			return 0, errFakeFault
		}
		return value, nil
	}
	return 0, nil
}

func (chip *fakeChip) accessControlPort(isRead bool, register uint32, value uint32) uint32 {
	switch {
	case register == mdmID:
		return mdmIDExpected
	case register == mdmOrder && isRead:
		return chip.mdm
	case register == mdmOrder:
		wasInReset := chip.mdm&mdmSystemReset != 0
		if value&mdmHaltRequest != 0 && value&mdmHoldCore == 0 {
			chip.isHalted = true
		}
		chip.mdm = value
		if value&mdmErase != 0 {
			chip.mdm &^= mdmErase
			if chip.isWireLow || !chip.needsResetWire {
				chip.flash = bytes.Repeat([]byte{0xFF}, flashSize)
				chip.flash[configStart+12] = 0xFE
				chip.isLocked, chip.eraseDone = false, true
			}
		}
		if wasInReset && value&mdmSystemReset == 0 && !chip.isWireLow {
			chip.reset()
		}
	case register == mdmStatus && isRead:
		status := uint32(mdmFlashReady | mdmEraseEnabled)
		if chip.isLocked {
			status |= mdmLocked
		}
		if chip.eraseDone {
			status |= mdmEraseAccepted
		}
		if !chip.isWireLow && chip.mdm&mdmSystemReset == 0 {
			status |= mdmNotInReset
		}
		if chip.isHalted {
			status |= mdmCoreHalted
		}
		return status
	}
	return 0
}

// ---------------------------------------------------------------- the probes

type fakeCmsisDap struct {
	chip   *fakeChip
	answer []byte
	isBulk bool
}

func (probe *fakeCmsisDap) packetSize() int {
	if probe.isBulk {
		return 512
	}
	return 64
}

func (probe *fakeCmsisDap) close() error { return nil }

func (probe *fakeCmsisDap) read(size int, _ time.Duration) ([]byte, error) {
	time.Sleep(probe.chip.packetTime)
	if probe.answer == nil {
		return nil, errors.New("nothing to read")
	}
	answer := make([]byte, probe.packetSize()) // a report is always full
	if copy(answer, probe.answer) < len(probe.answer) {
		return nil, errors.New("the answer does not fit into a packet")
	}
	probe.answer = nil
	return answer, nil
}

func (probe *fakeCmsisDap) write(packet []byte) error {
	if len(packet) > probe.packetSize() {
		return errors.New("packet too large")
	}
	packet = append(append([]byte{}, packet...), make([]byte, 8)...)
	answer := []byte{packet[0], 0}
	switch packet[0] {
	case dapInfo:
		if packet[1] == dapInfoPacketSize {
			answer = []byte{dapInfo, 2, byte(probe.packetSize()), byte(probe.packetSize() >> 8)}
		}
	case dapConnect:
		answer[1] = dapPortSwd
	case dapSwjPins:
		if packet[2]&dapPinReset != 0 {
			probe.chip.setWire(packet[1]&dapPinReset == 0)
		}
	case dapWriteAbort:
		probe.chip.access(dpAbort, binary.LittleEndian.Uint32(packet[2:]))
	case dapTransfer:
		answer = []byte{dapTransfer, 0, dapAckOK}
		rest := packet[3:]
		for range packet[2] {
			request := rest[0]
			rest = rest[1:]
			var value uint32
			if request&requestRead == 0 {
				value = binary.LittleEndian.Uint32(rest)
				rest = rest[4:]
			}
			result, ack := probe.chip.access(request, value)
			answer[2] = ack
			if ack != dapAckOK {
				break
			}
			answer[1]++
			if request&requestRead != 0 {
				answer = binary.LittleEndian.AppendUint32(answer, result)
			}
		}
	case dapTransferBlock:
		answer = []byte{dapTransferBlock, 0, 0, dapAckOK}
		count := binary.LittleEndian.Uint16(packet[2:])
		for done := uint16(0); done < count; {
			result, ack := probe.chip.access(packet[4], 0)
			answer[3] = ack
			if ack != dapAckOK {
				break
			}
			done++
			binary.LittleEndian.PutUint16(answer[1:], done)
			answer = binary.LittleEndian.AppendUint32(answer, result)
		}
	}
	probe.answer = answer
	return nil
}

type fakeStLink struct {
	chip       *fakeChip
	answer     []byte
	mode       byte
	lastStatus byte
	expected   int // bytes of data that belong to the last command
	address    uint32
	unit       uint32
}

func (probe *fakeStLink) packetSize() int { return 64 }

func (probe *fakeStLink) close() error { return nil }

func (probe *fakeStLink) read(int, time.Duration) ([]byte, error) {
	time.Sleep(probe.chip.packetTime / 4)
	if probe.answer == nil {
		return nil, errors.New("nothing to read")
	}
	answer := probe.answer
	probe.answer = nil
	return answer, nil
}

// port does one access to an access port or, with 0xFFFF, to the debug port.
func (probe *fakeStLink) port(port uint16, register byte, isRead bool, value uint32) (uint32, byte) {
	request := register & 0x0C
	if isRead {
		request |= requestRead
	}
	if port != stDebugPort {
		probe.chip.access(dpSelect, uint32(port)<<24|uint32(register&0xF0))
		request |= requestAP
	}
	result, ack := probe.chip.access(request, value)
	if ack != dapAckOK {
		return 0, 0x11
	}
	return result, stOK
}

func (probe *fakeStLink) memory(isRead bool, address, unit, value uint32) (uint32, byte) {
	probe.port(memoryAP, apCSW, false, 0x23000000|unit>>1)
	probe.port(memoryAP, apTAR, false, address)
	return probe.port(memoryAP, apDRW, isRead, value)
}

func (probe *fakeStLink) write(packet []byte) error {
	if probe.expected > 0 {
		if len(packet) != probe.expected {
			return errors.New("wrong amount of data")
		}
		probe.expected = 0
		for offset := uint32(0); offset < uint32(len(packet)) && probe.lastStatus == stOK; offset += probe.unit {
			address := probe.address + offset
			value := uint32(packet[offset]) << (address % 4 * 8)
			if probe.unit == 4 {
				value = binary.LittleEndian.Uint32(packet[offset:])
			}
			_, probe.lastStatus = probe.memory(false, address, probe.unit, value)
		}
		return nil
	}
	if len(packet) != stCommandSize {
		return errors.New("wrong size of a command")
	}
	probe.answer = nil
	switch packet[0] {
	case stGetVersion:
		probe.answer = []byte{0x20 | 37>>2, 37 << 6 & 0xFF, 0x83, 0x04, 0x48, 0x37}
	case stGetMode:
		probe.answer = []byte{probe.mode, 0}
	case stDfu:
		probe.mode = 1
	case stDebug:
		return probe.debug(packet[1:])
	}
	return nil
}

func (probe *fakeStLink) debug(command []byte) error {
	probe.answer = []byte{stOK, 0}
	if probe.mode != stModeDebug && command[0] != stEnter && command[0] != stSetClock && command[0] != stExit {
		return errors.New("not in debug mode")
	}
	switch command[0] {
	case stExit:
		probe.mode, probe.answer = 1, nil
	case stEnter:
		probe.mode = stModeDebug
		if _, ack := probe.chip.access(dpIDR|requestRead, 0); ack != dapAckOK {
			probe.answer[0] = 0x05
		}
		probe.chip.access(dpControl, powerUpRequest)
	case stDriveReset:
		probe.chip.setWire(command[1] == 0)
	case stReadRegister:
		value, status := probe.port(binary.LittleEndian.Uint16(command[1:]), command[3], true, 0)
		probe.answer = binary.LittleEndian.AppendUint32([]byte{status, 0, 0, 0}, value)
	case stWriteRegister:
		_, probe.answer[0] = probe.port(binary.LittleEndian.Uint16(command[1:]), command[3], false, binary.LittleEndian.Uint32(command[5:]))
	case stLastStatus:
		probe.answer = append([]byte{probe.lastStatus}, make([]byte, 11)...)
	case stReadWords, stReadBytes, stWriteWords, stWriteBytes:
		probe.address = binary.LittleEndian.Uint32(command[1:])
		size := int(binary.LittleEndian.Uint16(command[5:]))
		probe.lastStatus, probe.answer, probe.unit = stOK, nil, 4
		if command[0] == stReadBytes || command[0] == stWriteBytes {
			probe.unit = 1
			if size > probe.packetSize() {
				return errors.New("too many bytes")
			}
		}
		if command[0] == stWriteWords || command[0] == stWriteBytes {
			probe.expected = size
			return nil
		}
		probe.answer = []byte{}
		for offset := uint32(0); offset < uint32(size); offset += probe.unit {
			address := probe.address + offset
			value, status := probe.memory(true, address, probe.unit, 0)
			if status != stOK {
				probe.lastStatus = status
			}
			if probe.unit == 1 {
				probe.answer = append(probe.answer, byte(value>>(address%4*8)))
			} else {
				probe.answer = binary.LittleEndian.AppendUint32(probe.answer, value)
			}
		}
	}
	return nil
}
