package main

import (
	"bufio"
	"context"
	"encoding/json"
	"io"
	"net"
	"net/http"
	"net/http/httptest"
	"strings"
	"sync"
	"testing"
	"time"
)

const tok = "phone-token-0123456789abcdef"

type seen struct {
	mu   sync.Mutex
	reqs []*http.Request
	body []string
}

func (s *seen) add(r *http.Request) string {
	b, _ := io.ReadAll(r.Body)
	s.mu.Lock()
	defer s.mu.Unlock()
	s.reqs = append(s.reqs, r)
	s.body = append(s.body, string(b))
	return string(b)
}

func (s *seen) last() (*http.Request, string) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if len(s.reqs) == 0 {
		return nil, ""
	}
	return s.reqs[len(s.reqs)-1], s.body[len(s.body)-1]
}

func setup(t *testing.T, home http.HandlerFunc) (*httptest.Server, *seen, *Frames) {
	t.Helper()
	sn := &seen{}
	up := httptest.NewServer(home)
	t.Cleanup(up.Close)
	cfg, err := loadConfig(envMap{
		"DASH_GW_TOKEN":        tok,
		"DASH_GW_TRUCKD_URL":   up.URL + "/truckd",
		"DASH_GW_TRUCKD_TOKEN": "atl_gateway",
		"DASH_GW_TITAN_URL":    up.URL + "/titan",
		"DASH_GW_TITAN_TOKEN":  "glance-token",
		"DASH_GW_OMI_URL":      up.URL + "/omi",
		"DASH_GW_OMI_KEY":      "omi_dev_readonly",
		"DASH_GW_OMI_TZ":       "America/Detroit",
		"DASH_GW_FAITH_URL":    up.URL + "/faith",
		"DASH_GW_FAITH_TOKEN":  "fapp_wizard",
	}.get)
	if err != nil {
		t.Fatal(err)
	}
	cfg.FaithTimeout = 300 * time.Millisecond
	fr := newFrames()
	gw := httptest.NewServer(newServer(cfg, fr).Handler())
	t.Cleanup(gw.Close)
	return gw, sn, fr
}

type envMap map[string]string

func (m envMap) get(k string) string { return m[k] }

func call(t *testing.T, gw *httptest.Server, method, path, body, token string) (int, string, http.Header) {
	t.Helper()
	var rd io.Reader
	if body != "" {
		rd = strings.NewReader(body)
	}
	req, _ := http.NewRequest(method, gw.URL+path, rd)
	if token != "" {
		req.Header.Set("Authorization", "Bearer "+token)
	}
	resp, err := http.DefaultClient.Do(req)
	if err != nil {
		t.Fatal(err)
	}
	defer resp.Body.Close()
	b, _ := io.ReadAll(resp.Body)
	return resp.StatusCode, string(b), resp.Header
}

func TestGateway_TokenRequired(t *testing.T) {
	gw, _, _ := setup(t, func(w http.ResponseWriter, r *http.Request) { t.Error("home was called") })
	for _, tk := range []string{"", "wrong-token-0123456789abcdef"} {
		code, body, _ := call(t, gw, "GET", "/api/v1/titan/glance", "", tk)
		if code != 401 || !strings.Contains(body, `"error"`) {
			t.Fatalf("token %q: %d %s", tk, code, body)
		}
	}
	if code, _, _ := call(t, gw, "GET", "/healthz", "", ""); code != 200 {
		t.Fatal("healthz", code)
	}
}

