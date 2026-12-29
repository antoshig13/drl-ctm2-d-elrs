package main

import (
	"errors"
	"path/filepath"
	"sync/atomic"
	"time"

	"drlapp/disk"
	"drlapp/radio"
)

// RadioState is the radio's half of the window.
type RadioState struct {
	Step    string        `json:"step"` // waiting, found, choose, installing, done or failed
	Name    string        `json:"name"`
	Place   string        `json:"place"` // the drive
	EdgeTX  string        `json:"edgetx"`
	Before  string        `json:"before"` // the version that was on it, "older" when unknown
	File    string        `json:"file"`   // being installed
	Done    int           `json:"done"`
	Total   int           `json:"total"`
	Report  *radio.Report `json:"report"`
	Ejected bool          `json:"ejected"`
	Problem string        `json:"problem"`
	IsGone  bool          `json:"isGone"` // it was unplugged during the installation
	Choices []Choice      `json:"choices"`
}

// Choice is one of several radios.
type Choice struct {
	Name  string `json:"name"`
	Place string `json:"place"`
}

type radioJob struct {
	app     *app
	place   string
	chosen  chan string
	isOpen  atomic.Bool     // the window shows this half. Until then, nothing is installed
	handled map[string]bool // the drives that are finished, until they are gone
	last    time.Time       // of the last installation that changed something
}

func newRadioJob(a *app, place string) *radioJob {
	return &radioJob{app: a, place: place, chosen: make(chan string, 1), handled: map[string]bool{}}
}

// choose installs on this drive, also when that was done or failed before.
func (job *radioJob) choose(place string) {
	select {
	case job.chosen <- place:
	default: // one is waiting already
	}
}

func (job *radioJob) cards() []*radio.Card {
	if job.place == "" {
		return radio.FindCards()
	}
	var cards []*radio.Card
	folders, _ := filepath.Glob(filepath.Join(job.place, "*"))
	for _, folder := range folders {
		if card := radio.OpenCard(folder); card != nil {
			cards = append(cards, card)
		}
	}
	return cards
}

// watch installs as soon as a radio is connected.
func (job *radioJob) watch() {
	for {
		var chosen string
		select {
		case chosen = <-job.chosen:
		case <-time.After(time.Second):
		}
		job.look(chosen)
	}
}

func (job *radioJob) look(chosen string) {
	cards := job.cards()
	present := map[string]bool{}
	var waiting []*radio.Card
	for _, card := range cards {
		present[card.Root] = true
		if card.Root == chosen {
			job.install(card, true)
			return
		}
		if !job.handled[card.Root] {
			waiting = append(waiting, card)
		}
	}
	for place := range job.handled {
		if !present[place] {
			delete(job.handled, place)
		}
	}
	switch {
	case len(waiting) > 0 && !job.isOpen.Load():
		job.app.change(func(state *State) { state.Radio = RadioState{Step: "found", Name: waiting[0].Name()} })
	case len(waiting) == 1 && len(cards) == 1:
		job.install(waiting[0], false)
	case len(waiting) > 0:
		choices := []Choice{}
		for _, card := range waiting {
			choices = append(choices, Choice{card.Name(), card.Root})
		}
		job.app.change(func(state *State) { state.Radio = RadioState{Step: "choose", Choices: choices} })
	case len(cards) == 0:
		job.app.change(func(state *State) {
			// "done" stays, because the radio is meant to be unplugged then. And why it stopped, when it was unplugged too early.
			if state.Radio.Step != "done" && !state.Radio.IsGone {
				state.Radio = RadioState{Step: "waiting"}
			}
		})
	}
}

func (job *radioJob) install(card *radio.Card, isAsked bool) {
	job.handled[card.Root] = true
	found := RadioState{Step: "installing", Name: card.Name(), Place: card.Root, EdgeTX: card.Version}
	found.Before = radio.InstalledVersion(card, job.app.pack)
	finish := func(edit func(state *RadioState)) {
		edit(&found)
		job.app.change(func(state *State) { state.Radio = found })
	}
	fail := func(problem string) {
		finish(func(state *RadioState) { state.Step, state.Problem = "failed", problem })
	}
	if problem := card.Problem(); problem != "" {
		fail(problem + " Nothing was changed.")
		return
	}
	isBack := !isAsked && time.Since(job.last) < time.Minute // some computers open the drive again after the eject
	if !isBack {
		finish(func(*RadioState) {})
	}
	job.app.work(func() {
		pack := job.app.pack
		report, err := radio.Install(card, pack, func(name string, done, total int) {
			if !isBack {
				finish(func(state *RadioState) { state.File, state.Done, state.Total = name, done, total })
			}
		})
		var full *disk.FullError
		switch {
		case errors.As(err, &full):
			fail("There is not enough space on the radio's SD card: " + full.Error() + ". Nothing was changed. " +
				"The scripts don't fit even without the pilots' pictures. Delete something you don't need, such as old files in LOGS or SCREENSHOTS, then try again.")
		case errors.Is(err, radio.ErrNewer):
			fail("The radio already has a newer version than " + pack.Version + ". Nothing was changed. " +
				"Connect this computer to the internet to get the latest one.")
		case err != nil && radio.OpenCard(card.Root) == nil:
			found.IsGone = true
			fail("The radio was unplugged before the update was finished. Connect it again, and the update starts over by itself.")
		case err != nil:
			fail("It stopped before it was finished: " + err.Error() + ". Check that the SD card is not full or locked, then try again.")
		case isBack && report.IsEmpty():
			// the window still shows what was done
		default:
			isEjected := report.IsEmpty() || job.place != "" || radio.Eject(card.Root) == nil
			if !report.IsEmpty() {
				job.last = time.Now()
			}
			finish(func(state *RadioState) {
				state.Step, state.Report, state.Ejected, state.Done = "done", report, isEjected, state.Total
			})
		}
	})
}
