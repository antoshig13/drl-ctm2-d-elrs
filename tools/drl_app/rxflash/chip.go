package rxflash

import (
	"encoding/binary"
	"errors"
	"fmt"
	"time"
)

// The receiver's chip, an NXP MK22FN512.
const (
	flashSize   = 0x80000
	sectorSize  = 0x800
	configStart = 0x400 // the flash configuration, which can lock the chip for good
	configSize  = 0x10

	debugPortID   = 0x2BA01477
	memoryAP      = 0
	chipControlAP = 1 // NXP's own access port, MDM-AP. It works on a locked chip too

	mdmStatus = 0x00
	mdmOrder  = 0x04
	mdmID     = 0xFC

	mdmIDExpected = 0x001C0000
	mdmIDMask     = 0xFFFFFF0F

	mdmEraseAccepted = 1 << 0
	mdmFlashReady    = 1 << 1
	mdmLocked        = 1 << 2
	mdmNotInReset    = 1 << 3
	mdmEraseEnabled  = 1 << 5
	mdmCoreHalted    = 1 << 16

	mdmErase       = 1 << 0
	mdmHaltRequest = 1 << 2
	mdmSystemReset = 1 << 3
	mdmHoldCore    = 1 << 4

	chipIdentity     = 0x40048024
	chipIdentityMask = 0xFFF00F80 // family, subfamily, series and die
	chipIdentityK22  = 0x22000E80 // MK22FN512
	chipSerial       = 0x40048058

	powerMode    = 0x4007E003
	powerModeRun = 1 // the flash cannot be written in the high speed mode

	flashStatus       = 0x40020000
	flashCommandWords = 0x40020004
	flashProtection   = 0x40020010
	flashDone         = 0x80
	flashOldErrors    = 0x70
	flashErrors       = 0x71

	commandProgram     = 0x06
	commandEraseSector = 0x09

	coreControl    = 0xE000EDF0
	coreKey        = 0xA05F0000
	coreDebug      = 1 << 0
	coreHalt       = 1 << 1
	coreIsHalted   = 1 << 17
	coreWasReset   = 1 << 25
	catchControl   = 0xE000EDFC
	catchReset     = 1 << 0
	resetControl   = 0xE000ED0C
	resetSystem    = 0x05FA0004
	haltTimeout    = 2 * time.Second
	flashTimeout   = 3 * time.Second
	lockCheckReads = 20
)

// ErrLocked means that the chip does not let anybody read it. Its firmware
// cannot be backed up, and it can only be flashed after EraseLocked.
var ErrLocked = errors.New("the chip is locked. Its firmware cannot be read out, so it cannot be backed up")

// ErrWrongChip means that this is not the chip of the receiver.
var ErrWrongChip = errors.New("this is not the chip of a CTM2-D receiver, so nothing was changed. Check where the probe is connected")

var errProtected = errors.New("parts of the flash are write protected, so this receiver cannot be flashed here")

type chip struct {
	link     link
	isHalted bool
}

func (c *chip) readWord(address uint32) (uint32, error) {
	var buffer [4]byte
	err := c.link.readWords(address, buffer[:])
	return binary.LittleEndian.Uint32(buffer[:]), err
}

func (c *chip) writeWord(address uint32, value uint32) error {
	return c.link.writeWords(address, binary.LittleEndian.AppendUint32(nil, value))
}

// waitFor repeats a check. The chip may reset at any time, so an error only means "not yet".
func waitFor(timeout time.Duration, check func() (bool, error)) error {
	var err error
	for end := time.Now().Add(timeout); ; time.Sleep(2 * time.Millisecond) {
		var isDone bool
		if isDone, err = check(); err == nil && isDone {
			return nil
		}
		if time.Now().After(end) {
			if err == nil {
				err = errors.New("the chip does not react")
			}
			return err
		}
	}
}

func (c *chip) statusHas(bits uint32) func() (bool, error) {
	return func() (bool, error) {
		status, err := c.link.readAP(chipControlAP, mdmStatus)
		return status&bits == bits, err
	}
}

// connect starts the debug connection and makes sure that this is a chip of the right family.
func (c *chip) connect() error {
	id, err := c.link.connect()
	if err != nil {
		return err
	}
	if id != debugPortID {
		return fmt.Errorf("%w (debug port 0x%08X)", ErrWrongChip, id)
	}
	mdm, err := c.link.readAP(chipControlAP, mdmID)
	if err != nil {
		return err
	}
	if mdm&mdmIDMask != mdmIDExpected {
		return fmt.Errorf("%w (control port 0x%08X)", ErrWrongChip, mdm)
	}
	return nil
}