func TestGateway_ConfigRefusesWrongKeys(t *testing.T) {
	base := envMap{"DASH_GW_TOKEN": tok}
	if _, err := loadConfig(envMap{"DASH_GW_TOKEN": "short"}.get); err == nil {
		t.Error("short token accepted")
	}
	for k, v := range map[string]string{"DASH_GW_OMI_KEY": "omi_secret", "DASH_GW_FAITH_TOKEN": "fhh_household"} {
		m := envMap{"DASH_GW_TOKEN": tok, k: v, strings.Replace(strings.Replace(k, "_KEY", "_URL", 1), "_TOKEN", "_URL", 1): "http://x"}
		if _, err := loadConfig(m.get); err == nil {
			t.Errorf("%s=%s accepted", k, v)
		}
	}
	if _, err := loadConfig(envMap{"DASH_GW_TOKEN": tok, "DASH_GW_TRUCKD_URL": "http://x"}.get); err == nil {
		t.Error("URL without token accepted")
	}
	if _, err := loadConfig(base.get); err != nil {
		t.Error(err)
	}
}

func TestGateway_TruckdPassThroughWithOwnToken(t *testing.T) {
	var got []string
	var mu sync.Mutex
	gw, _, _ := setup(t, func(w http.ResponseWriter, r *http.Request) {
		b, _ := io.ReadAll(r.Body)
		mu.Lock()
		got = append(got, r.Method+" "+r.URL.RequestURI()+" "+r.Header.Get("Authorization")+" "+string(b))
		mu.Unlock()
		switch r.URL.Path {
		case "/truckd/api/fob":
			w.Write([]byte(`{"last":"lock"}`))
		case "/truckd/api/cmd/fob":
			w.WriteHeader(202)
			w.Write([]byte(`{"ok":true}`))
		case "/truckd/api/lights":
			w.WriteHeader(409)
			w.Write([]byte(`{"error":"Bar stays off above 25 mph"}`))
		case "/truckd/api/tilt/level":
			w.WriteHeader(204)
		case "/truckd/api/cam/rock_fl.jpg":
			w.Header().Set("Content-Type", "image/jpeg")
			w.Write([]byte("\xff\xd8jpeg"))
		case "/titan/api/glance":
			w.Write([]byte(`{"sum":"All 12 up"}`))
		}
	})
	if code, body, _ := call(t, gw, "GET", "/api/v1/atlas/fob", "", tok); code != 200 || body != `{"last":"lock"}` {
		t.Fatal(code, body)
	}
	if code, _, _ := call(t, gw, "POST", "/api/v1/atlas/fob", `{"c":"start","nonce":"abcdefghijklmnop","exp":1764300030}`, tok); code != 202 {
		t.Fatal(code)
	}
	if code, body, _ := call(t, gw, "POST", "/api/v1/atlas/lights", `{"ch":0,"on":1,"lvl":100}`, tok); code != 409 || !strings.Contains(body, "25 mph") {
		t.Fatal(code, body)
	}
	if code, _, _ := call(t, gw, "POST", "/api/v1/atlas/tilt/level", "", tok); code != 204 {
		t.Fatal(code)
	}
	if code, body, h := call(t, gw, "GET", "/api/v1/atlas/cam/rock_fl.jpg?w=640", "", tok); code != 200 || h.Get("Content-Type") != "image/jpeg" || body != "\xff\xd8jpeg" {
		t.Fatal(code, h)
	}
	if code, body, _ := call(t, gw, "GET", "/api/v1/titan/glance", "", tok); code != 200 || !strings.Contains(body, "All 12") {
		t.Fatal(code, body)
	}
	mu.Lock()
	defer mu.Unlock()
	want := []string{
		"GET /truckd/api/fob Bearer atl_gateway ",
		`POST /truckd/api/cmd/fob Bearer atl_gateway {"c":"start","nonce":"abcdefghijklmnop","exp":1764300030}`,
		`POST /truckd/api/lights Bearer atl_gateway {"ch":0,"on":1,"lvl":100}`,
		"POST /truckd/api/tilt/level Bearer atl_gateway {}",
		"GET /truckd/api/cam/rock_fl.jpg?w=640 Bearer atl_gateway ",
		"GET /titan/api/glance Bearer glance-token ",
	}
	if strings.Join(got, "\n") != strings.Join(want, "\n") {
		t.Fatalf("home saw:\n%s", strings.Join(got, "\n"))
	}
}

