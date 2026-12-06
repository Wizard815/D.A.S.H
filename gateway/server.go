package main

import (
	"bufio"
	"bytes"
	"context"
	"crypto/subtle"
	"encoding/json"
	"errors"
	"io"
	"log"
	"net/http"
	"regexp"
	"strconv"
	"strings"
	"time"
	"unicode/utf8"
)

const (
	maxBody     = 4 << 10 // phone request bodies
	maxUpstream = 1 << 20 // JSON from home services
	maxJPEG     = 2 << 20 // one cam snapshot
	maxQuestion = 400     // characters
	maxReply    = 700     // characters; the app cuts here anyway
	upTimeout   = 15 * time.Second
	omiTimeout  = 60 * time.Second
)

var camID = regexp.MustCompile(`^[a-z0-9_-]{1,32}$`)

// Server is the gateway: the phone's token in, the gateway's own tokens out.
type Server struct {
	cfg    Config
	frames *Frames
	http   *http.Client
}

func newServer(cfg Config, frames *Frames) *Server {
	return &Server{
		cfg:    cfg,
		frames: frames,
		http: &http.Client{
			// Never follow a redirect: a token must not go anywhere else.
			CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse },
		},
	}
}

func (s *Server) Handler() http.Handler {
	mux := http.NewServeMux()
	mux.HandleFunc("GET /healthz", func(w http.ResponseWriter, _ *http.Request) { w.Write([]byte("ok\n")) })
	api := http.NewServeMux()
	api.HandleFunc("GET /api/v1/reports", s.reports)
	api.HandleFunc("GET /api/v1/atlas/fob", s.fobStatus)
	api.HandleFunc("POST /api/v1/atlas/fob", s.fobCommand)
	api.HandleFunc("POST /api/v1/atlas/tilt/level", s.tiltLevel)
	api.HandleFunc("POST /api/v1/atlas/lights", s.lights)
	api.HandleFunc("GET /api/v1/atlas/cam/{file}", s.cam)
	api.HandleFunc("GET /api/v1/titan/glance", s.glance)
	api.HandleFunc("POST /api/v1/omi/ask", s.omiAsk)
	api.HandleFunc("POST /api/v1/faith/ask", s.faithAsk)
	api.HandleFunc("/", func(w http.ResponseWriter, _ *http.Request) { fail(w, 404, "No such gateway route") })
	mux.Handle("/api/", s.auth(api))
	return mux
}

func (s *Server) auth(next http.Handler) http.Handler {
	want := []byte("Bearer " + s.cfg.Token)
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		got := []byte(r.Header.Get("Authorization"))
		if subtle.ConstantTimeCompare(got, want) != 1 {
			time.Sleep(200 * time.Millisecond) // slow down guessing
			fail(w, 401, "Wrong gateway token")
			return
		}
		w.Header().Set("Cache-Control", "no-store")
		next.ServeHTTP(w, r)
	})
}

// ---- reports ----

func (s *Server) reports(w http.ResponseWriter, r *http.Request) {
	since := int64(-1)
	if v := r.URL.Query().Get("since"); v != "" {
		n, err := strconv.ParseInt(v, 10, 64)
		if err != nil || n < 0 {
			fail(w, 400, "since must be unix seconds")
			return
		}
		since = n
	}
	writeJSON(w, 200, map[string]any{"now": time.Now().Unix(), "frames": s.frames.Since(since)})
}

// ---- truckd ----

func (s *Server) fobStatus(w http.ResponseWriter, r *http.Request) {
	s.truckd(w, r, "GET", "/api/fob", nil, maxUpstream)
}

var fobCmds = map[string]bool{"lock": true, "unlock_driver": true, "unlock_all": true, "start": true}

