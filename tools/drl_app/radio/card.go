package radio

import (
	"os"
	"path/filepath"
	"strings"
)

// Card is the SD card, or the built-in storage, of a radio with EdgeTX.
type Card struct {
	Root    string
	board   string // such as tx16s, empty when unknown
	Version string // of EdgeTX, empty when unknown
}

// The radios without a color screen, from the build files of EdgeTX. DRL Race Deck can't draw on them.
var blackAndWhite = map[string]bool{}

func init() {
	for _, board := range strings.Fields(`x9e x9d x9d+ x9d+2019 t12 tpro tprov2 tpros bumblebee t14 t12max t20 t20v2
		tlite tlitef4 lr3pro tx12 tx12mk2 mt12 boxer gx12 zorro pocket t8 commando8 x7access v12 v14 x7 x9lite
		x9lites xlite xlites`) {
		blackAndWhite[board] = true
	}
}

// OpenCard returns nil when there is no radio at this place.
func OpenCard(root string) *Card {
	settings, err := os.ReadFile(filepath.Join(root, "RADIO", "radio.yml"))
	if err != nil {
		return nil
	}
	if info, err := os.Stat(filepath.Join(root, "MODELS")); err != nil || !info.IsDir() {
		return nil
	}
	card := &Card{Root: root}
	for _, line := range strings.Split(string(settings), "\n") {
		key, value, _ := strings.Cut(line, ":") // the settings of the radio itself are not indented
		value = strings.Trim(strings.TrimSpace(value), `"'`)
		switch key {
		case "board":
			card.board = strings.ToLower(value)
		case "semver":
			card.Version = value
		}
	}
	return card
}

// FindCards looks at everything that is connected to this computer.
func FindCards() (cards []*Card) {
	for _, root := range drives() {
		if card := OpenCard(root); card != nil {
			cards = append(cards, card)
		}
	}
	return cards
}

func (card *Card) Name() string {
	if card.board == "" {
		return "EdgeTX radio"
	}
	return strings.ToUpper(card.board)
}

// Problem says why DRL Race Deck can't run on this radio, or nothing.
func (card *Card) Problem() string {
	if blackAndWhite[card.board] {
		return "This radio has no color screen, and DRL Race Deck needs one."
	}
	if card.Version != "" && compareVersions(card.Version, "2.6.0") < 0 {
		return "This radio has EdgeTX " + card.Version + ". DRL Race Deck needs 2.6 or newer."
	}
	return ""
}