func TestGateway_RefusesBadInput(t *testing.T) {
	gw, _, _ := setup(t, func(w http.ResponseWriter, r *http.Request) { t.Errorf("home called: %s", r.URL) })
	for _, c := range []struct{ method, path, body string }{
		{"POST", "/api/v1/atlas/fob", `{"c":"rm -rf","nonce":"abcdefghijklmnop","exp":1}`},
		{"POST", "/api/v1/atlas/fob", `{"c":"start","nonce":"short","exp":1}`},
		{"POST", "/api/v1/atlas/lights", `{"ch":9,"on":1}`},
		{"POST", "/api/v1/atlas/lights", `{"on":1}`},
		{"GET", "/api/v1/atlas/cam/..%2Fapi%2Ffob.jpg", ""},
		{"GET", "/api/v1/atlas/cam/Front.jpg", ""},
		{"GET", "/api/v1/atlas/cam/front.png", ""},
		{"GET", "/api/v1/atlas/cam/front.jpg?w=99999", ""},
		{"POST", "/api/v1/omi/ask", `{"question":""}`},
		{"POST", "/api/v1/faith/ask", `{"text":"` + strings.Repeat("a", 401) + `"}`},
		{"GET", "/api/v1/reports?since=x", ""},
	} {
		code, body, _ := call(t, gw, c.method, c.path, c.body, tok)
		if code != 400 && code != 404 {
			t.Errorf("%s %s %s: %d %s", c.method, c.path, c.body, code, body)
		}
	}
}

func TestGateway_HomeTokenRefusedIsNotThePhones(t *testing.T) {
	gw, _, _ := setup(t, func(w http.ResponseWriter, r *http.Request) { w.WriteHeader(401) })
	code, body, _ := call(t, gw, "GET", "/api/v1/atlas/fob", "", tok)
	if code != 502 || !strings.Contains(body, "Pair the gateway again") {
		t.Fatal(code, body)
	}
}

func TestGateway_NoRedirects(t *testing.T) {
	other := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		t.Error("redirect was followed with", r.Header.Get("Authorization"))
	}))
	defer other.Close()
	gw, _, _ := setup(t, func(w http.ResponseWriter, r *http.Request) { http.Redirect(w, r, other.URL, 302) })
	if code, _, _ := call(t, gw, "GET", "/api/v1/titan/glance", "", tok); code != 502 {
		t.Fatal(code)
	}
}

func TestGateway_UnreachableIs502(t *testing.T) {
	ln, _ := net.Listen("tcp", "127.0.0.1:0")
	addr := ln.Addr().String()
	ln.Close()
	cfg, _ := loadConfig(envMap{"DASH_GW_TOKEN": tok, "DASH_GW_TRUCKD_URL": "http://" + addr, "DASH_GW_TRUCKD_TOKEN": "atl_x"}.get)
	gw := httptest.NewServer(newServer(cfg, newFrames()).Handler())
	defer gw.Close()
	if code, body, _ := call(t, gw, "GET", "/api/v1/atlas/fob", "", tok); code != 502 || !strings.Contains(body, "truckd") {
		t.Fatal(code, body)
	}
	if code, _, _ := call(t, gw, "GET", "/api/v1/titan/glance", "", tok); code != 503 {
		t.Fatal("unset titan", code)
	}
}

func TestGateway_OmiAsk(t *testing.T) {
	var saw string
	var auth string
	gw, _, _ := setup(t, func(w http.ResponseWriter, r *http.Request) {
		if r.URL.Path != "/omi/v1/dev/user/ask" || r.Method != "POST" {
			t.Errorf("odd call %s %s", r.Method, r.URL)
		}
		b, _ := io.ReadAll(r.Body)
		saw, auth = string(b), r.Header.Get("Authorization")
		w.Write([]byte(`{"answer":"` + strings.Repeat("x", 900) + `","sources":[{"id":"c1"}]}`))
	})
	code, body, _ := call(t, gw, "POST", "/api/v1/omi/ask", `{"question":"What did Sam say about the trip?"}`, tok)
	if code != 200 {
		t.Fatal(code, body)
	}
	var out map[string]string
	json.Unmarshal([]byte(body), &out)
	if n := len([]rune(out["answer"])); n != 700 || len(out) != 1 {
		t.Fatalf("answer %d runes, keys %v", n, out)
	}
	if auth != "Bearer omi_dev_readonly" || saw != `{"question":"What did Sam say about the trip?","timezone":"America/Detroit"}` {
		t.Fatal(auth, saw)
	}
}

