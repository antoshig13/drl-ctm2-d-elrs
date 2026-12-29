package radio

import (
	"bytes"
	"encoding/json"
	"errors"
	"fmt"
	"io/fs"
	"os"
	"path"
	"path/filepath"
	"regexp"
	"sort"
	"strings"

	"drlapp/disk"
)

// The record of what this program installed. The script on the radio skips names that start with a dot.
const recordName = pilotsFolder + "/.installed.json"

type Record struct {
	Version string            `json:"version"`
	Files   map[string]string `json:"files"` // the hash of each file by its path
}

// InstalledVersion is what is on the radio now: a version, "older" when that is not known, or nothing.
func InstalledVersion(card *Card, pack *Package) string {
	in := &installer{root: card.Root, pack: pack}
	in.readRecord()
	main := in.hash(toolsFolder + "/racedeck.lua")
	switch {
	case main == hashOf(pack.files[toolsFolder+"/racedeck.lua"]):
		return pack.Version
	case main != "" && main == in.record.Files[toolsFolder+"/racedeck.lua"]:
		return in.record.Version
	case main != "" || in.hash(toolsFolder+"/ctmvtx.lua") != "":
		return "older"
	}
	return ""
}

// Report is what happened, for the person in front of the screen.
type Report struct {
	Written []string `json:"written"`
	Removed []string `json:"removed"`
	Moved   []string `json:"moved"`  // pilots, to where the script finds them
	Kept    []string `json:"kept"`   // the person's own files that were in the way
	NoRoom  []string `json:"noRoom"` // pilots without their pictures
}

// IsEmpty says that everything was up to date already.
func (report *Report) IsEmpty() bool {
	return len(report.Written)+len(report.Removed)+len(report.Moved) == 0
}

// ErrNewer means that the radio has a later version than the package.
var ErrNewer = errors.New("the radio has a newer version")

// The names our scripts have had in the radio's menu, and their files.
var (
	menuName   = regexp.MustCompile(`TNS\|(DRL Race Deck|DRL OTA Pit Stop|CTM VTX|CTM RX update)\|TNE`)
	oldScripts = []string{"ctmvtx.lua", "ctmupd.lua"}
)

// Where the folder of the pilots ended up when it was copied by hand.
var wrongPlaces = []string{"RACEDECK", "SCRIPTS/TOOLS/RACEDECK", "SCRIPTS/SCRIPTS/RACEDECK", pilotsFolder + "/RACEDECK"}

var noPicture = hashOf(nil)

type installer struct {
	root   string
	pack   *Package
	record Record // from the last time
	report Report

	withoutPictures bool

	progress func(name string, done, total int)
}

// Install brings the radio to the version of the package. Starting it again after an error is safe.
func Install(card *Card, pack *Package, progress func(name string, done, total int)) (*Report, error) {
	in := &installer{root: card.Root, pack: pack, progress: progress}
	in.readRecord()
	if in.record.Version != "" && compareVersions(in.record.Version, pack.Version) > 0 {
		return nil, ErrNewer
	}
	if err := in.makeItFit(); err != nil {
		return nil, err // before anything is changed
	}
	for _, step := range []func() error{in.rescuePilots, in.writeFiles, in.removeOldScripts, in.removeOldPictures, in.writeRecord} {
		if err := step(); err != nil {
			return &in.report, err
		}
	}
	return &in.report, nil
}

// spaceNeeded is a little more than it takes: new files are complete before old ones are deleted, and SD cards
// give each file and folder whole blocks.
func (in *installer) spaceNeeded() (size uint64) {
	const block = 32 << 10
	for name, content := range in.pack.files {
		if in.withoutPictures && isPilot(name) {
			content = nil
		}
		if hash := in.hash(name); hash != hashOf(content) && !(in.withoutPictures && isPilot(name) && hash != "") {
			size += (uint64(len(content))/block + 2) * block
		}
	}
	return size
}

