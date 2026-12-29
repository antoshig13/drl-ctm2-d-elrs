//go:build !windows

package rxflash

import "errors"

func findProbes() ([]ProbeInfo, error) {
	return nil, errors.New("flashing the receiver only works on Windows so far")
}
