package main

import (
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net/http"
	"net/url"
	"strconv"
	"strings"
	"sync"
	"time"
)

// Match is a song LRCLIB has lyrics for, as the app is given it.
type Match struct {
	ID           int64   `json:"id"`
	Title        string  `json:"title"`
	Artist       string  `json:"artist"`
	Album        string  `json:"album"`
	Duration     float64 `json:"duration"`
	Instrumental bool    `json:"instrumental"`
	Plain        string  `json:"plain"`
	Synced       string  `json:"synced"`
}

// record is LRCLIB's answer for a song.
type record struct {
	ID           int64   `json:"id"`
	TrackName    string  `json:"trackName"`
	ArtistName   string  `json:"artistName"`
	AlbumName    string  `json:"albumName"`
	Duration     float64 `json:"duration"`
	Instrumental bool    `json:"instrumental"`
	PlainLyrics  *string `json:"plainLyrics"`
	SyncedLyrics *string `json:"syncedLyrics"`
}

// Server answers the app's searches from LRCLIB, keeping answers a while
// and each caller to PerMin searches a minute.
type Server struct {
	Client   *http.Client
	Base     string // LRCLIB, without a trailing slash
	AppID    string
	APIKey   string
	Agent    string
	PerMin   int
	CacheFor time.Duration
	Now      func() time.Time // the clock; time.Now if nil

	mu      sync.Mutex
	cache   map[string]cached
	callers map[string][]time.Time
	until   time.Time // LRCLIB asked us to wait until then
}

type cached struct {
	matches []Match
	at      time.Time
}

const maxMatches = 10

// errBusy is LRCLIB asking us to slow down.
var errBusy = errors.New("lrclib is busy")

func (s *Server) now() time.Time {
	if s.Now != nil {
		return s.Now()
	}
	return time.Now()
}

// Handler serves /api/lyrics/search.
func (s *Server) Handler() http.Handler {
	mux := http.NewServeMux()
	mux.HandleFunc("GET /api/lyrics/search", s.search)
	return mux
}

func (s *Server) search(w http.ResponseWriter, r *http.Request) {
	artist := strings.TrimSpace(r.URL.Query().Get("artist"))
	title := strings.TrimSpace(r.URL.Query().Get("title"))
	if title == "" || len(title) > 200 || len(artist) > 200 {
		http.Error(w, "a title (and an artist) to search for", http.StatusBadRequest)
		return
	}
	if !s.allow(caller(r)) {
		w.Header().Set("Retry-After", "60")
		http.Error(w, "too many searches; try again in a minute", http.StatusTooManyRequests)
		return
	}
	matches, err := s.Find(artist, title)
	if errors.Is(err, errBusy) {
		w.Header().Set("Retry-After", "60")
		http.Error(w, "the lyrics site is busy; try again in a minute", http.StatusServiceUnavailable)
		return
	}
	if err != nil {
		http.Error(w, "couldn't reach the lyrics site", http.StatusBadGateway)
		return
	}
	w.Header().Set("Content-Type", "application/json")
	w.Header().Set("Cache-Control", "no-store")
	json.NewEncoder(w).Encode(matches)
}

// caller is who's asking: the address nginx passes on, else the
// connection's.
func caller(r *http.Request) string {
	if ip := r.Header.Get("X-Real-IP"); ip != "" {
		return ip
	}
	host := r.RemoteAddr
	if i := strings.LastIndex(host, ":"); i >= 0 {
		host = host[:i]
	}
	return host
}

// allow says whether a caller may search now, counting it if so.
func (s *Server) allow(who string) bool {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.callers == nil {
		s.callers = map[string][]time.Time{}
	}
	now := s.now()
	var recent []time.Time
	for _, t := range s.callers[who] {
		if now.Sub(t) < time.Minute {
			recent = append(recent, t)
		}
	}
	if len(recent) >= s.PerMin {
		s.callers[who] = recent
		return false
	}
	s.callers[who] = append(recent, now)
	// Forget callers gone quiet, now and then.
	if len(s.callers) > 1000 {
		for k, ts := range s.callers {
			if len(ts) == 0 || now.Sub(ts[len(ts)-1]) >= time.Minute {
				delete(s.callers, k)
			}
		}
	}
	return true
}

// Find is the songs matching an artist and title, best first: LRCLIB's
// search by title and artist, or by both as words if that finds none.
func (s *Server) Find(artist, title string) ([]Match, error) {
	key := strings.ToLower(artist) + "\x00" + strings.ToLower(title)
	s.mu.Lock()
	if c, ok := s.cache[key]; ok && s.now().Sub(c.at) < s.CacheFor {
		s.mu.Unlock()
		return c.matches, nil
	}
	if s.now().Before(s.until) {
		s.mu.Unlock()
		return nil, errBusy
	}
	s.mu.Unlock()

	q := url.Values{"track_name": {title}}
	if artist != "" {
		q.Set("artist_name", artist)
	}
	recs, err := s.get("/api/search", q)
	if err == nil && len(recs) == 0 && artist != "" {
		recs, err = s.get("/api/search", url.Values{"q": {artist + " " + title}})
	}
	if err != nil {
		return nil, err
	}
	matches := []Match{}
	for _, r := range recs {
		m := Match{ID: r.ID, Title: r.TrackName, Artist: r.ArtistName, Album: r.AlbumName, Duration: r.Duration, Instrumental: r.Instrumental}
		if r.PlainLyrics != nil {
			m.Plain = *r.PlainLyrics
		}
		if r.SyncedLyrics != nil {
			m.Synced = *r.SyncedLyrics
		}
		if m.Plain == "" && m.Synced == "" && !m.Instrumental {
			continue
		}
		matches = append(matches, m)
		if len(matches) == maxMatches {
			break
		}
	}
	s.mu.Lock()
	if s.cache == nil {
		s.cache = map[string]cached{}
	}
	if len(s.cache) > 5000 {
		for k, c := range s.cache {
			if s.now().Sub(c.at) >= s.CacheFor {
				delete(s.cache, k)
			}
		}
	}
	s.cache[key] = cached{matches, s.now()}
	s.mu.Unlock()
	return matches, nil
}

func (s *Server) get(path string, q url.Values) ([]record, error) {
	req, err := http.NewRequest(http.MethodGet, s.Base+path+"?"+q.Encode(), nil)
	if err != nil {
		return nil, err
	}
	req.Header.Set("User-Agent", s.Agent)
	if s.AppID != "" {
		req.Header.Set("Lrclib-App-Id", s.AppID)
	}
	if s.APIKey != "" {
		req.Header.Set("Lrclib-Api-Key", s.APIKey)
	}
	resp, err := s.Client.Do(req)
	if err != nil {
		return nil, err
	}
	defer resp.Body.Close()
	if resp.StatusCode == http.StatusTooManyRequests {
		wait := 60
		if n, err := strconv.Atoi(resp.Header.Get("Retry-After")); err == nil && n > 0 {
			wait = n
		}
		s.mu.Lock()
		s.until = s.now().Add(time.Duration(wait) * time.Second)
		s.mu.Unlock()
		return nil, errBusy
	}
	if resp.StatusCode != http.StatusOK {
		return nil, fmt.Errorf("lrclib: %s", resp.Status)
	}
	var recs []record
	if err := json.NewDecoder(io.LimitReader(resp.Body, 8<<20)).Decode(&recs); err != nil {
		return nil, fmt.Errorf("lrclib: %w", err)
	}
	return recs, nil
}
