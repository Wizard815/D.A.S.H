package main

import (
	"fmt"
	"os"
	"strings"
	"time"
)

// Config comes from DASH_GW_* env vars. Every home service is optional: a
// route whose service isn't set answers 503 with plain words.
type Config struct {
	Addr  string // listen address, default :8150
	Token string // the phone's gateway token (required, 24+ chars)

	TruckdURL, TruckdToken string // truckd base URL and the gateway's own owner token (atl_...)
	TitanURL, TitanToken   string // T.I.T.A.N base URL and its glance token
	OmiURL, OmiKey, OmiTZ  string // Omi API base URL, read-only omi_dev_ key, IANA time zone
	FaithURL, FaithToken   string // FAITH base URL and Wizard's own client token (fapp_...)

	MQTTURL, MQTTUser, MQTTPass string // tcp://host:1883 or mqtts://host:8883

	FaithTimeout time.Duration
}

func loadConfig(get func(string) string) (Config, error) {
	c := Config{
		Addr:        or(get("DASH_GW_ADDR"), ":8150"),
		Token:       get("DASH_GW_TOKEN"),
		TruckdURL:   trimURL(get("DASH_GW_TRUCKD_URL")),
		TruckdToken: get("DASH_GW_TRUCKD_TOKEN"),
		TitanURL:    trimURL(get("DASH_GW_TITAN_URL")),
		TitanToken:  get("DASH_GW_TITAN_TOKEN"),
		OmiURL:      trimURL(get("DASH_GW_OMI_URL")),
		OmiKey:      get("DASH_GW_OMI_KEY"),
		OmiTZ:       or(get("DASH_GW_OMI_TZ"), "UTC"),
		FaithURL:    trimURL(get("DASH_GW_FAITH_URL")),
		FaithToken:  get("DASH_GW_FAITH_TOKEN"),
		MQTTURL:     get("DASH_GW_MQTT_URL"),
		MQTTUser:    get("DASH_GW_MQTT_USER"),
		MQTTPass:    get("DASH_GW_MQTT_PASS"),

		FaithTimeout: 60 * time.Second,
	}
	if len(c.Token) < 24 {
		return c, fmt.Errorf("DASH_GW_TOKEN must be set to a random token of 24+ characters")
	}
	if c.OmiKey != "" && !strings.HasPrefix(c.OmiKey, "omi_dev_") {
		return c, fmt.Errorf("DASH_GW_OMI_KEY must be a read-only Omi developer key (omi_dev_...)")
	}
	if c.FaithToken != "" && !strings.HasPrefix(c.FaithToken, "fapp_") {
		return c, fmt.Errorf("DASH_GW_FAITH_TOKEN must be your own FAITH client token (fapp_...)")
	}
	for name, pair := range map[string][2]string{
		"TRUCKD": {c.TruckdURL, c.TruckdToken},
		"TITAN":  {c.TitanURL, c.TitanToken},
		"OMI":    {c.OmiURL, c.OmiKey},
		"FAITH":  {c.FaithURL, c.FaithToken},
	} {
		if (pair[0] == "") != (pair[1] == "") {
			return c, fmt.Errorf("set both DASH_GW_%s_URL and its token, or neither", name)
		}
		if pair[0] != "" && !strings.HasPrefix(pair[0], "http://") && !strings.HasPrefix(pair[0], "https://") {
			return c, fmt.Errorf("DASH_GW_%s_URL must start with http:// or https://", name)
		}
	}
	return c, nil
}

func envConfig() (Config, error) { return loadConfig(os.Getenv) }

func or(v, d string) string {
	if v == "" {
		return d
	}
	return v
}

func trimURL(u string) string { return strings.TrimRight(strings.TrimSpace(u), "/") }