// makeItFit leaves the pictures of our pilots out when the SD card has no room for them. If the scripts still don't
// fit, our pictures that are on it already have to go too. The person's own pictures are never touched.
//
// An empty file takes the place of each picture: DRL Race Deck lists the pilot by the name of the file, and
// shows the colors when there is no picture in it.
func (in *installer) makeItFit() error {
	if disk.Check(in.root, in.spaceNeeded()) == nil {
		return nil
	}
	in.withoutPictures = true
	needed := in.spaceNeeded()
	err := disk.Check(in.root, needed)
	var full *disk.FullError
	if !errors.As(err, &full) {
		return err
	}
	var ours []string
	size := uint64(0)
	for name, content := range in.pack.files {
		if hash := in.hash(name); isPilot(name) && hash != "" && (hash == hashOf(content) || in.isUntouched(name)) {
			ours = append(ours, name)
			if info, err := os.Stat(in.path(name)); err == nil {
				size += uint64(info.Size())
			}
		}
	}
	if full.Free+size < needed {
		return err
	}
	for _, name := range ours {
		if err := os.Truncate(in.path(name), 0); err != nil {
			return err
		}
	}
	return nil
}

func isPilot(name string) bool {
	_, ok := pictureAt(strings.TrimPrefix(name, pilotsFolder+"/"))
	return ok
}

func (in *installer) path(name string) string {
	return filepath.Join(in.root, filepath.FromSlash(name))
}

func (in *installer) hash(name string) string {
	data, err := os.ReadFile(in.path(name))
	if err != nil {
		return ""
	}
	return hashOf(data)
}

// isUntouched says whether this is still the file that this program put there, or a pilot without a picture.
func (in *installer) isUntouched(name string) bool {
	hash := in.hash(name)
	return hash != "" && (hash == in.record.Files[name] || hash == noPicture && isPilot(name))
}

func (in *installer) readRecord() {
	data, err := os.ReadFile(in.path(recordName))
	if err != nil || json.Unmarshal(data, &in.record) != nil {
		in.record = Record{}
	}
	for name := range in.record.Files {
		if !isOurPlace(name) {
			delete(in.record.Files, name)
		}
	}
}

func (in *installer) writeRecord() error {
	record := Record{Version: in.pack.Version, Files: map[string]string{}}
	for name, content := range in.pack.files {
		if hash := hashOf(content); in.hash(name) == hash {
			record.Files[name] = hash
		}
	}
	data, err := json.MarshalIndent(record, "", " ")
	if err != nil {
		return err
	}
	if old, err := os.ReadFile(in.path(recordName)); err == nil && bytes.Equal(old, data) {
		return nil
	}
	return in.write(recordName, data)
}

// write replaces a file in one step, so that a pulled cable doesn't leave half a script.
func (in *installer) write(name string, content []byte) error {
	target := in.path(name)
	if err := os.MkdirAll(filepath.Dir(target), 0o755); err != nil {
		return err
	}
	temporary := filepath.Join(filepath.Dir(target), ".installing.tmp")
	file, err := os.Create(temporary)
	if err != nil {
		return err
	}
	_, err = file.Write(content)
	if err == nil {
		err = file.Sync()
	}
	if closing := file.Close(); err == nil {
		err = closing
	}
	if err == nil {
		err = os.Rename(temporary, target)
	}
	if err != nil {
		os.Remove(temporary)
		return err
	}
	if in.hash(name) != hashOf(content) {
		return fmt.Errorf("%s reads back differently, the SD card may be faulty", name)
	}
	os.Remove(filepath.Join(filepath.Dir(target), "._"+filepath.Base(target))) // macOS leaves these on SD cards
	return nil
}

func (in *installer) remove(name string) error {
	err := os.Remove(in.path(name))
	if errors.Is(err, fs.ErrNotExist) {
		return nil
	}
	if err == nil {
		in.report.Removed = append(in.report.Removed, name)
	}
	return err
}

// removeEmptyFolders from this one upwards. A folder with anything in it stays.
func (in *installer) removeEmptyFolders(name string) {
	for name != "." && name != "SCRIPTS" && name != toolsFolder && name != pilotsFolder {
		if os.Remove(in.path(name)) != nil {
			return
		}
		name = path.Dir(name)
	}
}

