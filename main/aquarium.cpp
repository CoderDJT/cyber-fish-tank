// Aquarium Espresso for the 240x240 ST7789 on ESP32-S3. The two aquascapes
// are stored in flash; the fish, bubbles and water light are drawn on-device.
#include <esp_heap_caps.h>
#include "lgfx_setup.h"
#include "aquascape.h"
#include "betta_scene.h"
#include "gfx.h"
#include "rig.h"
#include "sim.h"
#include "renderer.h"
#include "scene_rotation.h"
#include "vibration.h"
#include "bubbles.h"
#include "critters.h"
#include "visitors.h"
#include "fastmath.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_system.h"
#include "nvs_flash.h"
#if CONFIG_AQUARIUM_NETWORK
#include <algorithm>
#include <cstring>
#include <ctime>
#include "esp_attr.h"
#include "aquarium_network.h"
#include "clock_faces.h"
#include "network_screen.h"
#endif

extern uint32_t tRestore[2], tSeg[2], tExtra[2];

static LGFX tft;
static Sim  sim;
static DisplayMode mode = DisplayMode::Auto;
#if CONFIG_AQUARIUM_NETWORK
static bool previewGlass = false;
#endif
static uint64_t modeSinceMs = 0;

static uint64_t monotonicMs() {
  return static_cast<uint64_t>(esp_timer_get_time()) / 1000;
}

static const char* viewName(DisplayMode view) {
  switch (view) {
    case DisplayMode::Planted: return "PLANTED";
    case DisplayMode::Prism: return "PRISM";
    case DisplayMode::Betta: return "BETTA";
    case DisplayMode::Clock: return "CLOCK";
    case DisplayMode::Weather: return "WEATHER";
    case DisplayMode::Auto: return "AUTO";
  }
  return "AUTO";
}

static void switchOnKnock(const Playlist& playlist, uint64_t nowMs) {
  const auto next = nextManualScene(playlist, mode);
  if (next == mode) return;
  mode = next;
  modeSinceMs = nowMs;
#if CONFIG_AQUARIUM_NETWORK
  previewGlass = false;
#endif
  std::printf("VIB VIEW %s\n", viewName(mode));
}

#define PERF_LOG 0     // 1: print frame timings every 5 s
#define FB_DUMP 0      // debug: DUMP sends the last frame over serial, BENCH times drawing
                       // one frame 30 times over, REC <n> streams the next n frames at a
                       // fixed 1/23 s step (0 for normal use)

// ---------------------------------------------------------------------------
// Serial console: choosing what goes in each of the five places (sim.h).
//
//   SET <1-5> <CODE>              one place, e.g. SET 1 GPY
//   SET ALL <C1> <C2> <C3> <C4> <C5>   all five, RND for "as usual"
//   SHOW                          what is set
//   RESET | CLEAR                 everything back to RND
//   HELP                          the codes
//   REBOOT                        restart, to see it
//
// A set place takes any kind at all. Settings are kept in NVS and take effect
// at the next boot - the tank is never restocked under the viewer.
// ---------------------------------------------------------------------------
static SemaphoreHandle_t semFrame, semDone, semBand;   // see pusher()
static const char* PREF_NS = "aqesp";
static const char* PREF_KEY = "places";

static void loadPlaces() {
  nvs_handle_t prefs;
  if (nvs_open(PREF_NS, NVS_READONLY, &prefs) != ESP_OK) return;
  uint8_t b[N_PLACES];
  size_t size = sizeof(b);
  if (nvs_get_blob(prefs, PREF_KEY, b, &size) == ESP_OK && size == sizeof(b))
    for (int p = 0; p < N_PLACES; p++) gForce[p] = (b[p] < FC_COUNT) ? b[p] : static_cast<uint8_t>(FC_RND);
  nvs_close(prefs);
}

static bool savePlaces() {
  nvs_handle_t prefs;
  esp_err_t result = nvs_open(PREF_NS, NVS_READWRITE, &prefs);
  if (result == ESP_OK) {
    result = nvs_set_blob(prefs, PREF_KEY, gForce, N_PLACES);
    if (result == ESP_OK) result = nvs_commit(prefs);
    nvs_close(prefs);
  }
  if (result != ESP_OK) std::printf("ERROR: could not save stocking: %s\n", esp_err_to_name(result));
  return result == ESP_OK;
}

