package rxflash

import (
	"encoding/binary"
	"errors"
	"fmt"
	"time"
)

// Commands of the ST-Link protocol, versions 2 and 3.
const (
	stGetVersion    = 0xF1
	stDebug         = 0xF2
	stDfu           = 0xF3
	stSwim          = 0xF4
	stGetMode       = 0xF5
	stGetVersion3   = 0xFB
	stDfuExit       = 0x07
	stSwimExit      = 0x01
	stReadWords     = 0x07
	stWriteWords    = 0x08
	stReadBytes     = 0x0C
	stWriteBytes    = 0x0D
	stExit          = 0x21
	stEnter         = 0x30
	stDriveReset    = 0x3C
	stLastStatus    = 0x3E
	stSetClock      = 0x43
	stReadRegister  = 0x45
	stWriteRegister = 0x46
	stOpenAP        = 0x4B
	stSetClock3     = 0x61

	stEnterSwd  = 0xA3
	stModeDfu   = 0
	stModeDebug = 2
	stModeSwim  = 3
	stOK        = 0x80
	stDebugPort = 0xFFFF
	stClock1800 = 1

	stCommandSize  = 16
	stMaxTransfer  = 1024
	stFirstWithDAP = 24 // the first firmware of version 2 that reaches debug registers
	stFirstWithAPs = 28 // the first one that has to be told which access ports are used
)

type stLink struct {
	port     usbPort
	hardware int
	firmware int
	openAPs  map[uint8]bool
	isReset  bool
}

func newStLink(port usbPort) (link, error) {
	st := &stLink{port: port, openAPs: map[uint8]bool{}}
	if err := st.leaveMode(); err != nil {
		return nil, err
	}
	answer, err := st.ask(6, stGetVersion)
	if err != nil {
		return nil, err
	}
	version := binary.BigEndian.Uint16(answer)
	st.hardware, st.firmware = int(version>>12), int(version>>6&0x3F)
	if st.hardware >= 3 {
		if answer, err = st.ask(12, stGetVersion3); err != nil {
			return nil, err
		}
		st.firmware = int(answer[2])
	}
	if st.hardware < 2 || st.hardware == 2 && st.firmware < stFirstWithDAP {
		return nil, fmt.Errorf("the firmware of this ST-Link is too old (V%dJ%d). Update it with ST's program STSW-LINK007", st.hardware, st.firmware)
	}
	return st, nil
}

// ask sends a command, and reads an answer if size is not 0.
func (st *stLink) ask(size int, command ...byte) ([]byte, error) {
	if err := st.port.write(append(command, make([]byte, stCommandSize-len(command))...)); err != nil {
		return nil, fmt.Errorf("the ST-Link does not take commands: %w", err)
	}
	if size == 0 {
		return nil, nil
	}
	answer, err := st.port.read(size, 5*time.Second)
	if err != nil {
		return nil, fmt.Errorf("the ST-Link does not answer: %w", err)
	}
	if len(answer) < size {
		return nil, errors.New("the ST-Link gave a short answer")
	}
	return answer[:size], nil
}

func stStatus(answer []byte) error {
	switch status := binary.LittleEndian.Uint16(answer); status {
	case stOK:
		return nil
	case 0x04, 0x05, 0x09:
		return ErrNoChip
	default:
		return fmt.Errorf("the ST-Link reports error 0x%02X. Check the wires and the battery", status)
	}
}

// order is a debug command that answers with a status only.
func (st *stLink) order(command ...byte) error {
	answer, err := st.ask(2, append([]byte{stDebug}, command...)...)
	if err != nil {
		return err
	}
	return stStatus(answer)
}

func (st *stLink) leaveMode() error {
	answer, err := st.ask(2, stGetMode)
	if err != nil {
		return err
	}
	switch answer[0] {
	case stModeDfu:
		_, err = st.ask(0, stDfu, stDfuExit)
	case stModeDebug:
		_, err = st.ask(0, stDebug, stExit)
	case stModeSwim:
		_, err = st.ask(0, stSwim, stSwimExit)
	}
	return err
}

func (st *stLink) connect() (uint32, error) {
	if err := st.leaveMode(); err != nil {
		return 0, err
	}
	st.openAPs = map[uint8]bool{}
	var err error
	if st.hardware >= 3 {
		var answer []byte
		if answer, err = st.ask(8, stDebug, stSetClock3, 0, 0, 0xE8, 0x03, 0, 0); err == nil { // 1000 kHz
			err = stStatus(answer)
		}
	} else {
		err = st.order(stSetClock, stClock1800, 0)
	}
	if err != nil {
		return 0, err
	}
	if err := st.order(stEnter, stEnterSwd, 0); err != nil {
		return 0, ErrNoChip
	}
	id, err := st.readRegister(stDebugPort, dpIDR)
	if err != nil {
		return 0, ErrNoChip
	}
	return id, nil
}