func (in *installer) namesIn(folder string) (names []string) {
	entries, _ := os.ReadDir(in.path(folder))
	for _, entry := range entries {
		names = append(names, entry.Name())
	}
	return names
}

// picture is a pilot in RACEDECK/<season>/<number and text>/<pilot>.png
type picture struct{ season, number, pilot string }

var picturePath = regexp.MustCompile(`(?i)^([^/]+)/0*(\d+)[^/]*/([^/.][^/]*)\.(?:png|jpe?g|bmp)$`)

func pictureAt(name string) (picture, bool) {
	match := picturePath.FindStringSubmatch(name)
	if match == nil {
		return picture{}, false
	}
	return picture{strings.ToLower(match[1]), match[2], strings.ToLower(match[3])}, true
}

// sameCopies are the pictures of a pilot in the season that the radio shows, by their path.
func (in *installer) sameCopies(wanted picture) (names []string) {
	for _, season := range in.namesIn(pilotsFolder) {
		if strings.ToLower(season) != wanted.season {
			continue
		}
		for _, folder := range in.namesIn(pilotsFolder + "/" + season) {
			for _, file := range in.namesIn(pilotsFolder + "/" + season + "/" + folder) {
				relative := season + "/" + folder + "/" + file
				if found, ok := pictureAt(relative); ok && found.pilot == wanted.pilot {
					names = append(names, pilotsFolder+"/"+relative)
				}
			}
		}
	}
	return names
}

// rescuePilots moves pilots to where the script looks for them. Nothing is overwritten.
func (in *installer) rescuePilots() error {
	for _, place := range wrongPlaces {
		var files []string
		filepath.WalkDir(in.path(place), func(file string, entry fs.DirEntry, err error) error {
			if err == nil && !entry.IsDir() && !strings.HasPrefix(entry.Name(), ".") {
				if relative, err := filepath.Rel(in.path(place), file); err == nil {
					files = append(files, filepath.ToSlash(relative))
				}
			}
			return nil
		})
		for _, relative := range files {
			from, to := place+"/"+relative, pilotsFolder+"/"+relative
			info, isPicture := pictureAt(relative)
			switch {
			case in.isPackagePicture(from):
				if err := in.remove(from); err != nil { // it is installed in the right place
					return err
				}
			case isPicture && len(in.sameCopies(info)) == 0:
				if err := os.MkdirAll(filepath.Dir(in.path(to)), 0o755); err != nil {
					return err
				}
				if err := os.Rename(in.path(from), in.path(to)); err != nil {
					return err
				}
				in.report.Moved = append(in.report.Moved, to)
			default:
				in.report.Kept = append(in.report.Kept, from)
			}
			in.removeEmptyFolders(path.Dir(from))
		}
	}
	return nil
}

// isPackagePicture says whether a file is one of the pictures of the package, under any name.
func (in *installer) isPackagePicture(name string) bool {
	hash := in.hash(name)
	for other, content := range in.pack.files {
		if strings.HasPrefix(other, pilotsFolder+"/") && hashOf(content) == hash {
			return true
		}
	}
	return false
}

func (in *installer) writeFiles() error {
	names := make([]string, 0, len(in.pack.files))
	for name := range in.pack.files {
		names = append(names, name)
	}
	sort.Strings(names)
	for i, name := range names {
		in.progress(name, i, len(names))
		content := in.pack.files[name]
		if info, ok := pictureAt(strings.TrimPrefix(name, pilotsFolder+"/")); ok {
			keep, err := in.makeRoom(name, info, content)
			if err != nil {
				return err
			}
			if keep != "" {
				in.report.Kept = append(in.report.Kept, keep)
				continue
			}
		}
		if in.withoutPictures && isPilot(name) {
			if hash := in.hash(name); hash != "" && hash != noPicture {
				continue // the picture that is there can stay
			}
			in.report.NoRoom = append(in.report.NoRoom, name)
			content = nil
		}
		if in.hash(name) == hashOf(content) {
			continue
		}
		if err := in.write(name, content); err != nil {
			return err
		}
		in.report.Written = append(in.report.Written, name)
	}
	return nil
}

