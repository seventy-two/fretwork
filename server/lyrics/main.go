// Command lyrics finds a song's lyrics for Shredline: it asks LRCLIB
// (lrclib.net) with the app's registration, which stays on the server, and
// answers the app with what it found.
//
//	GET /api/lyrics/search?artist=A&title=T
//
// answers a JSON array of up to ten matches, best first, each with its
// plain lyrics and, if LRCLIB has them, its lines timed to the record.
//
// Settings come from the environment: LRCLIB_APP_ID and LRCLIB_API_KEY
// (both optional: without them it asks anonymously, at lower limits),
// LYRICS_ADDR (default 127.0.0.1:6240).
package main

import (
	"log"
	"net/http"
	"os"
	"time"
)

func main() {
	addr := os.Getenv("LYRICS_ADDR")
	if addr == "" {
		addr = "127.0.0.1:6240"
	}
	s := &Server{
		Client:   &http.Client{Timeout: 15 * time.Second},
		Base:     "https://lrclib.net",
		AppID:    os.Getenv("LRCLIB_APP_ID"),
		APIKey:   os.Getenv("LRCLIB_API_KEY"),
		Agent:    "Shredline lyrics (https://github.com/seventy-two/shredline)",
		PerMin:   20,
		CacheFor: 24 * time.Hour,
	}
	log.Printf("lyrics on %s (registered: %v)", addr, s.APIKey != "")
	srv := &http.Server{Addr: addr, Handler: s.Handler(), ReadHeaderTimeout: 10 * time.Second}
	log.Fatal(srv.ListenAndServe())
}