func faithHome(t *testing.T, events ...string) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		if strings.Contains(r.URL.Path, "confirm") || strings.Contains(r.URL.Path, "approvals") {
			t.Errorf("gateway said yes: %s", r.URL)
		}
		if r.URL.Path != "/faith/api/chat" || r.Header.Get("Authorization") != "Bearer fapp_wizard" {
			t.Errorf("odd call %s %s", r.URL, r.Header.Get("Authorization"))
		}
		w.Header().Set("Content-Type", "text/event-stream")
		for _, e := range events {
			if e == "hang" {
				w.(http.Flusher).Flush()
				<-r.Context().Done()
				return
			}
			io.WriteString(w, "data: "+e+"\n\n")
		}
	}
}

func TestGateway_FaithAskDone(t *testing.T) {
	gw, _, _ := setup(t, faithHome(t,
		`{"type":"conversation","id":"c1"}`, `{"type":"tool","name":"calendar"}`,
		`{"type":"text","delta":"Dinner "}`, `{"type":"text","delta":"is at 6."}`,
		`{"type":"done","text":"Dinner is at 6."}`))
	code, body, _ := call(t, gw, "POST", "/api/v1/faith/ask", `{"text":"When is dinner?"}`, tok)
	if code != 200 || body != "{\"text\":\"Dinner is at 6.\"}\n" {
		t.Fatal(code, body)
	}
}

func TestGateway_FaithAskNeverConfirms(t *testing.T) {
	for _, typ := range []string{"confirm", "approval"} {
		gw, _, _ := setup(t, faithHome(t,
			`{"type":"text","delta":"I can turn on the porch light."}`,
			`{"type":"`+typ+`","id":"k1","summary":"turn on Porch light"}`,
			`{"type":"done","text":"I'll turn on the porch light once you tap Yes."}`))
		code, body, _ := call(t, gw, "POST", "/api/v1/faith/ask", `{"text":"Porch light on"}`, tok)
		var out map[string]string
		json.Unmarshal([]byte(body), &out)
		if code != 200 || out["needs_yes"] != "turn on Porch light" || out["text"] != "I'll turn on the porch light once you tap Yes." {
			t.Fatal(typ, code, body)
		}
	}
}

func TestGateway_FaithConfirmThenTimeoutKeepsTheYes(t *testing.T) {
	gw, _, _ := setup(t, faithHome(t,
		`{"type":"text","delta":"Porch light"}`,
		`{"type":"confirm","id":"k1","summary":"turn on Porch light"}`, "hang"))
	code, body, _ := call(t, gw, "POST", "/api/v1/faith/ask", `{"text":"Porch light on"}`, tok)
	if code != 200 || !strings.Contains(body, `"needs_yes":"turn on Porch light"`) {
		t.Fatal(code, body)
	}
}

func TestGateway_FaithErrorsAndTimeout(t *testing.T) {
	gw, _, _ := setup(t, faithHome(t, `{"type":"error","message":"FAITH can't reach Home Assistant."}`))
	if code, body, _ := call(t, gw, "POST", "/api/v1/faith/ask", `{"text":"hi"}`, tok); code != 502 || !strings.Contains(body, "Home Assistant") {
		t.Fatal(code, body)
	}
	gw2, _, _ := setup(t, faithHome(t, `{"type":"text","delta":"thinking"}`, "hang"))
	if code, body, _ := call(t, gw2, "POST", "/api/v1/faith/ask", `{"text":"hi"}`, tok); code != 504 || !strings.Contains(body, "FAITH took too long") {
		t.Fatal(code, body)
	}
}

