package main

import (
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"sync/atomic"
	"testing"
	"time"
)

// fakeLRCLIB answers searches with one song, or none for "nothing", and
// counts what it's asked; with busy set it answers 429.
func fakeLRCLIB(t *testing.T, busy bool) (*httptest.Server, *int32, *http.Header) {
	var calls int32
	var last http.Header
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		atomic.AddInt32(&calls, 1)
		last = r.Header.Clone()
		if busy {
			w.Header().Set("Retry-After", "30")
			w.WriteHeader(http.StatusTooManyRequests)
			return
		}
		q := r.URL.Query()
		if q.Get("track_name") == "nothing" || q.Get("q") == "nobody nothing" {
			w.Write([]byte("[]"))
			return
		}
		plain := "In a lifetime of decay\nSudden cry for yesterday"
		w.Write([]byte(`[{"id":7,"trackName":"E.P.M.","artistName":"DragonForce","albumName":"Ultra Beatdown","duration":440,"instrumental":false,"plainLyrics":` +
			jsonString(plain) + `,"syncedLyrics":"[00:47.70] In a lifetime of decay"},` +
			`{"id":8,"trackName":"E.P.M.","artistName":"DragonForce","instrumental":false,"plainLyrics":null,"syncedLyrics":null}]`))
	}))
	t.Cleanup(srv.Close)
	return srv, &calls, &last
}

func jsonString(s string) string {
	b, _ := json.Marshal(s)
	return string(b)
}

func newServer(base string) *Server {
	return &Server{Client: http.DefaultClient, Base: base, AppID: "app", APIKey: "key", Agent: "test", PerMin: 3, CacheFor: time.Hour}
}

func TestSearchFindsAndCaches(t *testing.T) {
	fake, calls, hdr := fakeLRCLIB(t, false)
	s := newServer(fake.URL)
	h := s.Handler()
	for i := 0; i < 2; i++ {
		rec := httptest.NewRecorder()
		h.ServeHTTP(rec, httptest.NewRequest("GET", "/api/lyrics/search?artist=DragonForce&title=E.P.M.", nil))
		if rec.Code != 200 {
			t.Fatalf("status %d: %s", rec.Code, rec.Body)
		}
		var got []Match
		if err := json.Unmarshal(rec.Body.Bytes(), &got); err != nil {
			t.Fatal(err)
		}
		// The one with no lyrics is left out.
		if len(got) != 1 || got[0].ID != 7 || got[0].Plain == "" || got[0].Synced == "" || got[0].Album != "Ultra Beatdown" {
			t.Fatalf("got %+v", got)
		}
	}
	if *calls != 1 {
		t.Errorf("LRCLIB asked %d times; want once, then from the cache", *calls)
	}
	if (*hdr).Get("Lrclib-Api-Key") != "key" || (*hdr).Get("Lrclib-App-Id") != "app" || (*hdr).Get("User-Agent") != "test" {
		t.Errorf("headers sent: %v", *hdr)
	}
}

func TestSearchFallsBackToWords(t *testing.T) {
	fake, calls, _ := fakeLRCLIB(t, false)
	got, err := newServer(fake.URL).Find("nobody", "nothing")
	if err != nil || len(got) != 0 || *calls != 2 {
		t.Fatalf("got %v, %v after %d calls; want none after 2", got, err, *calls)
	}
}

func TestSearchLimitsCallers(t *testing.T) {
	fake, _, _ := fakeLRCLIB(t, false)
	s := newServer(fake.URL)
	now := time.Unix(1000, 0)
	s.Now = func() time.Time { return now }
	h := s.Handler()
	ask := func(ip string) int {
		req := httptest.NewRequest("GET", "/api/lyrics/search?title=x", nil)
		req.Header.Set("X-Real-IP", ip)
		rec := httptest.NewRecorder()
		h.ServeHTTP(rec, req)
		return rec.Code
	}
	for i := 0; i < 3; i++ {
		if c := ask("1.2.3.4"); c != 200 {
			t.Fatalf("search %d: %d", i, c)
		}
	}
	if c := ask("1.2.3.4"); c != http.StatusTooManyRequests {
		t.Errorf("fourth search in a minute: %d; want 429", c)
	}
	if c := ask("5.6.7.8"); c != 200 {
		t.Errorf("another caller: %d", c)
	}
	now = now.Add(61 * time.Second)
	if c := ask("1.2.3.4"); c != 200 {
		t.Errorf("a minute later: %d", c)
	}
}

func TestSearchWhenBusy(t *testing.T) {
	fake, calls, _ := fakeLRCLIB(t, true)
	s := newServer(fake.URL)
	h := s.Handler()
	for i := 0; i < 2; i++ {
		rec := httptest.NewRecorder()
		h.ServeHTTP(rec, httptest.NewRequest("GET", "/api/lyrics/search?artist=a&title=b"+string(rune('0'+i)), nil))
		if rec.Code != http.StatusServiceUnavailable {
			t.Fatalf("status %d; want 503", rec.Code)
		}
	}
	if *calls != 1 {
		t.Errorf("LRCLIB asked %d times while it said to wait; want once", *calls)
	}
}

func TestSearchNeedsATitle(t *testing.T) {
	rec := httptest.NewRecorder()
	newServer("http://unused").Handler().ServeHTTP(rec, httptest.NewRequest("GET", "/api/lyrics/search?artist=a", nil))
	if rec.Code != http.StatusBadRequest {
		t.Errorf("status %d; want 400", rec.Code)
	}
}