static void showPlaces() {
  static const char* const PLACE[N_PLACES] = {
    "neon tetra 3", "guppy 3", "guppy 2", "black tetra 2", "corydoras 1" };
  for (int p = 0; p < N_PLACES; p++)
    std::printf("  %d (%s): %s  %s\n", p + 1, PLACE[p], fishCodeName(gForce[p]),
                  fishCodeLabel(gForce[p]));
}

// EBI works but is not listed: it is the secret
static void showHelp() {
  std::fputs(R"(Aquarium Espresso (ESP32-S3)

Command:
 SET [SlotNum 1-5] [Species]

 e.g.
  SET 1 GPY

SET ALL [Slot1-Species] [Slot2-Species] [Slot3-Species] [Slot3-Species] [Slot4-Species] [Slot5-Species]

 e.g.
  SET ALL NEO GPY GPY BLK COR

Species:
 NEO:Neon Tetra
 GPY:Guppy
 EBI:Ebi-fry (drawn as a guppy strain)
 PUF:Green Puffer
 PLA:Platy
 PAN:Striped Panchax
 NOT:Nothobranchius
 LOA:Clown Loach
 CLO:Ocellaris Clown
 BET:Betta
 GOU:Blue Gourami
 RND:random (any of the above)

Stocking (16 fish, dealt at boot, never the same kind twice):
 Slot1:3  Slot2:3  Slot3:2  Slot4:2  Slot5:1
 Fixed:5 neons, the school at the back

Optional visitors (summoned manually)
 VIS        call a random one now
 VIS SEA    the seahorse
 VIS OCT    the octopus
 VIS JEL    the jellyfish
 VIS OFF    send the current one away

Aquascape:
 VIEW AUTO      rotate between planted tank and betta every 30 seconds
 VIEW PLANTED   well-lit planted freshwater tank
 VIEW PRISM     dark driftwood tank for the beam-splitter
 VIEW BETTA     single betta on a black screen
 VIEW CLOCK     selected clock face (Wi-Fi firmware)
 VIEW GLASS     preview the transparent clock (Wi-Fi firmware)
 VIEW WEATHER   local weather (Wi-Fi firmware)
 VIEW           show current view
 VIB            vibration input, idle level and knock count since boot
 SCHEDULE       show daily screen times and current state (Wi-Fi firmware)
 SCHEDULE ON 08:00 23:00  set daily on and off times, or SCHEDULE OFF to disable
)", stdout);
}

#if CONFIG_AQUARIUM_NETWORK
static bool parseMinute(const char* text, uint16_t& result) {
  if (std::strlen(text) != 5 || text[2] != ':') return false;
  for (int i : {0, 1, 3, 4}) if (text[i] < '0' || text[i] > '9') return false;
  const int hour = 10 * (text[0] - '0') + text[1] - '0';
  const int minute = 10 * (text[3] - '0') + text[4] - '0';
  if (hour >= 24 || minute >= 60) return false;
  result = hour * 60 + minute;
  return true;
}

static void scheduleCommand(int count, char** args) {
  const auto network = aquariumNetworkSnapshot();
  auto schedule = network.schedule;
  if (count != 1) {
    const bool disable = !strcasecmp(args[1], "OFF");
    const bool enable = !strcasecmp(args[1], "ON");
    const bool times = count == 4 && parseMinute(args[2], schedule.on) &&
                       parseMinute(args[3], schedule.off) && validSchedule(schedule);
    if (!(disable && count == 2) && !((disable || enable) && times)) {
      std::puts("ERROR: SCHEDULE ON HH:MM HH:MM or SCHEDULE OFF");
      return;
    }
    schedule.enabled = enable;
    if (!savePowerSchedule(schedule)) {
      std::puts("ERROR: could not save schedule");
      return;
    }
  }
  const auto now = std::time(nullptr);
  const int local = now >= firstValidTime ? int((now + network.location.utcMinutes * 60) % 86400) : 0;
  std::printf("SCHEDULE %s %02d:%02d %02d:%02d LOCAL %02d:%02d:%02d %s\n",
              schedule.enabled ? "ON" : "OFF", schedule.on / 60, schedule.on % 60,
              schedule.off / 60, schedule.off % 60, local / 3600, local / 60 % 60, local % 60,
              now < firstValidTime ? "UNSYNCED" :
              screenAwake(schedule, now, network.location.utcMinutes, network.pairingCode >= 0) ? "AWAKE" : "ASLEEP");
}
#endif

