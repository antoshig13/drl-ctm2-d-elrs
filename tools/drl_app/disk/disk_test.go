package disk

import (
	"path/filepath"
	"testing"
)

func TestRealDisk(t *testing.T) {
	folder := filepath.Join(t.TempDir(), "not", "there yet")
	if err := Check(folder, 1); err != nil {
		t.Error(err)
	}
	if size, err := free(t.TempDir()); err != nil || size == 0 {
		t.Error(size, err)
	}
	if Check(folder, 1<<62) == nil {
		t.Error("no disk is that large")
	}
}

func TestText(t *testing.T) {
	want := "2.1 MB are needed, and only 2.0 MB are free"
	if got := (&FullError{Needed: 2_000_001, Free: 2_000_000}).Error(); got != want {
		t.Error(got)
	}
}
