// Cams: Atlas's cameras (rock cams, front, rear) as snapshots over the truck
// Wi-Fi: GET /api/cam/<id>.jpg?w=320 with the owner token, as fast as they
// come (a few a second). ESP-NOW is far too small for pictures.
#include <HTTPClient.h>
#include <TJpg_Decoder.h>
#include <WiFi.h>

#include "atlas_subs.h"
#include "config.h"
#include "gfx.h"
#include "net.h"

using namespace gfx;

namespace {
constexpr size_t kMaxJpeg = 40 * 1024;
constexpr int kSegY = kTop + 50, kPicY = kTop + 100, kPicH = 240;
constexpr int kInfoY = kPicY + kPicH + 6;
constexpr uint32_t kGapMs = 150;  // between fetches, so touch stays quick

bool camOut(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t* bmp) {
  if (y >= kPicY + kPicH) return false;
  if (y < kPicY) return true;
  if (y + h > kPicY + kPicH) h = kPicY + kPicH - y;
  tft.pushImage(x, y, w, h, bmp);
  return true;
}
}  // namespace

bool CamsMod::atlasFrame(const char* t, const char* json, size_t len, uint32_t now) {
  if (strcmp(t, "cams")) return false;
  if (dash::parseCams(json, len, c_)) {
    heardNow(now);
    if (cam_ >= c_.n) cam_ = 0;
    camsRev_++;
  }
  return true;
}

bool CamsMod::homeCard(dash::HomeCard& c, uint32_t) const {
  if (!c_.have || !c_.n) return false;
  snprintf(c.title, sizeof c.title, "Cams");
  snprintf(c.line, sizeof c.line, "%d camera%s: tap to watch", c_.n, c_.n == 1 ? "" : "s");
  return true;
}

void CamsMod::opened() {
  open_ = true;
  paused_ = false;
  msg_[0] = 0;
  drawnCamsRev_ = drawnFrameRev_ = UINT32_MAX;
  nextFetch_ = 0;
  if (!buf_) buf_ = (uint8_t*)malloc(kMaxJpeg);
  if (!buf_) snprintf(msg_, sizeof msg_, "Not enough memory for pictures right now");
  len_ = 0;
  if (AtlasMod::get()) AtlasMod::get()->askAgain();
}

void CamsMod::closed() {
  open_ = false;
  free(buf_);  // 40 KB back for everything else
  buf_ = nullptr;
  len_ = 0;
}

void CamsMod::loop(uint32_t now, bool netUp) {
  AtlasSubMod::loop(now, netUp);
  if (!open_ || paused_ || !buf_ || !c_.n || (int32_t)(now - nextFetch_) < 0) return;
  AtlasMod* a = AtlasMod::get();
  if (!a || !a->apiReady()) return;
  bool ok = fetch();
  nextFetch_ = millis() + (ok ? kGapMs : 2000);
}

bool CamsMod::fetch() {
  char path[48];
  if (!dash::camPath(c_.id[cam_], path, sizeof path)) return false;
  AtlasMod* a = AtlasMod::get();
  WiFiClient c;
  HTTPClient http;
  http.setTimeout(3000);
  http.setConnectTimeout(2000);
  http.useHTTP10(true);  // no chunking: the body is the picture
  if (!http.begin(c, a->apiUrl(path))) return false;
  http.addHeader("Authorization", String("Bearer ") + AtlasMod::ownerToken());
  int code = http.GET();
  bool ok = false;
  if (code == 200) {
    int total = http.getSize();
    if (total > (int)kMaxJpeg) {
      snprintf(msg_, sizeof msg_, "Picture too big (%d KB): ask truckd for w=320", total / 1024);
    } else {
      WiFiClient* s = http.getStreamPtr();
      size_t n = 0;
      uint32_t t0 = millis();
      while ((total < 0 || (int)n < total) && n < kMaxJpeg && millis() - t0 < 3000) {
        int k = s->available();
        if (k > 0) n += s->read(buf_ + n, min((size_t)k, kMaxJpeg - n));
        else if (!s->connected()) break;
        else delay(1);
      }
      if (n > 4 && buf_[0] == 0xFF && buf_[1] == 0xD8) {
        len_ = n;
        frameRev_++;
        gotAt_ = millis();
        msg_[0] = 0;
        ok = true;
        frames_++;
        if (gotAt_ - fpsAt_ >= 2000) {
          fps_ = frames_ * 1000.0f / (gotAt_ - fpsAt_);
          frames_ = 0;
          fpsAt_ = gotAt_;
        }
      } else {
        snprintf(msg_, sizeof msg_, "truckd sent something that isn't a picture");
      }
    }
  } else if (code == 401 || code == 403) {
    snprintf(msg_, sizeof msg_, "truckd refused the owner token");
  } else if (code == 404) {
    snprintf(msg_, sizeof msg_, "%s isn't answering on Atlas", c_.name[cam_]);
  } else {
    snprintf(msg_, sizeof msg_, code < 0 ? "truckd isn't answering" : "truckd answered %d", code);
  }
  http.end();
  if (!ok) frameRev_++;  // show the words
  return ok;
}

