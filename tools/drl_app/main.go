// DRL Pit Crew puts DRL Race Deck and DRL OTA Pit Stop onto an EdgeTX radio, and the firmware onto the receiver.
// The window is a page that this program serves to this computer only.
package main

import (
	"crypto/rand"
	"crypto/subtle"
	"embed"
	"encoding/hex"
	"encoding/json"
	"flag"
	"fmt"
	"net"
	"net/http"
	"os"
	"path/filepath"
	"sync"
	"time"

	"drlapp/radio"
	"drlapp/rxflash"
)

// build.py puts the files of package/ there.
var (
	//go:embed package/radio-sd-card.zip
	builtInZip []byte
	//go:embed package/version.txt
	builtInVersion string
	//go:embed package/firmware.hex
	builtInFirmware []byte
	//go:embed package/swd-pinout.jpg
	wiring []byte
	//go:embed fonts/*.woff2
	fonts embed.FS
	//go:embed page.html
	page []byte
)

const (
	releases = "https://github.com/antoshig13/drl-ctm2-d-elrs/releases/latest"
	title    = "DRL Pit Crew"
	usualURL = "127.0.0.1:47361" // the same every time, so that a second start notices the first
)

// State is all that the window shows.
type State struct {
	Release  Release       `json:"release"`
	Radio    RadioState    `json:"radio"`
	Receiver ReceiverState `json:"receiver"`
}

// Release is what gets installed.
type Release struct {
	Version string `json:"version"` // empty while looking for the latest one
	Note    string `json:"note"`    // why it is not the one from GitHub
	NewApp  bool   `json:"newApp"`  // there is a later version of this program
}

type app struct {
	token string

	mutex    sync.Mutex
	state    State
	pack     *radio.Package
	firmware *rxflash.Image
	watchers map[chan struct{}]bool // the open windows
	lastSeen time.Time              // of a window
	busy     int                    // jobs that must not be interrupted
}

func (a *app) change(edit func(state *State)) {
	a.mutex.Lock()
	defer a.mutex.Unlock()
	edit(&a.state)
	for watcher := range a.watchers {
		select {
		case watcher <- struct{}{}:
		default: // it has not shown the previous change yet, and will show both
		}
	}
}

// work keeps the program running until a job is finished, also when the window is closed.
func (a *app) work(job func()) {
	a.mutex.Lock()
	a.busy++
	a.mutex.Unlock()
	finished := make(chan struct{})
	go func() {
		for {
			stayAwake() // a computer that falls asleep would stop in the middle
			select {
			case <-finished:
				return
			case <-time.After(20 * time.Second):
			}
		}
	}()
	job()
	close(finished)
	a.mutex.Lock()
	a.busy--
	a.mutex.Unlock()
}

func (a *app) image() *rxflash.Image {
	a.mutex.Lock()
	defer a.mutex.Unlock()
	return a.firmware
}

func (a *app) findRelease(url string) {
	builtIn, err := radio.OpenPackage(builtInZip, builtInVersion)
	if err != nil {
		panic(err) // build.py has tested it
	}
	firmware, err := rxflash.ParseHex(builtInFirmware)
	if err != nil {
		panic(err)
	}
	latest, err := radio.Download(url, builtIn.Version)
	note := ""
	if err != nil {
		note = "GitHub could not be reached, so this is the built-in version."
	}
	if latest == nil {
		latest = builtIn
	}
	if latest.Firmware != nil {
		if image, err := rxflash.ParseHex(latest.Firmware); err != nil {
			note = "The receiver's firmware of this release can't be used: " + err.Error() + "."
		} else {
			firmware = image
		}
	}
	a.mutex.Lock()
	a.pack, a.firmware = latest, firmware
	a.mutex.Unlock()
	newApp := latest.HasApp && radio.IsNewer(latest.Version, builtIn.Version)
	a.change(func(state *State) { state.Release = Release{Version: latest.Version, Note: note, NewApp: newApp} })
}

