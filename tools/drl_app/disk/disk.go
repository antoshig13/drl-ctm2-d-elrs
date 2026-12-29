// Package disk checks for free space before anything is changed.
package disk

import (
	"fmt"
	"os"
	"path/filepath"
)

// FullError says that there is not enough space.
type FullError struct{ Needed, Free uint64 }

func (err *FullError) Error() string {
	return fmt.Sprintf("%s MB are needed, and only %s MB are free", megabytes(err.Needed, true), megabytes(err.Free, false))
}

// megabytes is never rounded to the wrong side, or it would say that 2.0 of 2.0 are not enough.
func megabytes(size uint64, isRoundedUp bool) string {
	tenths := size / 100_000
	if isRoundedUp && size%100_000 > 0 {
		tenths++
	}
	return fmt.Sprintf("%d.%d", tenths/10, tenths%10)
}

// freeIn is replaced by Pretend.
var freeIn = free

// Pretend is for tests: every disk has this much space until the returned function is called.
func Pretend(size uint64) (stop func()) {
	freeIn = func(string) (uint64, error) { return size, nil }
	return func() { freeIn = free }
}

// Check returns a FullError when the disk of this folder has less space than needed. The folder may not exist yet.
// A disk that doesn't tell its free space passes: writing then fails without damage.
func Check(folder string, needed uint64) error {
	for {
		if _, err := os.Stat(folder); err == nil || filepath.Dir(folder) == folder {
			break
		}
		folder = filepath.Dir(folder)
	}
	available, err := freeIn(folder)
	if err == nil && available < needed {
		return &FullError{Needed: needed, Free: available}
	}
	return nil
}