bool CamsMod::dirty(uint32_t) { return camsRev_ != drawnCamsRev_ || frameRev_ != drawnFrameRev_; }

void CamsMod::draw(uint32_t now, bool full) {
  if (full || camsRev_ != drawnCamsRev_) {
    drawnCamsRev_ = camsRev_;
    clearContent();
    heading("Cams");
    if (!c_.have || !c_.n) {
      wrap("Atlas hasn't listed any cameras yet. They show here once the truck is on.", 16, kTop + 60, W - 32, 2, MUTED, BG, 4);
      return;
    }
    const char* names[dash::kMaxCams];
    for (int i = 0; i < c_.n; i++) names[i] = c_.name[i];
    segments(names, c_.n, cam_, kSegY);
    tft.fillRect(0, kPicY, W, kPicH, CARD);
    drawnFrameRev_ = UINT32_MAX;
  }
  if (frameRev_ == drawnFrameRev_) return;
  drawnFrameRev_ = frameRev_;
  AtlasMod* a = AtlasMod::get();
  const char* why = "";
  if (!*DASH_ATLAS_OWNER_TOKEN) why = "Cameras need the owner token (DASH_ATLAS_OWNER_TOKEN).";
  else if (!a || !a->apiReady()) why = "Join the truck Wi-Fi to watch the cameras.";
  if (len_ && !*why) {
    uint16_t w = 0, h = 0;
    TJpgDec.getJpgSize(&w, &h, buf_, len_);
    TJpgDec.setJpgScale(w > W * 2 ? 2 : 1);
    TJpgDec.setCallback(camOut);
    int dw = w > W * 2 ? w / 2 : w, dh = w > W * 2 ? h / 2 : h;
    TJpgDec.drawJpg((W - dw) / 2, kPicY + (kPicH - dh) / 2, buf_, len_);
  } else if (*why || *msg_) {
    tft.fillRect(0, kPicY, W, kPicH, CARD);
    wrap(*why ? why : msg_, 24, kPicY + 100, W - 48, 2, MUTED, CARD, 3);
  }
  // Under the picture: what's happening, in words.
  char line[72];
  if (paused_) snprintf(line, sizeof line, "Paused. Tap the picture to go on.");
  else if (*msg_ && len_) snprintf(line, sizeof line, "%s", msg_);
  else if (len_) snprintf(line, sizeof line, "Live, %.1f pictures a second. Tap to pause.", fps_);
  else snprintf(line, sizeof line, "Asking %s...", c_.n ? c_.name[cam_] : "Atlas");
  tft.fillRect(0, kInfoY, W, 20, BG);
  char cut[72];
  fit(cut, sizeof cut, line, 2, W - 24);
  text(cut, W / 2, kInfoY, 2, MUTED, TC_DATUM);
  (void)now;
}

void CamsMod::tap(int x, int y, uint32_t now) {
  if (!c_.n) return;
  if (y >= kSegY && y < kSegY + 44) {
    cam_ = segmentAt(x, c_.n);
    len_ = 0;
    msg_[0] = 0;
    paused_ = false;
    nextFetch_ = 0;
    draw(now, true);
    return;
  }
  if (y >= kPicY && y < kPicY + kPicH) {
    paused_ = !paused_;
    nextFetch_ = 0;
    frameRev_++;
  }
}