func (a *app) isAllowed(request *http.Request, token string) bool {
	host, _, _ := net.SplitHostPort(request.Host) // another name means that a web page is trying
	return host == "127.0.0.1" && subtle.ConstantTimeCompare([]byte(token), []byte(a.token)) == 1
}

func (a *app) servePage(answer http.ResponseWriter, request *http.Request) {
	if request.URL.Path != "/" || !a.isAllowed(request, request.URL.Query().Get("token")) {
		http.NotFound(answer, request)
		return
	}
	answer.Header().Set("Content-Type", "text/html; charset=utf-8")
	answer.Header().Set("Cache-Control", "no-store")
	answer.Header().Set("Referrer-Policy", "no-referrer")
	answer.Header().Set("Content-Security-Policy",
		"default-src 'none'; img-src 'self'; font-src 'self'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; connect-src 'self'; frame-ancestors 'none'")
	answer.Write(page)
}

func (a *app) serveWiring(answer http.ResponseWriter, request *http.Request) {
	if !a.isAllowed(request, request.URL.Query().Get("token")) {
		http.NotFound(answer, request)
		return
	}
	answer.Header().Set("Content-Type", "image/jpeg")
	answer.Write(wiring)
}

// serveState sends the state each time it changes, for as long as the window is open.
func (a *app) serveState(answer http.ResponseWriter, request *http.Request) {
	if !a.isAllowed(request, request.URL.Query().Get("token")) {
		http.NotFound(answer, request)
		return
	}
	answer.Header().Set("Content-Type", "text/event-stream")
	answer.Header().Set("Cache-Control", "no-store")
	watcher := make(chan struct{}, 1)
	watcher <- struct{}{}
	a.mutex.Lock()
	a.watchers[watcher] = true
	a.mutex.Unlock()
	defer func() {
		a.mutex.Lock()
		delete(a.watchers, watcher)
		a.lastSeen = time.Now()
		a.mutex.Unlock()
	}()
	for {
		select {
		case <-request.Context().Done():
			return
		case <-watcher:
		}
		a.mutex.Lock()
		data, _ := json.Marshal(a.state)
		a.mutex.Unlock()
		if _, err := fmt.Fprintf(answer, "data: %s\n\n", data); err != nil {
			return
		}
		answer.(http.Flusher).Flush()
	}
}

// action is a button of the window. The header can't be sent by other web pages.
func (a *app) action(do func(argument string)) http.HandlerFunc {
	return func(answer http.ResponseWriter, request *http.Request) {
		if request.Method != http.MethodPost || !a.isAllowed(request, request.Header.Get("X-Token")) {
			http.NotFound(answer, request)
			return
		}
		do(request.URL.Query().Get("argument"))
		answer.WriteHeader(http.StatusNoContent)
	}
}

// waitUntilClosed returns a moment after the last window is gone and no job is running.
func (a *app) waitUntilClosed() {
	for {
		time.Sleep(time.Second)
		a.mutex.Lock()
		isOver := len(a.watchers) == 0 && a.busy == 0 && time.Since(a.lastSeen) > 5*time.Second
		a.mutex.Unlock()
		if isOver {
			return
		}
	}
}

