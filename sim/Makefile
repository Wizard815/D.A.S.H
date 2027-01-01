# The D.A.S.H and watch simulators (README.md). `make deps` fetches the same
# library versions the firmware builds with; then `make` and `make run`.
DEPS ?= deps
FW   := ../firmware
CJSON ?= /usr/include/cjson
CXX ?= g++
CC  ?= gcc
OUT := build

all: $(OUT)/dash $(OUT)/watch

deps:
	sh fetch-deps.sh $(DEPS)

# ---- D.A.S.H: the firmware's own sources, TFT_eSPI and all ----
DASH_FLAGS := -O1 -w -no-pie -fno-pie -fpermissive -std=gnu++17 -Uunix -DARDUINO=10812 -DTJPGD_LOAD_FFS -Idash/shim -I$(FW)/src -I$(FW)/include -I$(FW)/lib/dash_core/src \
  $(addprefix -I$(DEPS)/,TFT_eSPI ArduinoJson/src PubSubClient/src QRCode/src TJpg_Decoder/src) \
  $(shell sed -n '/^\[env:freenove_40\]/,/^\[env:native\]/{s/^  -D \([^ ;]*\).*/-D\1/p}' $(FW)/platformio.ini | grep -v -e SMOOTH_FONT -e CONFIG_)
DASH_SRC := dash/host.cpp dash/shim/ble_reports_sim.cpp \
  $(filter-out $(FW)/src/ble_reports.cpp,$(wildcard $(FW)/src/*.cpp $(FW)/src/mods/*.cpp $(FW)/lib/dash_core/src/*.cpp)) \
  $(DEPS)/TFT_eSPI/TFT_eSPI.cpp $(DEPS)/PubSubClient/src/PubSubClient.cpp $(DEPS)/TJpg_Decoder/src/TJpg_Decoder.cpp

$(OUT)/dash: $(DASH_SRC) $(wildcard dash/shim/*.h $(FW)/src/*.h $(FW)/src/mods/*.h $(FW)/lib/dash_core/src/*.h) | $(OUT)
	$(CC) -O1 -w -fno-pie -c $(DEPS)/QRCode/src/qrcode.c -o $(OUT)/qrcode.o
	$(CC) -O1 -w -fno-pie -c $(DEPS)/TJpg_Decoder/src/tjpgd.c -o $(OUT)/tjpgd.o
	$(CXX) $(DASH_FLAGS) $(DASH_SRC) $(OUT)/qrcode.o $(OUT)/tjpgd.o -o $@

# ---- the watch: its face and phone-link screens on LVGL ----
WATCH := ../WATCH/firmware/app/components
LVGL := $(DEPS)/lvgl
WATCH_INC := -Iwatch/shim -I$(LVGL) -I$(WATCH)/watch_face -I$(WATCH)/watch_face/include \
  -I$(WATCH)/watch_link/include -I$(CJSON) -DLV_CONF_INCLUDE_SIMPLE
WATCH_SRC := watch/host.cpp $(WATCH)/watch_face/watch_face.cpp $(WATCH)/watch_link/watch_link.cpp

$(OUT)/liblvgl.a: watch/shim/lv_conf.h | $(OUT)
	mkdir -p $(OUT)/lvgl
	for f in $$(find $(LVGL)/src -name '*.c'); do \
	  o=$(OUT)/lvgl/$$(echo $$f | md5sum | cut -c1-16).o; \
	  echo "$(CC) -O1 -w $(WATCH_INC) -c $$f -o $$o"; done | xargs -d '\n' -P $$(nproc) -I{} sh -c '{}'
	ar rcs $@ $(OUT)/lvgl/*.o

$(OUT)/watch: $(WATCH_SRC) $(WATCH)/watch_face/face_config.c $(WATCH)/watch_link/link_frame.c $(wildcard watch/shim/*) $(OUT)/liblvgl.a
	$(CC) -O1 -w $(WATCH_INC) -c $(WATCH)/watch_face/face_config.c -o $(OUT)/face_config.o
	$(CC) -O1 -w $(WATCH_INC) -c $(WATCH)/watch_link/link_frame.c -o $(OUT)/link_frame.o
	$(CXX) -O1 -w -std=gnu++20 $(WATCH_INC) $(WATCH_SRC) $(OUT)/face_config.o $(OUT)/link_frame.o \
	  $(OUT)/liblvgl.a -lcjson -Wl,--wrap=time,--wrap=settimeofday -o $@

$(OUT):
	mkdir -p $@

# ---- any one Arduino sketch: make sketch SKETCH=path/name.ino ----
SKETCH ?= examples/blink/blink.ino
SERVE ?= python3 server.py --sketch
sketch: | $(OUT)
	$(CC) -O1 -w -fno-pie -c $(DEPS)/QRCode/src/qrcode.c -o $(OUT)/qrcode.o
	$(CXX) $(DASH_FLAGS) -DSIM_SKETCH -include Arduino.h dash/host.cpp -x c++ $(SKETCH) -x none \
	  $(DEPS)/TFT_eSPI/TFT_eSPI.cpp $(OUT)/qrcode.o -o $(OUT)/sketch
	$(SERVE)

run: all
	python3 server.py

bench:
	python3 bench.py

test: all
	python3 -m unittest -v test_sim test_bench

.PHONY: all deps run test sketch bench