func TestGateway_Reports(t *testing.T) {
	gw, _, fr := setup(t, func(http.ResponseWriter, *http.Request) {})
	now := int64(1764300000)
	fr.now = func() time.Time { return time.Unix(now, 0) }
	fr.Add([]byte(`{"m":"atlas","t":"hi","s":1,"ts":1764299000}`))
	fr.Add([]byte(`{"m":"atlas","t":"hi","s":2,"ts":1764299500}`))
	fr.Add([]byte(`{"m":"titan","t":"sum","s":"All 12 up"}`)) // no ts: gets the heard time
	if fr.Add([]byte(`{"t":"hi"}`)) || fr.Add([]byte(`[1]`)) || fr.Add([]byte(`{"m":"a","t":"b","x":"`+strings.Repeat("x", 1100)+`"}`)) {
		t.Fatal("bad frame accepted")
	}
	_, body, _ := call(t, gw, "GET", "/api/v1/reports", "", tok)
	var out struct {
		Frames []map[string]any `json:"frames"`
	}
	json.Unmarshal([]byte(body), &out)
	if len(out.Frames) != 2 || out.Frames[0]["s"] != float64(2) || out.Frames[1]["ts"] != float64(now) {
		t.Fatal("latest:", body)
	}
	_, body, _ = call(t, gw, "GET", "/api/v1/reports?since=1764299200", "", tok)
	json.Unmarshal([]byte(body), &out)
	if len(out.Frames) != 2 || out.Frames[0]["s"] != float64(2) {
		t.Fatal("since:", body)
	}
	for i := 0; i < 2100; i++ {
		fr.Add([]byte(`{"m":"atlas","t":"obd","s":1}`))
	}
	_, body, _ = call(t, gw, "GET", "/api/v1/reports?since=0", "", tok)
	json.Unmarshal([]byte(body), &out)
	if len(out.Frames) != 200 {
		t.Fatal("cap:", len(out.Frames))
	}
}

// A fake broker: checks CONNECT and SUBSCRIBE, then sends two frames.
func TestGateway_MQTT(t *testing.T) {
	ln, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	defer ln.Close()
	go func() {
		c, err := ln.Accept()
		if err != nil {
			return
		}
		defer c.Close()
		r := bufio.NewReader(c)
		typ, body, err := mqttRead(r)
		if err != nil || typ != 1 || !strings.Contains(string(body), "dash-user") || !strings.Contains(string(body), "dash-pass") {
			t.Errorf("connect: %d %q %v", typ, body, err)
			return
		}
		c.Write([]byte{0x20, 2, 0, 0})
		typ, body, _ = mqttRead(r)
		if typ != 8 || !strings.Contains(string(body), "dash/v1/#") {
			t.Errorf("subscribe: %d %q", typ, body)
			return
		}
		pub := func(topic, payload string) {
			c.Write(mqttPacket(0x30, append(mqttStr(topic), payload...)))
		}
		pub("dash/v1/atlas/hi", `{"m":"atlas","t":"hi","s":1,"ts":5}`)
		pub("dash/v1/atlas/dash", `{"m":"atlas","t":"req","s":1,"ts":6}`)
		pub("other/topic", `{"m":"x","t":"y","ts":7}`)
		time.Sleep(time.Second)
	}()
	fr := newFrames()
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	got := make(chan string, 4)
	go listenMQTT(ctx, "tcp://"+ln.Addr().String(), "dash-user", "dash-pass", func(topic string, p []byte) {
		if strings.HasSuffix(topic, "/dash") {
			return
		}
		fr.Add(p)
		got <- topic
	})
	select {
	case tp := <-got:
		if tp != "dash/v1/atlas/hi" {
			t.Fatal(tp)
		}
	case <-time.After(3 * time.Second):
		t.Fatal("no frame")
	}
	time.Sleep(100 * time.Millisecond)
	if n := len(fr.Since(0)); n != 1 {
		t.Fatal("frames", n)
	}
}