// makeRoom removes our own older picture of a pilot. It returns the person's own picture when there is one:
// that stays, and the one of the package is left out, or the pilot would be there twice.
func (in *installer) makeRoom(name string, info picture, content []byte) (string, error) {
	for _, copy := range in.sameCopies(info) {
		if strings.EqualFold(copy, name) {
			if hash := in.hash(copy); hash != hashOf(content) && !in.isUntouched(copy) {
				return copy, nil
			}
			continue
		}
		found, _ := pictureAt(strings.TrimPrefix(copy, pilotsFolder+"/"))
		if !in.isUntouched(copy) && !(found.number == info.number && in.hash(copy) == hashOf(content)) {
			return copy, nil
		}
		if err := in.remove(copy); err != nil {
			return "", err
		}
		in.removeEmptyFolders(path.Dir(copy))
	}
	return "", nil
}

// removeOldScripts deletes earlier versions of our scripts, and what the radio compiled from any of them:
// it can keep starting the old version from a .luac file. Other scripts are not touched.
func (in *installer) removeOldScripts() error {
	isUpdate := len(in.report.Written) > 0 || in.record.Version != in.pack.Version
	compiled := map[string]bool{}
	for name := range in.pack.files {
		if path.Dir(name) == toolsFolder && path.Ext(name) == ".lua" {
			compiled[name+"c"] = isUpdate
		}
	}
	old := map[string]bool{}
	for _, name := range oldScripts {
		old[toolsFolder+"/"+name] = true
	}
	for name := range in.record.Files {
		if path.Dir(name) == toolsFolder {
			old[name] = true // from an earlier release, unless the package still has it
		}
	}
	for _, file := range in.namesIn(toolsFolder) {
		name := toolsFolder + "/" + file
		if strings.EqualFold(path.Ext(file), ".lua") && !strings.HasPrefix(file, ".") {
			if data, err := os.ReadFile(in.path(name)); err == nil && menuName.Match(data) {
				old[name] = true // a copy under another name, such as "racedeck (1).lua"
			}
		}
	}
	for name := range in.pack.files {
		for other := range old {
			if strings.EqualFold(name, other) { // the SD card doesn't tell RaceDeck.lua from racedeck.lua
				delete(old, other)
			}
		}
	}
	for name := range old {
		if strings.EqualFold(path.Ext(name), ".lua") {
			compiled[name+"c"] = true
		}
	}
	for name, isOutdated := range compiled {
		if isOutdated {
			old[name] = true
		}
	}
	names := make([]string, 0, len(old))
	for name := range old {
		names = append(names, name)
	}
	sort.Strings(names)
	for _, name := range names {
		if err := in.remove(name); err != nil {
			return err
		}
	}
	return nil
}

// removeOldPictures deletes our pictures from the places of earlier versions, where nothing shows them any more.
func (in *installer) removeOldPictures() error {
	places := map[string]bool{}
	for _, parent := range []string{"SCRIPTS/CTMVTX", pilotsFolder} {
		for _, season := range in.namesIn(parent) {
			places[parent+"/"+season] = true // the pictures were directly in the season
		}
	}
	for place := range places {
		for _, file := range in.namesIn(place) {
			name := place + "/" + file
			if info, err := os.Stat(in.path(name)); err == nil && !info.IsDir() && in.isPackagePicture(name) {
				if err := in.remove(name); err != nil {
					return err
				}
			}
		}
		if strings.HasPrefix(place, "SCRIPTS/CTMVTX/") {
			in.removeEmptyFolders(place)
		}
	}
	for name := range in.record.Files {
		if _, isCurrent := in.pack.files[name]; !isCurrent && strings.HasPrefix(name, pilotsFolder+"/") && in.isUntouched(name) {
			if err := in.remove(name); err != nil {
				return err
			}
			in.removeEmptyFolders(path.Dir(name))
		}
	}
	return nil
}
