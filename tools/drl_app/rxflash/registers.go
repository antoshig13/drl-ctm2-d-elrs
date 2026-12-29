package rxflash

import (
	"encoding/binary"
	"errors"
	"time"
)

// One access to a debug register: bit 0 access port, bit 1 read, bits 2 and 3 the address.
const (
	requestAP   = 1 << 0
	requestRead = 1 << 1

	dpAbort   = 0x0
	dpIDR     = 0x0
	dpControl = 0x4
	dpSelect  = 0x8

	apCSW = 0x00
	apTAR = 0x04
	apDRW = 0x0C

	abortClearErrors = 0x1E

	cswWords = 0x23000052 // 32 bits, the address moves on
	cswBytes = 0x23000040 // 8 bits, the address stays

	powerUpRequest = 0x50000000
	powerUpDone    = 0xA0000000

	addressWrap = 0x400 // the address only moves on inside such a block
)

type dapAccess struct {
	request byte
	value   uint32 // for writes
}

func (access dapAccess) isRead() bool { return access.request&requestRead != 0 }

// wire does single accesses to debug registers.
type wire interface {
	// transfer does the accesses in order and returns what was read.
	transfer(accesses []dapAccess) ([]uint32, error)
	// readBlock fills the buffer by reading one register again and again.
	// It may do less, and returns the number of bytes.
	readBlock(request byte, buffer []byte) (int, error)
	clearErrors() error
}

// registers reaches access ports and memory through a wire. Probes that only
// know debug registers embed it.
type registers struct {
	wire     wire
	selected uint32
	csw      uint32
}

// forget makes the next access write the registers that are otherwise remembered.
func (dap *registers) forget() {
	dap.selected = 0xFFFFFFFF
	dap.csw = 0
}

// wakeUp powers the debug part of the chip.
func (dap *registers) wakeUp() error {
	dap.forget()
	if err := dap.wire.clearErrors(); err != nil {
		return err
	}
	if _, err := dap.transfer([]dapAccess{{dpSelect, 0}, {dpControl, powerUpRequest}}); err != nil {
		return err
	}
	dap.selected = 0
	for end := time.Now().Add(time.Second); ; {
		status, err := dap.transfer([]dapAccess{{request: dpControl | requestRead}})
		if err != nil {
			return err
		}
		if status[0]&powerUpDone == powerUpDone {
			return nil
		}
		if time.Now().After(end) {
			return errors.New("the debug port of the chip does not wake up")
		}
	}
}

func (dap *registers) transfer(accesses []dapAccess) ([]uint32, error) {
	values, err := dap.wire.transfer(accesses)
	if err != nil {
		dap.forget()
	}
	return values, err
}

// choose returns the accesses that have to come before one to this access port register.
func (dap *registers) choose(ap uint8, register uint8) []dapAccess {
	selected := uint32(ap)<<24 | uint32(register&0xF0)
	if selected == dap.selected {
		return nil
	}
	dap.selected = selected
	return []dapAccess{{dpSelect, selected}}
}

func (dap *registers) readAP(ap uint8, register uint8) (uint32, error) {
	accesses := append(dap.choose(ap, register), dapAccess{request: register&0x0C | requestAP | requestRead})
	values, err := dap.transfer(accesses)
	if err != nil {
		return 0, err
	}
	return values[0], nil
}

func (dap *registers) writeAP(ap uint8, register uint8, value uint32) error {
	_, err := dap.transfer(append(dap.choose(ap, register), dapAccess{register&0x0C | requestAP, value}))
	return err
}

// at returns the accesses that set up memory access of one size at an address.
func (dap *registers) at(address uint32, csw uint32) []dapAccess {
	accesses := dap.choose(0, 0)
	if dap.csw != csw {
		dap.csw = csw
		accesses = append(accesses, dapAccess{apCSW | requestAP, csw})
	}
	return append(accesses, dapAccess{apTAR | requestAP, address})
}

func (dap *registers) writeWords(address uint32, data []byte) error {
	for len(data) > 0 {
		accesses := dap.at(address, cswWords)
		size := min(len(data), int(addressWrap-address%addressWrap))
		for offset := 0; offset < size; offset += 4 {
			accesses = append(accesses, dapAccess{apDRW | requestAP, binary.LittleEndian.Uint32(data[offset:])})
		}
		if _, err := dap.transfer(accesses); err != nil {
			return err
		}
		data = data[size:]
		address += uint32(size)
	}
	return nil
}

// Bytes travel on the part of the bus that belongs to their address.
func (dap *registers) readByte(address uint32) (byte, error) {
	values, err := dap.transfer(append(dap.at(address, cswBytes), dapAccess{request: apDRW | requestAP | requestRead}))
	if err != nil {
		return 0, err
	}
	return byte(values[0] >> (address % 4 * 8)), nil
}

func (dap *registers) writeByte(address uint32, value byte) error {
	_, err := dap.transfer(append(dap.at(address, cswBytes), dapAccess{apDRW | requestAP, uint32(value) << (address % 4 * 8)}))
	return err
}

// flashCommand fits into one packet, which makes flashing about four times faster.
func (dap *registers) flashCommand(words []uint32) (byte, error) {
	accesses := dap.at(flashCommandWords, cswWords)
	for _, word := range words {
		accesses = append(accesses, dapAccess{apDRW | requestAP, word})
	}
	accesses = append(accesses, dap.at(flashStatus, cswBytes)...)
	accesses = append(accesses,
		dapAccess{apDRW | requestAP, flashDone}, // writing it starts the command
		dapAccess{request: apDRW | requestAP | requestRead})
	values, err := dap.transfer(accesses)
	if err != nil {
		return 0, err
	}
	return byte(values[0]), nil
}

func (dap *registers) readWords(address uint32, buffer []byte) error {
	for len(buffer) > 0 {
		if _, err := dap.transfer(dap.at(address, cswWords)); err != nil {
			return err
		}
		size := min(len(buffer), int(addressWrap-address%addressWrap))
		for done := 0; done < size; {
			count, err := dap.wire.readBlock(apDRW|requestAP|requestRead, buffer[done:size])
			if err != nil {
				dap.forget()
				return err
			}
			done += count
		}
		buffer = buffer[size:]
		address += uint32(size)
	}
	return nil
}