// isLocked looks several times: right after a reset, every chip says that it is locked.
func (c *chip) isLocked() (bool, error) {
	var lastError error
	answers := 0
	for i := 0; i < lockCheckReads; i++ {
		status, err := c.link.readAP(chipControlAP, mdmStatus)
		if err != nil {
			lastError = err
		} else {
			answers++
			if status&mdmFlashReady != 0 && status&mdmLocked == 0 {
				return false, nil
			}
		}
		time.Sleep(5 * time.Millisecond)
	}
	if answers == 0 {
		return false, lastError
	}
	return true, nil
}

// identify checks the exact type, and returns the serial number of the chip.
func (c *chip) identify() (string, error) {
	identity, err := c.readWord(chipIdentity)
	if err != nil {
		return "", err
	}
	if identity&chipIdentityMask != chipIdentityK22 {
		return "", fmt.Errorf("%w (type 0x%08X)", ErrWrongChip, identity)
	}
	var serial [12]byte
	if err := c.link.readWords(chipSerial, serial[:]); err != nil {
		return "", err
	}
	text := ""
	for i := 0; i < len(serial); i += 4 {
		text += fmt.Sprintf("%08X", binary.LittleEndian.Uint32(serial[i:]))
	}
	return text, nil
}

func (c *chip) checkHalted() (bool, error) {
	state, err := c.readWord(coreControl)
	return state&coreIsHalted != 0, err
}

func (c *chip) halt() error {
	err := waitFor(haltTimeout, func() (bool, error) {
		if err := c.writeWord(coreControl, coreKey|coreDebug|coreHalt); err != nil {
			return false, err
		}
		return c.checkHalted()
	})
	if err != nil {
		return fmt.Errorf("the receiver's processor does not stop: %w", err)
	}
	c.isHalted = true
	return nil
}

func (c *chip) resume() error {
	c.isHalted = false
	return c.writeWord(coreControl, coreKey)
}

// resetAndHalt stops the chip before its first instruction, with all clocks at their defaults.
func (c *chip) resetAndHalt() error {
	if err := c.halt(); err != nil {
		return err
	}
	if err := c.writeWord(catchControl, catchReset); err != nil {
		return err
	}
	if _, err := c.readWord(coreControl); err != nil { // forgets earlier resets
		return err
	}
	_ = c.writeWord(resetControl, resetSystem) // the answer may get lost in the reset
	hasReset := false
	err := waitFor(haltTimeout, func() (bool, error) {
		state, err := c.readWord(coreControl)
		hasReset = hasReset || err == nil && state&coreWasReset != 0
		return hasReset && state&coreIsHalted != 0, err
	})
	if err != nil {
		return fmt.Errorf("the receiver's processor does not restart: %w", err)
	}
	return c.writeWord(catchControl, 0)
}

// resetAndRun starts the firmware as after a power-up, without the debugger.
func (c *chip) resetAndRun() error {
	if err := c.writeWord(catchControl, 0); err != nil {
		return err
	}
	_ = c.writeWord(resetControl, resetSystem)
	time.Sleep(50 * time.Millisecond)
	return waitFor(haltTimeout, func() (bool, error) {
		return true, c.resume()
	})
}

// checkWritable has to follow resetAndHalt.
func (c *chip) checkWritable() error {
	mode, err := c.link.readByte(powerMode)
	if err != nil {
		return err
	}
	if mode != powerModeRun {
		return fmt.Errorf("the chip is in power mode 0x%02X and cannot be flashed. Unplug the battery, plug it in again, and try again", mode)
	}
	protection, err := c.readWord(flashProtection)
	if err != nil {
		return err
	}
	if protection != 0xFFFFFFFF {
		return errProtected
	}
	return nil
}

func (c *chip) runFlashCommand(command uint32, address uint32, data ...uint32) error {
	status, err := c.link.flashCommand(append([]uint32{command<<24 | address}, data...))
	if err != nil {
		return err
	}
	if status&flashDone == 0 {
		err = waitFor(flashTimeout, func() (bool, error) {
			var err error
			status, err = c.link.readByte(flashStatus)
			return status&flashDone != 0, err
		})
		if err != nil {
			return err
		}
	}
	if status&flashErrors != 0 {
		_ = c.link.writeByte(flashStatus, flashOldErrors)
		return fmt.Errorf("the chip could not write its flash at 0x%05X (status 0x%02X)", address, status)
	}
	return nil
}

func (c *chip) eraseSector(address uint32) error {
	return c.runFlashCommand(commandEraseSector, address)
}

