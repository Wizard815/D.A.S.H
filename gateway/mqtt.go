package main

import (
	"bufio"
	"context"
	"crypto/tls"
	"encoding/binary"
	"errors"
	"fmt"
	"io"
	"log"
	"net"
	"net/url"
	"strings"
	"time"
)

// A small MQTT 3.1.1 subscriber (QoS 0 only): enough to hear dash/v1/# and
// nothing else. It never publishes. Kept here so the gateway has no
// dependencies.

const mqttKeepAlive = 30 * time.Second

// listenMQTT connects, subscribes to dash/v1/#, and passes each frame to add
// until ctx ends. It reconnects with backoff.
func listenMQTT(ctx context.Context, rawURL, user, pass string, add func(topic string, payload []byte)) {
	wait := time.Second
	for ctx.Err() == nil {
		err := mqttSession(ctx, rawURL, user, pass, add)
		if ctx.Err() != nil {
			return
		}
		log.Printf("mqtt: %v (again in %s)", err, wait)
		select {
		case <-ctx.Done():
			return
		case <-time.After(wait):
		}
		if wait < time.Minute {
			wait *= 2
		}
	}
}

func mqttDial(ctx context.Context, rawURL string) (net.Conn, error) {
	u, err := url.Parse(rawURL)
	if err != nil {
		return nil, err
	}
	d := &net.Dialer{Timeout: 10 * time.Second}
	switch u.Scheme {
	case "tcp", "mqtt":
		host := u.Host
		if u.Port() == "" {
			host += ":1883"
		}
		return d.DialContext(ctx, "tcp", host)
	case "mqtts", "ssl", "tls":
		host := u.Host
		if u.Port() == "" {
			host += ":8883"
		}
		return (&tls.Dialer{NetDialer: d, Config: &tls.Config{ServerName: u.Hostname(), MinVersion: tls.VersionTLS12}}).DialContext(ctx, "tcp", host)
	}
	return nil, fmt.Errorf("DASH_GW_MQTT_URL must start with tcp:// or mqtts://")
}

func mqttSession(ctx context.Context, rawURL, user, pass string, add func(string, []byte)) error {
	conn, err := mqttDial(ctx, rawURL)
	if err != nil {
		return err
	}
	defer conn.Close()
	stop := context.AfterFunc(ctx, func() { conn.Close() })
	defer stop()

	if _, err := conn.Write(mqttConnect(user, pass)); err != nil {
		return err
	}
	r := bufio.NewReader(conn)
	conn.SetReadDeadline(time.Now().Add(10 * time.Second))
	typ, body, err := mqttRead(r)
	if err != nil {
		return err
	}
	if typ != 2 || len(body) < 2 {
		return errors.New("broker sent no CONNACK")
	}
	if body[1] != 0 {
		return fmt.Errorf("broker refused the login (code %d)", body[1])
	}
	if _, err := conn.Write(mqttSubscribe(1, "dash/v1/#")); err != nil {
		return err
	}
	log.Printf("mqtt: listening on dash/v1/#")

	pings := time.NewTicker(mqttKeepAlive / 2)
	defer pings.Stop()
	go func() {
		for {
			select {
			case <-ctx.Done():
				return
			case <-pings.C:
				if _, err := conn.Write([]byte{0xC0, 0}); err != nil {
					conn.Close()
					return
				}
			}
		}
	}()
	for {
		conn.SetReadDeadline(time.Now().Add(mqttKeepAlive * 2))
		typ, body, err := mqttRead(r)
		if err != nil {
			return err
		}
		if typ != 3 { // only PUBLISH matters; SUBACK and PINGRESP are fine
			continue
		}
		topic, payload, ok := mqttPublish(body)
		if ok {
			add(topic, payload)
		}
	}
}

func mqttConnect(user, pass string) []byte {
	var p []byte
	p = append(p, mqttStr("MQTT")...)
	p = append(p, 4)    // 3.1.1
	flags := byte(0x02) // clean session
	if user != "" {
		flags |= 0x80
		if pass != "" {
			flags |= 0x40
		}
	}
	p = append(p, flags)
	p = binary.BigEndian.AppendUint16(p, uint16(mqttKeepAlive/time.Second))
	p = append(p, mqttStr(fmt.Sprintf("dash-gateway-%d", time.Now().UnixNano()%1e6))...)
	if user != "" {
		p = append(p, mqttStr(user)...)
		if pass != "" {
			p = append(p, mqttStr(pass)...)
		}
	}
	return mqttPacket(0x10, p)
}

func mqttSubscribe(id uint16, topic string) []byte {
	p := binary.BigEndian.AppendUint16(nil, id)
	p = append(p, mqttStr(topic)...)
	p = append(p, 0) // QoS 0
	return mqttPacket(0x82, p)
}

func mqttStr(s string) []byte {
	return append(binary.BigEndian.AppendUint16(nil, uint16(len(s))), s...)
}

func mqttPacket(header byte, body []byte) []byte {
	out := []byte{header}
	n := len(body)
	for {
		b := byte(n % 128)
		n /= 128
		if n > 0 {
			b |= 0x80
		}
		out = append(out, b)
		if n == 0 {
			break
		}
	}
	return append(out, body...)
}

// mqttRead reads one packet: its type (high nibble) and body. Packets over
// 64 KB are refused (frames are at most 1 KB).
func mqttRead(r *bufio.Reader) (byte, []byte, error) {
	h, err := r.ReadByte()
	if err != nil {
		return 0, nil, err
	}
	n, mul := 0, 1
	for i := 0; ; i++ {
		b, err := r.ReadByte()
		if err != nil {
			return 0, nil, err
		}
		n += int(b&0x7f) * mul
		if b&0x80 == 0 {
			break
		}
		if i == 3 {
			return 0, nil, errors.New("bad packet length")
		}
		mul *= 128
	}
	if n > 64<<10 {
		return 0, nil, errors.New("packet too big")
	}
	body := make([]byte, n)
	if _, err := io.ReadFull(r, body); err != nil {
		return 0, nil, err
	}
	// Keep the QoS bits for PUBLISH in the type's low nibble.
	typ := h >> 4
	if typ == 3 && h&0x06 != 0 {
		// QoS 1/2 carry a packet id after the topic; we subscribed at QoS 0
		// so the broker shouldn't send them. Mark them to be skipped.
		return 0x33, body, nil
	}
	return typ, body, nil
}

func mqttPublish(body []byte) (string, []byte, bool) {
	if len(body) < 2 {
		return "", nil, false
	}
	n := int(binary.BigEndian.Uint16(body))
	if len(body) < 2+n {
		return "", nil, false
	}
	topic := string(body[2 : 2+n])
	if !strings.HasPrefix(topic, "dash/v1/") {
		return "", nil, false
	}
	return topic, body[2+n:], true
}