#if FB_DUMP
// REC <n>: the next n frames go out over serial as they are drawn, and the
// tank steps a fixed 1/23 s per frame while it does - sending a frame takes
// far longer than drawing one, so played back at 23 fps it moves as it does
// on the panel.
static int recLeft = 0;
static const float REC_DT = 1.0f / 23.0f;
#endif

static void runCommand(char* line) {
  char* tok[8];
  int n = 0;
  for (char* t = strtok(line, " \t\r"); t && n < 8; t = strtok(nullptr, " \t\r")) tok[n++] = t;
  if (n == 0) return;
  if (!strcasecmp(tok[0], "VIB") && n == 1) {
    reportVibration(true);
  } else if (!strcasecmp(tok[0], "SET")) {
    if (n >= 2 && !strcasecmp(tok[1], "ALL")) {
      if (n != 2 + N_PLACES) {
        std::printf("ERROR: SET ALL needs %d codes, got %d\n", N_PLACES, n - 2);
        return;
      }
      uint8_t v[N_PLACES];
      for (int p = 0; p < N_PLACES; p++) {
        int c = fishCodeParse(tok[2 + p]);
        if (c < 0) { std::printf("ERROR: unknown code '%s' (HELP)\n", tok[2 + p]); return; }
        v[p] = (uint8_t)c;
      }
      memcpy(gForce, v, N_PLACES);
    } else {
      if (n != 3) { std::puts("ERROR: SET <1-5> <CODE>"); return; }
      int p = atoi(tok[1]);
      if (p < 1 || p > N_PLACES) { std::puts("ERROR: place must be 1-5"); return; }
      int c = fishCodeParse(tok[2]);
      if (c < 0) { std::printf("ERROR: unknown code '%s' (HELP)\n", tok[2]); return; }
      gForce[p - 1] = (uint8_t)c;
    }
    if (!savePlaces()) return;
    std::puts("SET OK, REBOOT NOW...");
    std::fflush(stdout);
    vTaskDelay(pdMS_TO_TICKS(200));
    esp_restart();
  } else if (!strcasecmp(tok[0], "RESET") || !strcasecmp(tok[0], "CLEAR")) {
    for (int p = 0; p < N_PLACES; p++) gForce[p] = FC_RND;
    if (!savePlaces()) return;
    std::puts("RESET OK, REBOOT NOW...");
    std::fflush(stdout);
    vTaskDelay(pdMS_TO_TICKS(200));
    esp_restart();
  } else if (!strcasecmp(tok[0], "VIEW")) {
    const uint64_t nowMs = monotonicMs();
    if (n == 2) {
      if (!strcasecmp(tok[1], "PLANTED")) mode = DisplayMode::Planted;
      else if (!strcasecmp(tok[1], "PRISM")) mode = DisplayMode::Prism;
      else if (!strcasecmp(tok[1], "BETTA")) mode = DisplayMode::Betta;
#if CONFIG_AQUARIUM_NETWORK
      else if (!strcasecmp(tok[1], "CLOCK") || !strcasecmp(tok[1], "GLASS")) mode = DisplayMode::Clock;
      else if (!strcasecmp(tok[1], "WEATHER")) mode = DisplayMode::Weather;
#endif
      else if (!strcasecmp(tok[1], "AUTO")) mode = DisplayMode::Auto;
      else { std::puts("ERROR: unknown view (HELP)"); return; }
#if CONFIG_AQUARIUM_NETWORK
      previewGlass = !strcasecmp(tok[1], "GLASS");
#endif
      // A knock received under the old mode must not affect the new mode.
      reportVibration();
      modeSinceMs = nowMs;
    } else if (n != 1) {
      std::puts("ERROR: VIEW accepts one mode (HELP)");
      return;
    }
    if (mode == DisplayMode::Auto) std::fputs("VIEW AUTO -> ", stdout);
    else std::fputs("VIEW ", stdout);
#if CONFIG_AQUARIUM_NETWORK
    std::puts(previewGlass ? "GLASS" : viewName(sceneAt(aquariumNetworkSnapshot().playlist, mode, nowMs - modeSinceMs).view));
#else
    std::puts(viewName(sceneAt(mode, nowMs - modeSinceMs)));
#endif
#if CONFIG_AQUARIUM_NETWORK
  } else if (!strcasecmp(tok[0], "SCHEDULE")) {
    scheduleCommand(n, tok);
  } else if (!strcasecmp(tok[0], "WIFI") && n == 2 && !strcasecmp(tok[1], "SCAN")) {
    std::puts(requestAquariumWifiScan() ? "WIFI SCAN STARTED" : "WIFI SCAN UNAVAILABLE");
#endif
  } else if (!strcasecmp(tok[0], "VIS")) {
    if (n >= 2 && !strcasecmp(tok[1], "OFF")) visitorsSummon(-1);
    else if (n >= 2 && (!strcasecmp(tok[1], "OCT") || !strcasecmp(tok[1], "OCTOPUS"))) visitorsSummon(2);
    else if (n >= 2 && (!strcasecmp(tok[1], "JEL") || !strcasecmp(tok[1], "JELLY")
                        || !strcasecmp(tok[1], "JELLYFISH"))) visitorsSummon(3);
    else if (n >= 2 && (!strcasecmp(tok[1], "SEA") || !strcasecmp(tok[1], "SEAHORSE"))) visitorsSummon(1);
    else visitorsSummon(0);
    std::printf("VISITOR %s st=%d\n", visitorName(), visitorState());
  } else if (!strcasecmp(tok[0], "SHOW")) {
    showPlaces();
    // the visitors are not part of the stocking, so they get their own line
    std::printf("VISITOR %s st=%d wait=%.1f\n",
                  visitorName(), visitorState(), visitorWait());
  } else if (!strcasecmp(tok[0], "HELP")) {
    showHelp();
#if FB_DUMP
  } else if (!strcasecmp(tok[0], "DUMP")) {
    // the frame last sent, in panel byte order (FB always is)
    xSemaphoreTake(semDone, portMAX_DELAY);
    std::fputs("FBDUMP\n", stdout);
    std::fwrite(FB, sizeof(uint16_t), FB_W * FB_H, stdout);
    std::fflush(stdout);
    xSemaphoreGive(semDone);
  } else if (!strcasecmp(tok[0], "REC")) {
    recLeft = (n >= 2) ? atoi(tok[1]) : 690;
    std::printf("REC %d\n", recLeft);
  } else if (!strcasecmp(tok[0], "BENCH")) {
    // the same frame drawn 30 times over, for comparing drawing changes
    // without the tank's own variation in the way
    xSemaphoreTake(semDone, portMAX_DELAY);
    tSeg[0] = tSeg[1] = tExtra[0] = tExtra[1] = 0; tRestore[0] = 0;
    const uint32_t t0 = micros();
    for (int i = 0; i < 30; i++) renderBand(sim, 0, SCR_H);
    const uint32_t t1 = micros();
    std::printf("BENCH draw %.2f ms (bg %.2f seg %.2f fin %.2f)\n",
                  (t1 - t0) / 30000.0f, tRestore[0] / 30000.0f,
                  (tSeg[0] + tSeg[1]) / 30000.0f, (tExtra[0] + tExtra[1]) / 30000.0f);
    xSemaphoreGive(semDone);
#endif
  } else if (!strcasecmp(tok[0], "REBOOT")) {
    std::puts("rebooting");
    std::fflush(stdout);
    esp_restart();
  } else {
    std::printf("ERROR: unknown command '%s' (HELP)\n", tok[0]);
  }
}