// writeSector changes one sector of 2 KB. It erases only when it has to, and writes only
// what is different, so that an interrupted flash can simply be repeated.
func (c *chip) writeSector(address uint32, content []byte) error {
	current := make([]byte, sectorSize)
	if err := c.link.readWords(address, current); err != nil {
		return err
	}
	for offset := 0; offset < sectorSize; offset += 4 {
		old, new := wordAt(current, offset), wordAt(content, offset)
		if old != new && old != 0xFFFFFFFF {
			if err := c.eraseSector(address); err != nil {
				return err
			}
			for i := range current {
				current[i] = 0xFF
			}
			break
		}
	}
	program := func(from, to int) error {
		for offset := from; offset < to; offset += 4 {
			if value := wordAt(content, offset); value != wordAt(current, offset) {
				if err := c.runFlashCommand(commandProgram, address+uint32(offset), value); err != nil {
					return err
				}
			}
		}
		return nil
	}
	parts := [][2]int{{0, sectorSize}}
	switch address {
	case 0: // first of all what keeps the chip unlocked, in case the power goes away
		parts = [][2]int{{configStart, configStart + configSize}, {0, configStart}, {configStart + configSize, sectorSize}}
	case markSector: // at the very end what says that a complete firmware is there
		parts = [][2]int{{0, infoOffset}, {infoOffset + infoSize, sectorSize}, {infoOffset, infoOffset + infoSize}}
	}
	for _, part := range parts {
		if err := program(part[0], part[1]); err != nil {
			return err
		}
	}
	return nil
}

func wordAt(data []byte, offset int) uint32 {
	return binary.LittleEndian.Uint32(data[offset:])
}

func putWord(data []byte, offset int, value uint32) {
	binary.LittleEndian.PutUint32(data[offset:], value)
}

// eraseEverything unlocks a locked chip. The chip only accepts it while it is held in reset, so
// without a wire to nRESET somebody has to hold it by hand: say tells when.
func (c *chip) eraseEverything(say func(step string)) error {
	_ = c.link.setReset(true)
	say(StepHoldReset)
	end := time.Now().Add(60 * time.Second)
	for {
		err := c.tryToErase()
		if err == nil {
			break
		}
		if time.Now().After(end) {
			_ = c.link.setReset(false)
			if status, readError := c.link.readAP(chipControlAP, mdmStatus); readError == nil && status&mdmEraseEnabled == 0 {
				return errors.New("this chip is locked for good, erasing it was disabled")
			}
			return errors.New("the chip did not accept the erase. Connect the pad nReset to GND, then try again")
		}
	}
	say(StepReleaseReset)
	if err := c.stopInReset(60 * time.Second); err != nil {
		return fmt.Errorf("the chip is erased, but does not start. If nReset is connected to GND, remove that wire, then try again (%w)", err)
	}
	return nil
}

// stopInReset stops the processor on its way out of a reset, before it does anything.
func (c *chip) stopInReset(timeout time.Duration) error {
	if err := c.link.writeAP(chipControlAP, mdmOrder, mdmHaltRequest|mdmHoldCore); err != nil {
		return err
	}
	_ = c.link.setReset(false)
	if err := waitFor(timeout, c.statusHas(mdmNotInReset|mdmFlashReady)); err != nil {
		return err
	}
	err := waitFor(haltTimeout, func() (bool, error) {
		return true, c.writeWord(coreControl, coreKey|coreDebug|coreHalt)
	})
	if err != nil {
		return err
	}
	if err := c.link.writeAP(chipControlAP, mdmOrder, mdmHaltRequest); err != nil {
		return err
	}
	if err := waitFor(haltTimeout, c.statusHas(mdmCoreHalted)); err != nil {
		return err
	}
	if err := c.link.writeAP(chipControlAP, mdmOrder, 0); err != nil {
		return err
	}
	return c.halt()
}

// stopCrashing gets hold of a chip with an empty or unfinished firmware. It crashes and restarts
// over and over, and does not answer in between.
func (c *chip) stopCrashing() error {
	if err := c.link.writeAP(chipControlAP, mdmOrder, mdmSystemReset|mdmHaltRequest|mdmHoldCore); err != nil {
		return err
	}
	time.Sleep(10 * time.Millisecond)
	return c.stopInReset(haltTimeout)
}

func (c *chip) tryToErase() error {
	if err := waitFor(500*time.Millisecond, c.statusHas(mdmFlashReady)); err != nil {
		return err
	}
	// The first one is ignored when the chip is locked.
	if err := c.link.writeAP(chipControlAP, mdmOrder, mdmSystemReset|mdmHoldCore); err != nil {
		return err
	}
	if err := c.link.writeAP(chipControlAP, mdmOrder, mdmErase|mdmSystemReset|mdmHoldCore); err != nil {
		return err
	}
	if err := waitFor(time.Second, c.statusHas(mdmEraseAccepted)); err != nil {
		return err
	}
	err := waitFor(10*time.Second, func() (bool, error) {
		order, err := c.link.readAP(chipControlAP, mdmOrder)
		return order&mdmErase == 0, err
	})
	if err != nil {
		return err
	}
	return waitFor(time.Second, func() (bool, error) {
		status, err := c.link.readAP(chipControlAP, mdmStatus)
		return status&mdmLocked == 0, err
	})
}
