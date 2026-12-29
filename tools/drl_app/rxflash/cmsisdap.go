package rxflash

import (
	"encoding/binary"
	"errors"
	"fmt"
	"time"
)

// Commands of the CMSIS-DAP protocol.
const (
	dapInfo              = 0x00
	dapConnect           = 0x02
	dapDisconnect        = 0x03
	dapTransferConfigure = 0x04
	dapTransfer          = 0x05
	dapTransferBlock     = 0x06
	dapWriteAbort        = 0x08
	dapSwjPins           = 0x10
	dapSwjClock          = 0x11
	dapSwjSequence       = 0x12
	dapSwdConfigure      = 0x13

	dapInfoPacketSize = 0xFF
	dapPortSwd        = 1
	dapPinReset       = 1 << 7
	dapAckOK          = 1
	dapAckWait        = 2
	dapAckFault       = 4

	swdClockHz = 2000000
)

type cmsisDap struct {
	registers
	port       usbPort
	packetSize int
	isReset    bool // nRESET is held low
}

func newCmsisDap(port usbPort) (link, error) {
	dap := &cmsisDap{port: port, packetSize: min(64, port.packetSize())}
	dap.registers.wire = dap
	answer, err := dap.command(dapInfo, dapInfoPacketSize)
	if err != nil {
		return nil, err
	}
	if len(answer) >= 3 && answer[0] == 2 {
		if size := int(binary.LittleEndian.Uint16(answer[1:])); size >= 64 {
			dap.packetSize = min(size, port.packetSize()) // so that every answer is a single USB packet
		}
	}
	return dap, nil
}

// command sends one command and returns the answer without the repeated command byte.
func (dap *cmsisDap) command(data ...byte) ([]byte, error) {
	if err := dap.port.write(data); err != nil {
		return nil, fmt.Errorf("the probe does not take commands: %w", err)
	}
	answer, err := dap.port.read(dap.packetSize, 5*time.Second)
	if err != nil {
		return nil, fmt.Errorf("the probe does not answer: %w", err)
	}
	if len(answer) < 2 || answer[0] != data[0] {
		return nil, errors.New("the probe gave a wrong answer. Unplug it and plug it in again")
	}
	return answer[1:], nil
}

// order is a command that answers with 0 when it worked.
func (dap *cmsisDap) order(data ...byte) error {
	answer, err := dap.command(data...)
	if err == nil && answer[0] != 0 {
		err = fmt.Errorf("the probe refused command 0x%02X", data[0])
	}
	return err
}

func (dap *cmsisDap) connect() (uint32, error) {
	answer, err := dap.command(dapConnect, dapPortSwd)
	if err != nil {
		return 0, err
	}
	if answer[0] != dapPortSwd {
		return 0, errors.New("the probe does not support SWD")
	}
	clock := binary.LittleEndian.AppendUint32([]byte{dapSwjClock}, swdClockHz)
	for _, order := range [][]byte{
		clock,
		{dapTransferConfigure, 2, 0x50, 0, 0, 0}, // 2 idle cycles, 80 retries when the chip says "wait"
		{dapSwdConfigure, 0},
		{dapSwjSequence, 56, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF},
		{dapSwjSequence, 16, 0x9E, 0xE7}, // from JTAG to SWD
		{dapSwjSequence, 56, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF},
		{dapSwjSequence, 8, 0x00},
	} {
		if err := dap.order(order...); err != nil {
			return 0, err
		}
	}

	values, err := dap.transfer([]dapAccess{{request: dpIDR | requestRead}})
	if err != nil {
		return 0, ErrNoChip
	}
	return values[0], dap.wakeUp()
}

func (dap *cmsisDap) clearErrors() error {
	return dap.order(dapWriteAbort, 0, abortClearErrors, 0, 0, 0)
}

func ackError(ack byte) error {
	switch ack {
	case dapAckWait:
		return errors.New("the chip is busy")
	case dapAckFault:
		return errors.New("the chip refused an access")
	}
	return errors.New("the connection to the chip was lost. Check the wires and the battery")
}

// transfer does the accesses in order, in as few packets as possible, and returns what was read.
func (dap *cmsisDap) transfer(accesses []dapAccess) ([]uint32, error) {
	var values []uint32
	for len(accesses) > 0 {
		packet := []byte{dapTransfer, 0, 0}
		count, answerSize := 0, 3
		for _, access := range accesses {
			size, readSize := 1, 4
			if !access.isRead() {
				size, readSize = 5, 0
			}
			if len(packet)+size > dap.packetSize || answerSize+readSize > dap.packetSize || count == 255 {
				break
			}
			packet = append(packet, access.request)
			if !access.isRead() {
				packet = binary.LittleEndian.AppendUint32(packet, access.value)
			}
			answerSize += readSize
			count++
		}
		packet[2] = byte(count)
		answer, err := dap.command(packet...)
		if err != nil {
			return nil, err
		}
		if len(answer) < 2 {
			return nil, errors.New("the probe gave a short answer")
		}
		if int(answer[0]) != count || answer[1] != dapAckOK {
			return nil, dap.failed(answer[1])
		}
		data := answer[2:]
		for _, access := range accesses[:count] {
			if !access.isRead() {
				continue
			}
			if len(data) < 4 {
				return nil, errors.New("the probe gave a short answer")
			}
			values = append(values, binary.LittleEndian.Uint32(data))
			data = data[4:]
		}
		accesses = accesses[count:]
	}
	return values, nil
}

func (dap *cmsisDap) failed(ack byte) error {
	if ack == dapAckWait || ack == dapAckFault {
		_ = dap.clearErrors()
	}
	return ackError(ack)
}

func (dap *cmsisDap) readBlock(request byte, buffer []byte) (int, error) {
	words := min(len(buffer), dap.packetSize-4) / 4
	answer, err := dap.command(dapTransferBlock, 0, byte(words), byte(words>>8), request)
	if err != nil {
		return 0, err
	}
	if len(answer) < 3 {
		return 0, errors.New("the probe gave a short answer")
	}
	if int(binary.LittleEndian.Uint16(answer)) != words || answer[2] != dapAckOK {
		return 0, dap.failed(answer[2])
	}
	if len(answer) < 3+words*4 {
		return 0, errors.New("the probe gave a short answer")
	}
	return copy(buffer, answer[3:3+words*4]), nil
}

func (dap *cmsisDap) setReset(isLow bool) error {
	level := byte(dapPinReset)
	if isLow {
		level = 0
	}
	_, err := dap.command(dapSwjPins, level, dapPinReset, 0, 0, 0, 0)
	dap.isReset = isLow
	return err
}

func (dap *cmsisDap) close() error {
	if dap.isReset {
		_ = dap.setReset(false)
	}
	_, _ = dap.command(dapDisconnect)
	return dap.port.close()
}