static void pollConsole() {
  static char buf[96];
  static int len = 0;
  char ch;
  while (uart_read_bytes(UART_NUM_0, &ch, 1, 0) == 1) {
    if (ch == '\n' || ch == '\r') {
      if (len) { buf[len] = 0; runCommand(buf); len = 0; }
    } else if (len < (int)sizeof(buf) - 1) {
      buf[len++] = ch;
    }
  }
}

// On an ebi-fry boot the tank says so, once, as it comes up: the screen goes
// black with a title card for a few seconds, then the tank fades in. The text
// is drawn straight into the frame buffer through a sprite that wraps it,
// after each band has been byte-swapped for the panel - the sprite keeps its
// pixels in that same order.
static LGFX_Sprite secretText;
static float secretT = -1.0f;                  // seconds shown so far; <0: none
static const float SECRET_HOLD = 2.0f;         // the card
static const float SECRET_FADE = 0.5f;         // then the tank comes up out of black

// the fade back in from black
static void fadeSecret(int y0, int y1) {
  if (secretT < SECRET_HOLD) return;
  const int keep = (int)(32.0f * (secretT - SECRET_HOLD) / SECRET_FADE);
  if (keep >= 32) return;
  uint16_t* p = FB + (size_t)y0 * FB_W;
  for (size_t i = 0, n = (size_t)(y1 - y0) * FB_W; i < n; i++)
    p[i] = sw16(blend565(0, sw16(p[i]), keep));
}

