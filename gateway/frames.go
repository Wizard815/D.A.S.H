package main

import (
	"encoding/json"
	"sort"
	"sync"
	"time"
)

const (
	maxFrameBytes = 1024 // MQTT can carry more than the 240 bytes of ESP-NOW
	maxKeep       = 2000 // frames kept in memory
	maxAnswer     = 200  // frames per answer
)

// Frames keeps recent dash-mod v1 frames in memory, oldest first, and the
// latest of each m/t (like MQTT's retained messages). Lost on restart, which
// is fine: MQTT hands the retained ones back on connect.
type Frames struct {
	mu     sync.Mutex
	list   []json.RawMessage
	ts     []int64
	latest map[string]int // "m/t" -> index into list
	now    func() time.Time
}

func newFrames() *Frames {
	return &Frames{latest: map[string]int{}, now: time.Now}
}

// Add stores one frame. It must be a JSON object with string "m" and "t",
// at most 1024 bytes. A missing "ts" becomes the time the gateway heard it.
// Returns false if the frame was refused.
func (f *Frames) Add(raw []byte) bool {
	if len(raw) > maxFrameBytes {
		return false
	}
	var o map[string]any
	if json.Unmarshal(raw, &o) != nil || o == nil {
		return false
	}
	m, ok1 := o["m"].(string)
	t, ok2 := o["t"].(string)
	if !ok1 || !ok2 || m == "" || t == "" {
		return false
	}
	ts, ok := o["ts"].(float64)
	if !ok || ts <= 0 {
		ts = float64(f.now().Unix())
		o["ts"] = int64(ts)
		b, err := json.Marshal(o)
		if err != nil || len(b) > maxFrameBytes {
			return false
		}
		raw = b
	}
	f.mu.Lock()
	defer f.mu.Unlock()
	f.list = append(f.list, append(json.RawMessage(nil), raw...))
	f.ts = append(f.ts, int64(ts))
	f.latest[m+"/"+t] = len(f.list) - 1
	if len(f.list) > maxKeep {
		drop := len(f.list) - maxKeep
		f.list = append([]json.RawMessage(nil), f.list[drop:]...)
		f.ts = append([]int64(nil), f.ts[drop:]...)
		for k, i := range f.latest {
			if i < drop {
				delete(f.latest, k) // too old to be "latest" anyway
			} else {
				f.latest[k] = i - drop
			}
		}
	}
	return true
}

// Since answers the frames heard after since (oldest first, at most 200),
// or, with since < 0, the latest frame of each m/t.
func (f *Frames) Since(since int64) []json.RawMessage {
	f.mu.Lock()
	defer f.mu.Unlock()
	out := []json.RawMessage{}
	if since < 0 {
		idx := make([]int, 0, len(f.latest))
		for _, i := range f.latest {
			idx = append(idx, i)
		}
		sort.Ints(idx)
		for _, i := range idx {
			out = append(out, f.list[i])
		}
		if len(out) > maxAnswer {
			out = out[len(out)-maxAnswer:]
		}
		return out
	}
	for i, ts := range f.ts {
		if ts > since {
			out = append(out, f.list[i])
			if len(out) == maxAnswer {
				break
			}
		}
	}
	return out
}