func (s *Server) fobCommand(w http.ResponseWriter, r *http.Request) {
	var b struct {
		C     string `json:"c"`
		Nonce string `json:"nonce"`
		Exp   int64  `json:"exp"`
	}
	if !readJSON(w, r, &b) {
		return
	}
	if !fobCmds[b.C] {
		fail(w, 400, "c must be lock, unlock_driver, unlock_all or start")
		return
	}
	if n := len(b.Nonce); n < 16 || n > 40 {
		fail(w, 400, "nonce must be 16 to 40 characters")
		return
	}
	if b.Exp <= 0 {
		fail(w, 400, "exp must be unix seconds")
		return
	}
	// truckd checks the nonce, exp (30 s at most) and its own safety rules.
	body, _ := json.Marshal(b)
	s.truckd(w, r, "POST", "/api/cmd/fob", body, maxUpstream)
}

func (s *Server) tiltLevel(w http.ResponseWriter, r *http.Request) {
	s.truckd(w, r, "POST", "/api/tilt/level", []byte("{}"), maxUpstream)
}

func (s *Server) lights(w http.ResponseWriter, r *http.Request) {
	var b struct {
		Ch  *int `json:"ch"`
		On  *int `json:"on"`
		Lvl *int `json:"lvl,omitempty"`
	}
	if !readJSON(w, r, &b) {
		return
	}
	if b.Ch == nil || *b.Ch < 0 || *b.Ch > 7 || b.On == nil || (*b.On != 0 && *b.On != 1) || (b.Lvl != nil && (*b.Lvl < 0 || *b.Lvl > 100)) {
		fail(w, 400, `Send {"ch":0-7,"on":0|1,"lvl":0-100}`)
		return
	}
	body, _ := json.Marshal(b)
	s.truckd(w, r, "POST", "/api/lights", body, maxUpstream)
}

func (s *Server) cam(w http.ResponseWriter, r *http.Request) {
	id, ok := strings.CutSuffix(r.PathValue("file"), ".jpg")
	if !ok || !camID.MatchString(id) {
		fail(w, 400, "Odd camera name")
		return
	}
	width := 320
	if v := r.URL.Query().Get("w"); v != "" {
		n, err := strconv.Atoi(v)
		if err != nil || n < 16 || n > 1280 {
			fail(w, 400, "w must be 16 to 1280")
			return
		}
		width = n
	}
	s.truckd(w, r, "GET", "/api/cam/"+id+".jpg?w="+strconv.Itoa(width), nil, maxJPEG)
}

func (s *Server) truckd(w http.ResponseWriter, r *http.Request, method, path string, body []byte, limit int64) {
	if s.cfg.TruckdURL == "" {
		fail(w, 503, "The gateway has no truckd set up")
		return
	}
	s.pass(w, r, "truckd", method, s.cfg.TruckdURL+path, s.cfg.TruckdToken, body, limit)
}

// ---- T.I.T.A.N ----

func (s *Server) glance(w http.ResponseWriter, r *http.Request) {
	if s.cfg.TitanURL == "" {
		fail(w, 503, "The gateway has no T.I.T.A.N set up")
		return
	}
	s.pass(w, r, "T.I.T.A.N", "GET", s.cfg.TitanURL+"/api/glance", s.cfg.TitanToken, nil, maxUpstream)
}

// pass forwards one call with the gateway's own token and hands back the
// status, content type and body as they are. A 401/403 from the service means
// the gateway's token there is wrong, not the phone's, so it becomes 502.
func (s *Server) pass(w http.ResponseWriter, r *http.Request, who, method, url, token string, body []byte, limit int64) {
	ctx, cancel := context.WithTimeout(r.Context(), upTimeout)
	defer cancel()
	resp, err := s.do(ctx, method, url, token, body)
	if err != nil {
		upstreamFail(w, who, err)
		return
	}
	defer resp.Body.Close()
	data, err := io.ReadAll(io.LimitReader(resp.Body, limit+1))
	if err != nil {
		upstreamFail(w, who, err)
		return
	}
	if int64(len(data)) > limit {
		fail(w, 502, who+" sent too much")
		return
	}
	switch {
	case resp.StatusCode == 401 || resp.StatusCode == 403:
		fail(w, 502, who+" refused the gateway's token. Pair the gateway again")
		return
	case resp.StatusCode >= 300 && resp.StatusCode < 400:
		fail(w, 502, who+" tried to redirect the gateway")
		return
	}
	if ct := resp.Header.Get("Content-Type"); ct != "" {
		w.Header().Set("Content-Type", ct)
	}
	w.WriteHeader(resp.StatusCode)
	w.Write(data)
}