// then the black card and its two lines, straight into FB through a sprite
// that keeps panel byte order, as FB does
static void drawSecret(int y0, int y1) {
  if (secretT >= SECRET_HOLD) return;
  secretText.setClipRect(0, y0, FB_W, y1 - y0);
  secretText.fillRect(0, y0, FB_W, y1 - y0, TFT_BLACK);
  secretText.setTextDatum(middle_center);
  // anti-aliased fonts, at their own sizes - a scaled-up bitmap font is all
  // stair-steps
  secretText.setTextColor(TFT_WHITE, TFT_BLACK);
  secretText.setTextSize(1);
  secretText.setFont(&fonts::DejaVu24);
  secretText.drawString("Secrets Appeared", FB_W / 2, FB_H / 2 - 36);
  secretText.setFont(&fonts::DejaVu56);
  const int w = secretText.textWidth("EBI-FRY");
  if (w > FB_W - 16) secretText.setTextSize((float)(FB_W - 16) / w);
  secretText.drawString("EBI-FRY", FB_W / 2, FB_H / 2 + 20);
  secretText.setTextSize(1);
  secretText.clearClipRect();
}

// There is no tap input on this build, so the tank startles itself now and
// then to keep the dart / turn / flare behaviour visible.
static float autoTap = 20.0f;

// The frame goes out in bands. The SPI peripheral only starts a transfer
// asynchronously when it fits one hardware descriptor run (32KB); a larger one
// falls back to a blocking chunk loop. 240x48x2 = 23040 B stays under that.
static const int BANDS = 5;
#if CONFIG_AQUARIUM_NETWORK
static constexpr int dmaRows = 24;
DMA_ATTR static uint16_t dmaBand[dmaRows * FB_W];
#endif

// ---------------------------------------------------------------------------
// Send the composed frame in bands on the second core. The simulation can
// advance while a band is on the wire, and the renderer can restore a band's
// background as soon as the transfer no longer reads those rows.
// ---------------------------------------------------------------------------

static void pusher(void*) {
  for (;;) {
    xSemaphoreTake(semFrame, portMAX_DELAY);
    tft.startWrite();
    for (int b = 0; b < BANDS; b++) {
      const int y0 = b * SCR_H / BANDS;
      const int y1 = (b + 1) * SCR_H / BANDS;
#if CONFIG_AQUARIUM_NETWORK
      // LovyanGFX's SPI DMA reads internal memory while the frame lives in PSRAM.
      for (int y = y0; y < y1; y += dmaRows) {
        const int rows = std::min(dmaRows, y1 - y);
        std::memcpy(dmaBand, FB + (size_t)y * FB_W, rows * FB_W * sizeof(uint16_t));
        tft.pushImageDMA(0, y, FB_W, rows, reinterpret_cast<lgfx::swap565_t*>(dmaBand));
        while (tft.dmaBusy()) vTaskDelay(1);
      }
#else
      tft.pushImageDMA(0, y0, FB_W, y1 - y0,
                       (lgfx::swap565_t*)(FB + (size_t)y0 * FB_W));
      while (tft.dmaBusy()) vTaskDelay(1);
#endif
      xSemaphoreGive(semBand);                 // these rows are free again
    }
    tft.endWrite();
    xSemaphoreGive(semDone);
  }
}

// A 25.4 mm cube may need up to 10 pixels of masking on a 27.72 mm panel.
static void maskBorder(int inset) {
  if (!inset) return;
  const size_t rowBytes = (size_t)FB_W * sizeof(uint16_t);
  for (int y = 0; y < inset; y++)
    memset(FB + (size_t)y * FB_W, 0, rowBytes);
  for (int y = FB_H - inset; y < FB_H; y++)
    memset(FB + (size_t)y * FB_W, 0, rowBytes);
  const size_t sideBytes = (size_t)inset * sizeof(uint16_t);
  for (int y = inset; y < FB_H - inset; y++) {
    uint16_t* r = FB + (size_t)y * FB_W;
    memset(r, 0, sideBytes);
    memset(r + FB_W - inset, 0, sideBytes);
  }
}

