//go:build !windows

package disk

import "syscall"

func free(folder string) (uint64, error) {
	var status syscall.Statfs_t
	err := syscall.Statfs(folder, &status)
	return uint64(status.Bavail) * uint64(status.Bsize), err
}