func main() {
	releaseURL := flag.String("release", radio.LatestRelease, "where to ask for the latest release, for tests")
	place := flag.String("look-in", "", "look for SD cards in this folder instead of the drives, for tests")
	simulated := flag.String("simulate", "", "a made-up receiver: drl, reborn, locked, unknown or \"no chip\", for tests")
	noWindow := flag.Bool("no-window", false, "print the address instead of opening the window, for tests")
	flag.Parse()

	listener, err := net.Listen("tcp", usualURL)
	if err != nil {
		if client := (&http.Client{Timeout: 5 * time.Second}); isOurs(client) {
			if !showOther(client) {
				showMessage(title + " is open already. Look for its window.")
			}
			return
		}
		if listener, err = net.Listen("tcp", "127.0.0.1:0"); err != nil {
			showMessage(title + " could not start: " + err.Error())
			os.Exit(1)
		}
	}
	secret := make([]byte, 16)
	if _, err := rand.Read(secret); err != nil {
		panic(err)
	}
	a := &app{token: hex.EncodeToString(secret), watchers: map[chan struct{}]bool{}, lastSeen: time.Now().Add(time.Minute)}
	a.state.Radio.Step, a.state.Receiver.Step = "waiting", "waiting"

	radios := newRadioJob(a, *place)
	find, folder := rxflash.Find, backupFolder()
	if *simulated != "" {
		probe := rxflash.Simulated(rxflash.KindStLink, *simulated, true)
		find = func() ([]rxflash.ProbeInfo, error) { return []rxflash.ProbeInfo{probe}, nil }
		folder = filepath.Join(os.TempDir(), "DRL Receiver Backups")
	}
	receivers := newReceiverJob(a, find, folder)
	routes := http.NewServeMux()
	routes.HandleFunc("/", a.servePage)
	routes.HandleFunc("/state", a.serveState)
	routes.HandleFunc("/name", func(answer http.ResponseWriter, _ *http.Request) { fmt.Fprint(answer, title) })
	routes.HandleFunc("/radio/install", a.action(radios.choose))
	routes.HandleFunc("/open", a.action(func(half string) {
		radios.isOpen.Store(half == "radio")
		receivers.open(half)
	}))
	routes.Handle("/fonts/", http.FileServer(http.FS(fonts)))
	routes.HandleFunc("/wiring.jpg", a.serveWiring)
	for _, name := range []string{"choose", "flash", "restore", "erase", "again"} {
		routes.HandleFunc("/receiver/"+name, a.action(receivers.send(name)))
	}
	routes.HandleFunc("/releases", a.action(func(string) { openInUsualBrowser(releases) }))
	address := fmt.Sprintf("http://%s/?token=%s", listener.Addr(), a.token)
	show := func() error { return openWindow(address) }
	if *noWindow {
		show = func() error { fmt.Println(address); return nil }
	}
	routes.HandleFunc("/show", a.serveShow(show))
	go http.Serve(listener, routes)
	go func() {
		a.findRelease(*releaseURL)
		go receivers.watch()
		radios.watch()
	}()

	if err := show(); err != nil {
		showMessage(title + " needs a web browser for its window, and could not open one: " + err.Error())
		os.Exit(1)
	}
	a.waitUntilClosed()
}

const showHeader = "X-Show-Window"

// serveShow is for a second start: when the window was closed during a job, this program still works without one, and
// opens it again. Web pages can't send the header.
func (a *app) serveShow(show func() error) http.HandlerFunc {
	return func(answer http.ResponseWriter, request *http.Request) {
		host, _, _ := net.SplitHostPort(request.Host)
		if request.Method != http.MethodPost || host != "127.0.0.1" || request.Header.Get(showHeader) == "" {
			http.NotFound(answer, request)
			return
		}
		a.mutex.Lock()
		hasWindow := len(a.watchers) > 0
		if !hasWindow {
			a.lastSeen = time.Now().Add(time.Minute) // to open
		}
		a.mutex.Unlock()
		if hasWindow || show() != nil {
			answer.WriteHeader(http.StatusConflict)
			return
		}
		answer.WriteHeader(http.StatusNoContent)
	}
}

// showOther asks the program that is running already for its window. False when it is open.
func showOther(client *http.Client) bool {
	request, err := http.NewRequest(http.MethodPost, "http://"+usualURL+"/show", nil)
	if err != nil {
		return false
	}
	request.Header.Set(showHeader, "yes")
	response, err := client.Do(request)
	if err != nil {
		return false
	}
	response.Body.Close()
	return response.StatusCode == http.StatusNoContent
}

func isOurs(client *http.Client) bool {
	response, err := client.Get("http://" + usualURL + "/name")
	if err != nil {
		return false
	}
	defer response.Body.Close()
	name := make([]byte, len(title))
	response.Body.Read(name)
	return string(name) == title
}