func (st *stLink) readRegister(port uint16, register uint8) (uint32, error) {
	answer, err := st.ask(8, stDebug, stReadRegister, byte(port), byte(port>>8), register, 0)
	if err != nil {
		return 0, err
	}
	return binary.LittleEndian.Uint32(answer[4:]), stStatus(answer)
}

func (st *stLink) writeRegister(port uint16, register uint8, value uint32) error {
	command := []byte{stWriteRegister, byte(port), byte(port >> 8), register, 0}
	return st.order(binary.LittleEndian.AppendUint32(command, value)...)
}

func (st *stLink) openAP(ap uint8) error {
	if st.openAPs[ap] || st.hardware == 2 && st.firmware < stFirstWithAPs {
		return nil
	}
	if err := st.order(stOpenAP, ap, 0); err != nil {
		return err
	}
	st.openAPs[ap] = true
	return nil
}

func (st *stLink) readAP(ap uint8, register uint8) (uint32, error) {
	if err := st.openAP(ap); err != nil {
		return 0, err
	}
	value, err := st.readRegister(uint16(ap), register)
	st.clearErrorsAfter(err)
	return value, err
}

func (st *stLink) writeAP(ap uint8, register uint8, value uint32) error {
	if err := st.openAP(ap); err != nil {
		return err
	}
	err := st.writeRegister(uint16(ap), register, value)
	st.clearErrorsAfter(err)
	return err
}

func (st *stLink) clearErrorsAfter(err error) {
	if err != nil {
		_ = st.writeRegister(stDebugPort, dpAbort, abortClearErrors)
	}
}

func (st *stLink) memoryCommand(command byte, address uint32, size int) []byte {
	bytes := binary.LittleEndian.AppendUint32([]byte{stDebug, command}, address)
	return binary.LittleEndian.AppendUint16(bytes, uint16(size))
}

func (st *stLink) checkMemoryAccess() error {
	answer, err := st.ask(12, stDebug, stLastStatus)
	if err != nil {
		return err
	}
	err = stStatus(answer)
	st.clearErrorsAfter(err)
	return err
}

func (st *stLink) readMemory(command byte, address uint32, buffer []byte) error {
	if err := st.openAP(0); err != nil {
		return err
	}
	for len(buffer) > 0 {
		size := min(len(buffer), int(stMaxTransfer-address%stMaxTransfer))
		answer, err := st.ask(size, st.memoryCommand(command, address, size)...)
		if err != nil {
			return err
		}
		if err := st.checkMemoryAccess(); err != nil {
			return err
		}
		copy(buffer, answer)
		buffer = buffer[size:]
		address += uint32(size)
	}
	return nil
}

func (st *stLink) writeMemory(command byte, address uint32, data []byte) error {
	if err := st.openAP(0); err != nil {
		return err
	}
	for len(data) > 0 {
		size := min(len(data), int(stMaxTransfer-address%stMaxTransfer))
		if _, err := st.ask(0, st.memoryCommand(command, address, size)...); err != nil {
			return err
		}
		if err := st.port.write(data[:size]); err != nil {
			return fmt.Errorf("the ST-Link does not take data: %w", err)
		}
		if err := st.checkMemoryAccess(); err != nil {
			return err
		}
		data = data[size:]
		address += uint32(size)
	}
	return nil
}

func (st *stLink) readWords(address uint32, buffer []byte) error {
	return st.readMemory(stReadWords, address, buffer)
}

func (st *stLink) writeWords(address uint32, data []byte) error {
	return st.writeMemory(stWriteWords, address, data)
}

func (st *stLink) readByte(address uint32) (byte, error) {
	var buffer [1]byte
	err := st.readMemory(stReadBytes, address, buffer[:])
	return buffer[0], err
}

func (st *stLink) writeByte(address uint32, value byte) error {
	return st.writeMemory(stWriteBytes, address, []byte{value})
}

func (st *stLink) flashCommand(words []uint32) (byte, error) {
	var data []byte
	for _, word := range words {
		data = binary.LittleEndian.AppendUint32(data, word)
	}
	if err := st.writeWords(flashCommandWords, data); err != nil {
		return 0, err
	}
	if err := st.writeByte(flashStatus, flashDone); err != nil {
		return 0, err
	}
	return st.readByte(flashStatus)
}

func (st *stLink) setReset(isLow bool) error {
	level := byte(1)
	if isLow {
		level = 0
	}
	st.isReset = isLow
	return st.order(stDriveReset, level)
}

func (st *stLink) close() error {
	if st.isReset {
		_ = st.setReset(false)
	}
	_ = st.leaveMode()
	return st.port.close()
}
