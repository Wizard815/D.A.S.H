// Command dash-gateway serves the DASH app's gateway API
// (docs/app/gateway-api.md): the phone's one token in, the gateway's own
// truckd, T.I.T.A.N, Omi and FAITH tokens out.
package main

import (
	"context"
	"errors"
	"log"
	"net/http"
	"os/signal"
	"strings"
	"syscall"
	"time"
)

func main() {
	cfg, err := envConfig()
	if err != nil {
		log.Fatal(err)
	}
	ctx, stop := signal.NotifyContext(context.Background(), syscall.SIGINT, syscall.SIGTERM)
	defer stop()

	frames := newFrames()
	if cfg.MQTTURL != "" {
		go listenMQTT(ctx, cfg.MQTTURL, cfg.MQTTUser, cfg.MQTTPass, func(topic string, payload []byte) {
			if strings.HasSuffix(topic, "/dash") {
				return // DASH's own requests, not reports
			}
			frames.Add(payload)
		})
	}

	srv := &http.Server{
		Addr:              cfg.Addr,
		Handler:           newServer(cfg, frames).Handler(),
		ReadHeaderTimeout: 10 * time.Second,
		WriteTimeout:      90 * time.Second,
	}
	go func() {
		<-ctx.Done()
		sctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
		defer cancel()
		srv.Shutdown(sctx)
	}()
	log.Printf("dash-gateway on %s (truckd %t, titan %t, omi %t, faith %t, mqtt %t)", cfg.Addr,
		cfg.TruckdURL != "", cfg.TitanURL != "", cfg.OmiURL != "", cfg.FaithURL != "", cfg.MQTTURL != "")
	if err := srv.ListenAndServe(); err != nil && !errors.Is(err, http.ErrServerClosed) {
		log.Fatal(err)
	}
}