func (s *Server) do(ctx context.Context, method, url, token string, body []byte) (*http.Response, error) {
	var rd io.Reader
	if body != nil {
		rd = bytes.NewReader(body)
	}
	req, err := http.NewRequestWithContext(ctx, method, url, rd)
	if err != nil {
		return nil, err
	}
	req.Header.Set("Authorization", "Bearer "+token)
	if body != nil {
		req.Header.Set("Content-Type", "application/json")
	}
	return s.http.Do(req)
}

func upstreamFail(w http.ResponseWriter, who string, err error) {
	if errors.Is(err, context.DeadlineExceeded) {
		fail(w, 504, who+" took too long")
		return
	}
	log.Printf("%s: %v", who, err)
	fail(w, 502, who+" didn't answer the gateway")
}

// ---- Home tools ----

func readQuestion(w http.ResponseWriter, r *http.Request, field string) (string, bool) {
	var b map[string]any
	if !readJSON(w, r, &b) {
		return "", false
	}
	q, _ := b[field].(string)
	q = strings.TrimSpace(q)
	if q == "" {
		fail(w, 400, `Send {"`+field+`":"..."}`)
		return "", false
	}
	if utf8.RuneCountInString(q) > maxQuestion {
		fail(w, 400, "Questions are at most 400 characters")
		return "", false
	}
	return q, true
}

// omiAsk: Omi's POST /v1/dev/user/ask with the read-only omi_dev_ key. It
// searches Wizard's own conversations and never writes.
func (s *Server) omiAsk(w http.ResponseWriter, r *http.Request) {
	if s.cfg.OmiURL == "" {
		fail(w, 503, "The gateway has no Omi set up")
		return
	}
	q, ok := readQuestion(w, r, "question")
	if !ok {
		return
	}
	body, _ := json.Marshal(map[string]any{"question": q, "timezone": s.cfg.OmiTZ})
	ctx, cancel := context.WithTimeout(r.Context(), omiTimeout)
	defer cancel()
	resp, err := s.do(ctx, "POST", s.cfg.OmiURL+"/v1/dev/user/ask", s.cfg.OmiKey, body)
	if err != nil {
		upstreamFail(w, "Omi", err)
		return
	}
	defer resp.Body.Close()
	var out struct {
		Answer string `json:"answer"`
		Detail any    `json:"detail"`
	}
	dec := json.NewDecoder(io.LimitReader(resp.Body, maxUpstream))
	decErr := dec.Decode(&out)
	switch {
	case resp.StatusCode == 401 || resp.StatusCode == 403:
		fail(w, 502, "Omi refused the gateway's key. Make a new read-only omi_dev_ key")
	case resp.StatusCode == 429:
		fail(w, 429, "Omi says too many questions. Try again in a minute")
	case resp.StatusCode != 200:
		fail(w, 502, "Omi couldn't answer (HTTP "+strconv.Itoa(resp.StatusCode)+")")
	case decErr != nil || out.Answer == "":
		fail(w, 502, "Omi sent an odd answer")
	default:
		writeJSON(w, 200, map[string]string{"answer": cut(out.Answer)})
	}
}

// faithAsk: FAITH's POST /api/chat with Wizard's own client token, read to
// the done text. A confirm or approval event means FAITH wants a Yes: its
// summary goes in needs_yes. The gateway never confirms.
func (s *Server) faithAsk(w http.ResponseWriter, r *http.Request) {
	if s.cfg.FaithURL == "" {
		fail(w, 503, "The gateway has no FAITH set up")
		return
	}
	q, ok := readQuestion(w, r, "text")
	if !ok {
		return
	}
	body, _ := json.Marshal(map[string]any{"text": q, "spoken": true})
	ctx, cancel := context.WithTimeout(r.Context(), s.cfg.FaithTimeout)
	defer cancel()
	resp, err := s.do(ctx, "POST", s.cfg.FaithURL+"/api/chat", s.cfg.FaithToken, body)
	if err != nil {
		faithFail(w, err)
		return
	}
	defer resp.Body.Close()
	if resp.StatusCode == 401 || resp.StatusCode == 403 {
		fail(w, 502, "FAITH refused the gateway's token. Make a new client token for \"DASH gateway\"")
		return
	}
	if resp.StatusCode != 200 {
		fail(w, 502, "FAITH couldn't answer (HTTP "+strconv.Itoa(resp.StatusCode)+")")
		return
	}
	text, needsYes, err := readFaithStream(resp.Body)
	if err != nil {
		var said faithSaid
		if errors.As(err, &said) {
			fail(w, 502, cut(string(said)))
			return
		}
		faithFail(w, err)
		return
	}
	out := map[string]string{"text": cut(text)}
	if needsYes != "" {
		out["needs_yes"] = cut(needsYes)
		if out["text"] == "" {
			out["text"] = "FAITH needs your yes in the FAITH app."
		}
	}
	writeJSON(w, 200, out)
}

