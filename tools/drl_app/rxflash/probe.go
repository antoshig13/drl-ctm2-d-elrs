// Package rxflash backs up and flashes the CTM2-D receiver over SWD, through a
// USB debug probe. It has no user interface and needs no other software.
//
// The order is: Find, Open, Check, Backup, Flash, Close.
package rxflash

import (
	"errors"
	"fmt"
	"time"
)

// Kinds of probes.
const (
	KindCmsisDap = "CMSIS-DAP"
	KindStLink   = "ST-Link"
	KindJLink    = "J-Link"
)

// ProbeInfo describes a debug probe that is plugged in.
type ProbeInfo struct {
	ID      string `json:"id"`   // stays the same while the probe is plugged in
	Name    string `json:"name"` // for the user
	Kind    string `json:"kind"`
	Problem string `json:"problem"` // not empty: the probe was seen, but cannot be used, and this says why

	open     func() (usbPort, error)
	openLink func() (link, error) // instead of open, for probes that need their maker's library
}

// Find lists the probes that are plugged in. It is cheap enough to call every second.
func Find() ([]ProbeInfo, error) {
	return findProbes()
}

// usbPort carries whole packets to and from a probe.
type usbPort interface {
	packetSize() int
	write(packet []byte) error
	read(size int, timeout time.Duration) ([]byte, error)
	close() error
}

// link is what the rest of the package needs from a probe.
type link interface {
	// connect starts SWD and returns the ID of the debug port.
	connect() (uint32, error)
	readAP(ap uint8, register uint8) (uint32, error)
	writeAP(ap uint8, register uint8, value uint32) error
	// Whole, aligned 32-bit words.
	readWords(address uint32, buffer []byte) error
	writeWords(address uint32, data []byte) error
	readByte(address uint32) (byte, error)
	writeByte(address uint32, value byte) error
	// flashCommand hands command words to the flash controller, starts it, and returns its status.
	flashCommand(words []uint32) (byte, error)
	// setReset pulls the wire to nRESET low, if there is one.
	setReset(isLow bool) error
	close() error
}

// ErrNoChip means that the probe works, but nothing answers on its wires.
var ErrNoChip = errors.New("the probe works, but no chip answers. Plug in the drone's battery, and check the wires SWDIO, SWCLK and GND")

func (probe ProbeInfo) connect() (link, error) {
	if probe.Problem != "" {
		return nil, errors.New(probe.Problem)
	}
	if probe.openLink != nil {
		return probe.openLink()
	}
	if probe.open == nil {
		return nil, errors.New("this probe is not plugged in any more")
	}
	port, err := probe.open()
	if err != nil {
		return nil, err
	}
	link, err := newLink(probe.Kind, port)
	if err != nil {
		_ = port.close()
	}
	return link, err
}

func newLink(kind string, port usbPort) (link, error) {
	switch kind {
	case KindCmsisDap:
		return newCmsisDap(port)
	case KindStLink:
		return newStLink(port)
	}
	return nil, fmt.Errorf("unknown kind of probe %q", kind)
}
