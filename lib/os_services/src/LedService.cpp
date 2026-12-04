#include "LedService.h"

#include <Arduino.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <math.h>

#include "LedHal.h"
#include "Settings.h"

namespace {
using LedService::Effect;
using LedService::Layer;

struct LayerState {
  Effect fx = Effect::Off;
  uint8_t r = 0, g = 0, b = 0;
  uint16_t period = 1000;
  uint32_t startMs = 0;
  int32_t remaining = -1; // blinks left (-1 = endless)
  uint32_t untilMs = 0;   // auto-clear time (0 = never)
};

constexpr int kLayers = (int)Layer::Count;
LayerState s_layers[kLayers];
portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
esp_timer_handle_t s_timer = nullptr;
volatile bool s_enabled = true;
volatile uint8_t s_bright = 40;
uint8_t s_lastR = 255, s_lastG = 255, s_lastB = 255;
volatile uint8_t s_curR = 0, s_curG = 0, s_curB = 0;

// Morse "SOS" pattern in 200 ms units: 1 = on
const uint8_t kSos[] = {1, 0, 1, 0, 1, 0, 0, 0, 1, 1, 1, 0, 1, 1, 1, 0, 1, 1, 1, 0, 0, 0, 1, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0};

void hsv(uint16_t h, uint8_t &r, uint8_t &g, uint8_t &b) {
  uint8_t region = (uint8_t)(h / 60);
  uint8_t rem = (uint8_t)((h % 60) * 255 / 60);
  uint8_t q = (uint8_t)(255 - rem), t = rem;
  switch (region) {
  case 0: r = 255; g = t; b = 0; break;
  case 1: r = q; g = 255; b = 0; break;
  case 2: r = 0; g = 255; b = t; break;
  case 3: r = 0; g = q; b = 255; break;
  case 4: r = t; g = 0; b = 255; break;
  default: r = 255; g = 0; b = q; break;
  }
}

// returns scale 0..255 for a layer at time now, or false when the layer ended
bool evalLayer(LayerState &L, uint32_t now, uint8_t &r, uint8_t &g, uint8_t &b) {
  if (L.fx == Effect::Off) return false;
  if (L.untilMs && (int32_t)(now - L.untilMs) >= 0) {
    L.fx = Effect::Off;
    return false;
  }
  uint32_t t = now - L.startMs;
  uint32_t period = L.period ? L.period : 1000;
  uint32_t scale = 255;
  r = L.r;
  g = L.g;
  b = L.b;
  switch (L.fx) {
  case Effect::Solid: break;
  case Effect::Blink: {
    uint32_t cycle = t / period;
    if (L.remaining >= 0 && cycle >= (uint32_t)L.remaining) {
      L.fx = Effect::Off;
      return false;
    }
    scale = (t % period) < period / 2 ? 255 : 0;
    break;
  }
  case Effect::Breathe: {
    float ph = (float)(t % period) / (float)period;
    scale = (uint32_t)(127.5f * (1.0f - cosf(ph * 2.0f * (float)M_PI)));
    break;
  }
  case Effect::Pulse: {
    uint32_t p = t % period;
    scale = p < period / 8 ? 255 : (p < period / 4 ? 255 - (p - period / 8) * 255 / (period / 8) : 0);
    break;
  }
  case Effect::Rainbow: hsv((uint16_t)((t % period) * 360 / period), r, g, b); break;
  case Effect::Strobe: scale = (t % period) < period / 5 ? 255 : 0; break;
  case Effect::Sos: scale = kSos[(t / 200) % sizeof(kSos)] ? 255 : 0; break;
  case Effect::Off: return false;
  }
  r = (uint8_t)(r * scale / 255);
  g = (uint8_t)(g * scale / 255);
  b = (uint8_t)(b * scale / 255);
  return true;
}

void tick(void *) {
  uint32_t now = millis();
  uint8_t r = 0, g = 0, b = 0;
  bool flash = false;
  portENTER_CRITICAL(&s_mux);
  for (int i = kLayers - 1; i >= 0; --i) {
    if (evalLayer(s_layers[i], now, r, g, b)) {
      flash = i == (int)Layer::Flashlight;
      break;
    }
  }
  portEXIT_CRITICAL(&s_mux);
  s_curR = r;
  s_curG = g;
  s_curB = b;
  if (!flash) {
    if (!s_enabled) r = g = b = 0;
    uint32_t br = s_bright;
    r = (uint8_t)(r * br / 100);
    g = (uint8_t)(g * br / 100);
    b = (uint8_t)(b * br / 100);
  }
  if (r != s_lastR || g != s_lastG || b != s_lastB) {
    LedHal::set(r, g, b);
    s_lastR = r;
    s_lastG = g;
    s_lastB = b;
  }
}
} // namespace

namespace LedService {

void begin() {
  SysSettings s = Settings::get();
  s_enabled = s.ledOn;
  s_bright = s.ledBr;
  esp_timer_create_args_t args = {};
  args.callback = &tick;
  args.name = "led";
  args.dispatch_method = ESP_TIMER_TASK;
  if (esp_timer_create(&args, &s_timer) == ESP_OK) esp_timer_start_periodic(s_timer, 20000);
}

void set(Layer layer, Effect fx, uint8_t r, uint8_t g, uint8_t b, uint16_t periodMs) {
  LayerState L;
  L.fx = fx;
  L.r = r;
  L.g = g;
  L.b = b;
  L.period = periodMs;
  L.startMs = millis();
  portENTER_CRITICAL(&s_mux);
  s_layers[(int)layer] = L;
  portEXIT_CRITICAL(&s_mux);
}

void clear(Layer layer) {
  portENTER_CRITICAL(&s_mux);
  s_layers[(int)layer].fx = Effect::Off;
  portEXIT_CRITICAL(&s_mux);
}

void notifyBlink(uint8_t r, uint8_t g, uint8_t b, uint8_t count) {
  if (Settings::get().dnd) return;
  LayerState L;
  L.fx = Effect::Blink;
  L.r = r;
  L.g = g;
  L.b = b;
  L.period = 400;
  L.startMs = millis();
  L.remaining = count;
  portENTER_CRITICAL(&s_mux);
  s_layers[(int)Layer::Notify] = L;
  portEXIT_CRITICAL(&s_mux);
}

void setEnabled(bool on) { s_enabled = on; }
void setBrightness(uint8_t pct) { s_bright = pct > 100 ? 100 : pct; }

void preview(uint8_t r, uint8_t g, uint8_t b) {
  LayerState L;
  L.fx = Effect::Solid;
  L.r = r;
  L.g = g;
  L.b = b;
  L.startMs = millis();
  L.untilMs = L.startMs + 1500;
  portENTER_CRITICAL(&s_mux);
  s_layers[(int)Layer::App] = L;
  portEXIT_CRITICAL(&s_mux);
}

void setLevel(uint8_t r, uint8_t g, uint8_t b, uint8_t level) {
  set(Layer::App, Effect::Solid, (uint8_t)(r * level / 255), (uint8_t)(g * level / 255), (uint8_t)(b * level / 255));
}

void currentColor(uint8_t &r, uint8_t &g, uint8_t &b) {
  r = s_curR;
  g = s_curG;
  b = s_curB;
}

} // namespace LedService