type faithSaid string

func (e faithSaid) Error() string { return string(e) }

func faithFail(w http.ResponseWriter, err error) {
	if errors.Is(err, context.DeadlineExceeded) {
		fail(w, 504, "FAITH took too long")
		return
	}
	log.Printf("FAITH: %v", err)
	fail(w, 502, "FAITH didn't answer the gateway")
}

// readFaithStream reads `data: {json}` lines to the done text. A confirm or
// approval summary is kept for needs_yes and reading goes on, so the answer
// also carries FAITH's own words ("tap Yes in the FAITH app"). If the stream
// ends or times out after a confirm, what was said so far is enough.
func readFaithStream(r io.Reader) (text, needsYes string, err error) {
	sc := bufio.NewScanner(io.LimitReader(r, maxUpstream))
	sc.Buffer(make([]byte, 64<<10), 256<<10)
	var sb strings.Builder
	var yes []string
	soFar := func() (string, string, error) {
		return strings.TrimSpace(sb.String()), strings.Join(yes, "; "), nil
	}
	for sc.Scan() {
		line, ok := strings.CutPrefix(sc.Text(), "data:")
		if !ok {
			continue
		}
		var ev struct {
			Type    string `json:"type"`
			Delta   string `json:"delta"`
			Text    string `json:"text"`
			Summary string `json:"summary"`
			Message string `json:"message"`
		}
		if json.Unmarshal([]byte(strings.TrimSpace(line)), &ev) != nil {
			continue
		}
		switch ev.Type {
		case "text":
			if sb.Len() < 8<<10 {
				sb.WriteString(ev.Delta)
			}
		case "done":
			return strings.TrimSpace(ev.Text), strings.Join(yes, "; "), nil
		case "confirm", "approval":
			s := strings.TrimSpace(ev.Summary)
			if s == "" {
				s = "a change"
			}
			yes = append(yes, s)
		case "error":
			if ev.Message == "" {
				ev.Message = "FAITH had a problem"
			}
			return "", "", faithSaid(ev.Message)
		}
	}
	if err := sc.Err(); err != nil {
		if len(yes) > 0 {
			return soFar()
		}
		return "", "", err
	}
	if sb.Len() > 0 || len(yes) > 0 {
		return soFar()
	}
	return "", "", errors.New("stream ended without an answer")
}

// ---- helpers ----

func cut(s string) string {
	if utf8.RuneCountInString(s) <= maxReply {
		return s
	}
	return string([]rune(s)[:maxReply-1]) + "…"
}

func readJSON(w http.ResponseWriter, r *http.Request, v any) bool {
	data, err := io.ReadAll(io.LimitReader(r.Body, maxBody+1))
	if err != nil || len(data) > maxBody {
		fail(w, 400, "Request too big")
		return false
	}
	if json.Unmarshal(data, v) != nil {
		fail(w, 400, "Send JSON")
		return false
	}
	return true
}

func writeJSON(w http.ResponseWriter, code int, v any) {
	w.Header().Set("Content-Type", "application/json")
	w.WriteHeader(code)
	json.NewEncoder(w).Encode(v)
}

func fail(w http.ResponseWriter, code int, msg string) {
	writeJSON(w, code, map[string]string{"error": msg})
}