static void setup() {
  ESP_ERROR_CHECK(uart_driver_install(UART_NUM_0, 512, 0, 0, nullptr, 0));
  const esp_err_t nvs = nvs_flash_init();
  if (nvs != ESP_OK) std::printf("Stocking storage unavailable: %s\n", esp_err_to_name(nvs));
  std::puts("\nAquarium Espresso / ESP32-S3 + ST7789");

  fastMathInit();

  const bool artRam = allocArtRam();
  std::printf("sprite RAM: %s\n", artRam ? "ok" : "flash fallback");

  tft.init();
  tft.setRotation(CONFIG_AQUARIUM_TFT_ROTATION);
  tft.setColorDepth(16);
  tft.fillScreen(0);
#if CONFIG_AQUARIUM_TFT_BL >= 0
  const auto backlight = static_cast<gpio_num_t>(CONFIG_AQUARIUM_TFT_BL);
  ESP_ERROR_CHECK(gpio_set_direction(backlight, GPIO_MODE_OUTPUT));
  ESP_ERROR_CHECK(gpio_set_level(backlight, 1));
#endif

#if CONFIG_AQUARIUM_NETWORK
  FB = static_cast<uint16_t*>(heap_caps_calloc(FB_W * FB_H, sizeof(*FB), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  ESP_ERROR_CHECK(FB ? ESP_OK : ESP_ERR_NO_MEM);
#endif
  std::printf("framebuffer %ux%u (%u B), free internal %u\n",
                FB_W, FB_H, (unsigned)((size_t)FB_W * FB_H * sizeof(uint16_t)),
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));

  std::puts("VIEW AUTO -> PLANTED");

  bubblesInit();
  crittersInit();              // the shrimp and the crab, on the bed
  visitorsInit(false);         // Marine visitors only appear on a console request.

  uint32_t t0 = millis();
  if (!buildRigs()) {
    std::puts("FATAL: sprite bake failed");
    while (true) vTaskDelay(pdMS_TO_TICKS(1000));
  }
  std::printf("sprites baked in %lu ms\n", (unsigned long)(millis() - t0));

  loadPlaces();
  startVibrationSensor();
  makeSim(sim);
  if (sim.ebiDay) {
    secretText.setColorDepth(16);
    secretText.setBuffer(FB, FB_W, FB_H, 16);
    secretT = 0.0f;
  }

  semFrame = xSemaphoreCreateBinary();
  semDone = xSemaphoreCreateBinary();
  semBand = xSemaphoreCreateCounting(BANDS, BANDS);
  ESP_ERROR_CHECK(semFrame && semDone && semBand ? ESP_OK : ESP_ERR_NO_MEM);
  xSemaphoreGive(semDone);                   // FB starts out free
  const auto created = xTaskCreatePinnedToCore(pusher, "push", 4096, nullptr, 2, nullptr, 1);
  ESP_ERROR_CHECK(created == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
  modeSinceMs = monotonicMs();

  std::printf("free heap %u B, drawing on core %d\n",
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                xPortGetCoreID());
#if CONFIG_AQUARIUM_NETWORK
  startAquariumNetwork();
#endif
}

#if CONFIG_AQUARIUM_NETWORK
static void setScreenPower(bool awake) {
  // The pusher owns the SPI bus until the final DMA transfer has completed.
  xSemaphoreTake(semDone, portMAX_DELAY);
  // With a permanently lit BLK pin keep driving black pixels during standby.
  if (!awake) tft.fillScreen(0);
#if CONFIG_AQUARIUM_TFT_BL >= 0
  if (!awake) {
    ESP_ERROR_CHECK(gpio_set_level(static_cast<gpio_num_t>(CONFIG_AQUARIUM_TFT_BL), 0));
    tft.sleep();
    vTaskDelay(pdMS_TO_TICKS(120));
  } else {
    tft.wakeup();
    vTaskDelay(pdMS_TO_TICKS(120));
    ESP_ERROR_CHECK(gpio_set_level(static_cast<gpio_num_t>(CONFIG_AQUARIUM_TFT_BL), 1));
  }
#endif
  xSemaphoreGive(semDone);
  std::puts(awake ? "SCREEN AWAKE" : "SCREEN ASLEEP");
}
#endif

static void loop() {
  static uint32_t last = micros();
  static uint32_t fpsT = millis();
  static int frames = 0;
  static int lastBettaFrame = -1;

  uint32_t now = micros();
  const uint64_t nowMs = monotonicMs();
  const bool knocked = reportVibration();
#if CONFIG_AQUARIUM_NETWORK
  static uint32_t playlistRevision = 0;
  static uint32_t viewRevision = 0;
  auto network = aquariumNetworkSnapshot();
  const bool viewChanged = network.viewRevision != viewRevision;
  if (viewChanged) {
    previewGlass = false;
    viewRevision = network.viewRevision;
    mode = network.requestedView;
    modeSinceMs = nowMs;
  }
  if (network.playlistRevision != playlistRevision) {
    playlistRevision = network.playlistRevision;
    if (mode == DisplayMode::Auto) modeSinceMs = nowMs;
  }
  static uint8_t lastFace = 0;
  if (network.display.face != lastFace) {
    lastFace = network.display.face;
    previewGlass = false;
  }
  static DisplayMode lastCard = DisplayMode::Auto;
  static bool awake = true;
  const bool requested = !network.schedule.enabled ||
      screenAwake(network.schedule, std::time(nullptr), network.location.utcMinutes, network.pairingCode >= 0);
  if (requested != awake) {
    setScreenPower(requested);
    awake = requested;
    lastBettaFrame = -1;
    lastCard = DisplayMode::Auto;
  }
  if (!awake) {
    pollConsole();
    vTaskDelay(pdMS_TO_TICKS(200));
    return;
  }
  if (knocked && !viewChanged && network.pairingCode < 0) switchOnKnock(network.playlist, nowMs);
  if (previewGlass) network.display.face = static_cast<uint8_t>(ClockFace::Glass);
  const auto scene = sceneAt(network.playlist, mode, nowMs - modeSinceMs);
  const DisplayMode view = scene.view;
  const uint64_t clipElapsedMs = scene.elapsedMs;
  const bool card = network.pairingCode >= 0 || view == DisplayMode::Clock || view == DisplayMode::Weather;
  static int32_t lastPin = -1;
  const int inset = network.display.inset;
  const bool clock = view == DisplayMode::Clock && network.pairingCode < 0;
  const uint64_t cardTick = nowMs / (clock ? 80 : 1000);
  static uint64_t lastCardTick = 0;
  static int lastInset = -1;
  const bool resized = lastInset != inset;
  lastInset = inset;
  if (card && !resized && lastCard == view && lastPin == network.pairingCode && lastCardTick == cardTick) {
    pollConsole();
    vTaskDelay(1);
    return;
  }
  lastCard = card ? view : DisplayMode::Auto;
  lastPin = network.pairingCode;
  lastCardTick = cardTick;
#else
  constexpr Playlist manualScenes{3, {{DisplayMode::Planted, 30}, {DisplayMode::Betta, 30},
                                      {DisplayMode::Prism, 30}}};
  if (knocked) switchOnKnock(manualScenes, nowMs);
  constexpr int inset = 2;
  constexpr bool resized = false;
  const uint64_t elapsedMs = nowMs - modeSinceMs;
  const DisplayMode view = sceneAt(mode, elapsedMs);
  const uint64_t clipElapsedMs = mode == DisplayMode::Auto ? elapsedMs % sceneDurationMs : elapsedMs;
  const bool card = false;
#endif
  const bool singleBetta = !card && view == DisplayMode::Betta;
  const bool aquascape = !card && !singleBetta;
  const int bettaFrame = singleBetta ? bettaFrameAt(clipElapsedMs) : -1;
  if (singleBetta && !resized && bettaFrame == lastBettaFrame) {
    // Hold the current frame until the clip clock advances. Sending the same
    // image twice would occupy the bus when the next image becomes due.
    pollConsole();
    vTaskDelay(1);
    return;
  }
  lastBettaFrame = bettaFrame;
  float dt = (now - last) / 1000000.0f;
  last = now;
  // C3 build: capped at 1/15 s rather than the S3's 1/30. The cap is what
  // keeps a stall from throwing the tank forward; at 1/30 it also turned the
  // C3's ~20 fps into slow motion (the fish swam at two thirds of their speed).
  if (dt > 1.0f / 15) dt = 1.0f / 15;
#if FB_DUMP
  if (recLeft > 0) dt = REC_DT;
#endif

  if (aquascape) autoTap -= dt;
  if (aquascape && autoTap <= 0) {
    autoTap = 35.0f + (float)esp_random() / 4294967296.0f * 20.0f;
    float tx = 20 + (float)esp_random() / 4294967296.0f * 200.0f;
    float ty = VIEW::y0 + (float)esp_random() / 4294967296.0f * (VIEW::y1 - VIEW::y0);
    tapWater(sim, tx, ty);
  }

  static uint32_t accDraw = 0, accWait = 0, accStep = 0;

  if (aquascape) {
    setAquascapeView(view == DisplayMode::Planted ? AquascapeView::Planted : AquascapeView::Prism);
    beginAquascapeFrame(static_cast<uint32_t>(nowMs));
  }

  // The pusher still has the previous frame on the wire. Each band's rows
  // are free once that band has gone, and the backdrop and the bubbles go
  // back into them then; nothing else may touch FB before the whole frame
  // is out.
  uint32_t m0 = micros();
  for (int b = 0; b < BANDS; b++) {
    xSemaphoreTake(semBand, portMAX_DELAY);
    const int y0 = b * SCR_H / BANDS;
    const int y1 = (b + 1) * SCR_H / BANDS;
    if (!aquascape) {
      std::memset(FB + static_cast<size_t>(y0) * FB_W, 0,
                  static_cast<size_t>(y1 - y0) * FB_W * sizeof(uint16_t));
    } else {
      renderBack(y0, y1);
    }
  }
  xSemaphoreTake(semDone, portMAX_DELAY);
  uint32_t m1 = micros();

#if CONFIG_AQUARIUM_NETWORK
  if (card) {
    // Continue the clock cycle across short visits without retiming the fish.
    drawNetworkScreen(view, network, scene.previousVisitsMs + clipElapsedMs);
  } else
#endif
  if (singleBetta) {
    drawBettaFrame(bettaFrame);
  } else {
    // Paint animals from the back of the tank to the front.
    crittersDraw();
    visitorsDraw();
    renderBand(sim, 0, SCR_H, false);
  }
  uint32_t m2 = micros();
  if (aquascape && secretT >= 0.0f) {
    fadeSecret(0, SCR_H);
    drawSecret(0, SCR_H);
  }
  maskBorder(inset);
  uint32_t m3 = micros();
#if FB_DUMP
  if (recLeft > 0) {                          // the frame as it goes to the panel
    std::fputs("FBDUMP\n", stdout);
    std::fwrite(FB, sizeof(uint16_t), FB_W * FB_H, stdout);
    if (--recLeft == 0) std::fflush(stdout);
  }
#endif
  xSemaphoreGive(semFrame);

  // ... and while it goes out, the next frame's simulation
  pollConsole();
  if (aquascape && secretT >= 0.0f) {
    secretT += dt;
    if (secretT > SECRET_HOLD + SECRET_FADE) secretT = -1.0f;
  }
  bubblesStep(dt);
  if (aquascape) {
    crittersStep(dt);
    visitorsStep(dt);
    stepSim(sim, dt);
  }
  uint32_t m4 = micros();
  accWait += m1 - m0;
  accDraw += m2 - m1;
  accStep += m4 - m3;

  frames++;
  // The 5-second timing line. Off in normal use: it only gets in the way of
  // the console.
  if (PERF_LOG && millis() - fpsT >= 5000) {
    uint32_t el = millis() - fpsT;
    // step: simulation | back: backdrop + bubbles as the bands come free,
    // plus any wait for the last one | draw: the fish (seg: bodies, fin:
    // fins, eyes and glow)
    std::printf("%.1f fps step %.2f back %.2f (bg %.2f) draw %.2f (seg %.2f fin %.2f)\n",
                  frames * 1000.0f / el,
                  accStep / 1000.0f / frames,
                  accWait / 1000.0f / frames,
                  (tRestore[0] + tRestore[1]) / 1000.0f / frames,
                  accDraw / 1000.0f / frames,
                  (tSeg[0] + tSeg[1]) / 1000.0f / frames,
                  (tExtra[0] + tExtra[1]) / 1000.0f / frames);
    tRestore[0] = tRestore[1] = 0;
    tSeg[0] = tSeg[1] = tExtra[0] = tExtra[1] = 0;
    fpsT = millis();
    frames = 0;
    accDraw = accWait = accStep = 0;
  }
}

extern "C" void app_main() {
  setup();
  for (;;) loop();
}
