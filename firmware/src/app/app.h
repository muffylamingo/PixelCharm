// The device's "brain": which state it is in, what each touch does there, and the main loop.
//
//   BOOT ──▶ THEME ◀──▶ MENU ──▶ TEST
//              ▲                   │
//              └───────────────────┘
//   PAIRING: from any of them (A + B held), back to the theme when it's over
//
//   THEME: A short = next theme, A long = menu, B short = the theme's action (roll the die, smile...)
//   MENU:  A short = next square, A long = back to the theme, B short = open the square
//   TEST:  A short = back to the theme, A long = menu
//   Anywhere: A + B held 3 s = pairing window (30 s, code on screen), B alone held 10 s = forget every phone
#pragma once
#include <Arduino.h>

#include "../ble/ble_link.h"
#include "../board_devkit.h"
#include "../display/lgfx_config.h"
#include "../input/button.h"
#include "../themes/catalog.h"
#include "../themes/dice.h"
#include "menu.h"
#include "pairing_screen.h"
#include "remote_control.h"
#include "settings.h"
#include "test_screen.h"

constexpr const char* FIRMWARE_VERSION = "0.2.0-dev";

class App {
 public:
  void begin() {
    Serial.begin(115200);
    // Which board are we on? The real N16R8 board should say 16 MB flash and 8 MB PSRAM
    Serial.printf("Kart: %s %lu MHz, flash %lu MB, PSRAM %lu MB\n", ESP.getChipModel(), (unsigned long)getCpuFrequencyMhz(),
                  (unsigned long)(ESP.getFlashChipSize() >> 20), (unsigned long)(ESP.getPsramSize() >> 20));
    settings_.begin();
    brightness_ = settings_.brightnessLevel() % BRIGHTNESS_STEPS;

    display_.init();
    display_.fillScreen(TFT_BLACK);
    applyBrightness();
    shadeWokwiRows();
    // An invisible 240x240 drawing board in RAM (240 x 240 x 2 bytes = 115,200 bytes). Each frame is drawn here
    // first and then sent to the display in one go, so the display never shows a half-drawn frame.
    canvas_.setColorDepth(16);
    if (!canvas_.createSprite(SCREEN_SIZE, SCREEN_SIZE)) {
      Serial.println("HATA: sprite icin yeterli RAM yok");
      display_.drawString("Sprite icin RAM yetmedi", 8, 8);
      return;
    }
    Serial.printf("Sprite hazir: %lu bayt. Kalan RAM: %lu bayt\n", (unsigned long)canvas_.bufferLength(),
                  (unsigned long)ESP.getFreeHeap());

    // BOOT: the splash stays up while the buttons learn their untouched value and the themes load
    bootStartMs_ = millis();
    drawSplash();
    canvas_.pushSprite(0, 0);
    buttonA_.begin();
    buttonB_.begin();
    if (buttonA_.isTouch()) {
      Serial.printf("Butonlar dokunmatik: A esigi %lu, B esigi %lu\n", (unsigned long)buttonA_.touchThreshold(),
                    (unsigned long)buttonB_.touchThreshold());
    }
    themes_.load();
    if (themes_.diskReady()) FileUpload::removeLeftover();
    current_ = themes_.find(settings_.themeId());
    // Bluetooth starts after the sprite: the sprite needs one big piece of RAM, better taken while it is free
    ble_.begin(FIRMWARE_VERSION);
    Serial.printf("BLE hazir. Kalan RAM: %lu bayt\n", (unsigned long)ESP.getFreeHeap());
    Serial.println("Merhaba PixelCharm! Serial komutlari: a/b = A/B kisa, A = A uzun (menu), t = zar testi,");
    Serial.println("  s = ekran goruntusu, +/- = sonraki atis 20/1, d = dokunma degerleri, m = bellek,");
    Serial.println("  e = eslesme penceresi (A+B 3 sn), f = eslesmeleri sil (B 10 sn)");
    lastFrameMs_ = fpsWindowStartMs_ = millis();
  }

  void loop() {
    uint32_t now = millis();
    float seconds = (now - lastFrameMs_) / 1000.0f;  // time since the previous frame
    lastFrameMs_ = now;

    handleButtons(now);
    handleSerialCommands(now);
    handleBleCommands(now);
    handlePairingEvents(now);
    // A still picture isn't redrawn every frame: when the phone comes or goes, draw it again without the old icon.
    // leave() first: a GIF holds its file and frame memory until then, and enter() takes new ones.
    if (ble_.connectionChanged() && state_ == State::Theme) {
      themes_[current_].leave();
      themes_[current_].enter(canvas_, now);
    }

    // Draw the current state into the canvas...
    switch (state_) {
      case State::Boot:
        if (now - bootStartMs_ >= BOOT_MS) showTheme(current_, now);  // the last theme from NVS
        break;
      case State::Theme:
        themes_[current_].frame(canvas_, now, seconds);
        if (ble_.connected()) drawBluetoothIcon();
        break;
      case State::Menu:
        if (menu_.timedOut(now)) {
          showTheme(current_, now);
        } else {
          menu_.draw(canvas_, BRIGHTNESS_LEVELS[brightness_]);
        }
        break;
      case State::Test:
        test_.draw(canvas_, now, buttonA_, buttonB_, BRIGHTNESS_LEVELS[brightness_], fps_);
        break;
      case State::Pairing:
        if (pairing_.finished(now)) {
          closePairing(now);
        } else {
          pairing_.draw(canvas_, now);
        }
        break;
    }
    // ...then send the finished frame to the display in one go
    canvas_.pushSprite(0, 0);
    updateFps(now);
  }

 private:
  enum class State { Boot, Theme, Menu, Test, Pairing };

  // ---------- Moving between states ----------

  void showTheme(size_t index, uint32_t now) {
    if (state_ == State::Theme) themes_[current_].leave();
    current_ = index;
    state_ = State::Theme;
    Serial.printf("Tema %u/%u: %s\n", (unsigned)(current_ + 1), (unsigned)themes_.count(), themes_[current_].name().c_str());
    themes_[current_].enter(canvas_, now);
    settings_.setThemeId(themes_[current_].id());  // so the device starts with this theme next time
    // Tell the phone, whether the change came from it or from the buttons (docs/protocol.md: ACTIVE_CHANGED)
    ble_.send(protocol::event(protocol::ACTIVE_CHANGED).string(themes_[current_].id().c_str()).bytes());
  }

  // ---------- Bluetooth commands ----------

  // What the Bluetooth task put on the queue: handle it here, in loop(), where touching the themes, the screen
  // and the flash is safe. Everything waiting is taken at once, so a fast upload doesn't pile up.
  void handleBleCommands(uint32_t now) {
    BleLink::Packet packet;
    while (ble_.next(packet)) {
      switch (packet.kind) {
        case BleLink::Kind::Piece: {
          if (!packet.trusted) break;  // BLE refuses these already: a second lock, in case it ever didn't
          std::vector<uint8_t> progress = remote_.piece(packet.data, packet.size);
          if (!progress.empty()) ble_.send(progress);
          break;
        }
        case BleLink::Kind::Disconnected:
          remote_.connectionLost();
          break;
        case BleLink::Kind::Command: {
          if (!packet.trusted) {  // the second lock (see BleLink): no pairing, no command
            Serial.println("BLE komut: eslesmemis baglanti -> NOT_ALLOWED");
            ble_.send(protocol::notPaired(packet.data, packet.size), true);
            break;
          }
          std::vector<uint8_t> command(packet.data, packet.data + packet.size);
          RemoteControl::Outcome outcome = remote_.handle(command, themes_, current_, FIRMWARE_VERSION, ble_.mtu());
          if (outcome.reply.empty()) break;
          Serial.printf("BLE komut: %s (istek %u) -> sonuc %u, %u bayt cevap\n", outcome.name, command[1],
                        outcome.reply[2], (unsigned)outcome.reply.size());
          ble_.send(outcome.reply);  // answer first: drawing a picture takes ~100 ms
          if (outcome.themesChanged) reloadThemes(now);
          if (outcome.showTheme >= 0) showTheme(outcome.showTheme, now);
          break;
        }
      }
    }
  }

  // A theme was uploaded, replaced or deleted: read the list again. The theme objects are new afterwards, so the
  // one on screen is left before and entered again after (a replaced picture shows its new version).
  void reloadThemes(uint32_t now) {
    String activeId = themes_[current_].id();
    if (state_ == State::Theme) themes_[current_].leave();  // a GIF gives its memory back
    themes_.reloadPictures();
    int index = themes_.indexOf(activeId);
    current_ = index >= 0 ? index : 0;
    if (state_ == State::Menu) state_ = State::Theme;  // the menu's squares are out of date: back to the theme
    if (state_ == State::Theme) themes_[current_].enter(canvas_, now);
    Serial.printf("Tema listesi yenilendi: %u tema\n", (unsigned)themes_.count());
    if (index < 0) {
      // The theme on screen was deleted: the face takes over, and the phone hears about it
      settings_.setThemeId(themes_[current_].id());
      ble_.send(protocol::event(protocol::ACTIVE_CHANGED).string(themes_[current_].id().c_str()).bytes());
    }
  }

  // ---------- Pairing (task 2.9) ----------

  // A + B held: let one new phone pair for 30 s, with a fresh random code on the screen
  void openPairing(uint32_t now) {
    if (state_ == State::Boot) return;
    if (state_ == State::Theme) themes_[current_].leave();  // the pairing screen takes over the canvas
    // rollDie() is the d20's fair roll: 1..1000000 with no modulo bias, minus one gives 000000-999999
    uint32_t passkey = rollDie(1000000) - 1;
    ble_.openPairing(passkey);
    pairing_.showCode(passkey, now, PAIRING_WINDOW_MS);
    state_ = State::Pairing;
    Serial.printf("Eslesme penceresi acik (%lu sn), kod %06lu\n", (unsigned long)(PAIRING_WINDOW_MS / 1000),
                  (unsigned long)passkey);
  }

  // The window or the message is over (or a touch cancelled it): back to the theme
  void closePairing(uint32_t now) {
    if (pairing_.showingCode()) Serial.println("Eslesme penceresi kapandi");
    ble_.closePairing();
    showTheme(current_, now);
  }

  // B held 10 s: forget every phone. They still remember the device, so their owners must "forget" it too.
  void forgetPhones(uint32_t now) {
    if (state_ == State::Boot) return;
    if (state_ == State::Theme) themes_[current_].leave();
    ble_.closePairing();
    ble_.forgetAllPhones();
    showMessage("Eslesmeler silindi", "Telefonda da PixelCharm'i", "Bluetooth'tan unut", TFT_ORANGE, now, 4000);
  }

  void showMessage(const char* title, const char* line1, const char* line2, uint16_t color, uint32_t now, uint32_t ms) {
    if (state_ == State::Theme) themes_[current_].leave();
    pairing_.showMessage(title, line1, line2, color, now, ms);
    state_ = State::Pairing;
  }

  // What the Bluetooth task saw happen with pairing
  void handlePairingEvents(uint32_t now) {
    switch (ble_.pairingEvent()) {
      case BleLink::PairingEvent::None:
        break;
      case BleLink::PairingEvent::CodeAsked:
        // Found on the phone: pressing A + B, opening the app and connecting can eat most of the 30 s. Give the
        // typing its own time, so the code doesn't vanish halfway through.
        if (state_ == State::Pairing && pairing_.showingCode()) {
          pairing_.restartCountdown(now, TYPING_WINDOW_MS);
          pairing_.setNote("Telefon baglandi, kodu gir");
        }
        break;
      case BleLink::PairingEvent::Paired:
        Serial.printf("Eslesme tamam: %d telefon kayitli\n", ble_.pairedPhones());
        ble_.closePairing();  // one phone per window
        showMessage("Eslesti!", "Bu telefon artik", "kod sormadan baglanir", TFT_GREEN, now, 2500);
        break;
      case BleLink::PairingEvent::Failed:
        if (state_ == State::Pairing && pairing_.showingCode()) {
          pairing_.setNote("Kod tutmadi, tekrar dene");  // the window stays open
        } else {
          showMessage("Eslesme olmadi", "Telefonda PixelCharm'i unut,", "sonra A + B'ye 3 sn bas", TFT_ORANGE, now, 5000);
        }
        break;
      case BleLink::PairingEvent::Refused:
        showMessage("Yeni telefon?", "Once A + B'ye 3 sn bas,", "sonra ekrandaki kodu gir", lgfx::color565(90, 160, 255),
                    now, 5000);
        break;
    }
  }

  void openMenu(uint32_t now) {
    if (state_ == State::Theme) themes_[current_].leave();  // the menu takes over the canvas
    state_ = State::Menu;
    menu_.open(themes_, current_, now);
  }

  // B in the menu: open whatever square is chosen
  void chooseMenuItem(uint32_t now) {
    switch (menu_.selectedItem()) {
      case Menu::Item::Theme:
        showTheme(menu_.selectedTheme(), now);
        break;
      case Menu::Item::Brightness:  // stay in the menu, so you can press B again until it looks right
        brightness_ = (brightness_ + 1) % BRIGHTNESS_STEPS;
        applyBrightness();
        settings_.setBrightnessLevel(brightness_);
        menu_.refresh(now);
        break;
      case Menu::Item::Test:
        state_ = State::Test;
        break;
    }
  }

  // ---------- Buttons ----------

  void handleButtons(uint32_t now) {
    ButtonEvent a = buttonA_.update(now);
    ButtonEvent b = buttonB_.update(now);
    if (holdAction(now)) return;
    if (a != ButtonEvent::None) pressed('A', a, buttonA_.lastPressMs(), now);
    if (b != ButtonEvent::None) pressed('B', b, buttonB_.lastPressMs(), now);
  }

  void pressed(char button, ButtonEvent event, uint32_t pressMs, uint32_t now) {
    bool isLong = event == ButtonEvent::LongPress;
    Serial.printf("%c %s basis (%lu ms)\n", button, isLong ? "uzun" : "kisa", (unsigned long)pressMs);
    test_.count(button, event, pressMs);
    if (button == 'A') {
      pressA(isLong, now);
    } else if (!isLong) {
      pressB(now);  // B's long presses get their jobs in Faz 2 and 4 (see the button map)
    }
  }

  // Actions that fire while the buttons are still held, without waiting for the release: A + B for 3 s, or B alone
  // for 10 s. A and B held together are never two single presses: from the moment both are down until both are up
  // again, their releases are swallowed, whether 3 s were reached or not. Otherwise letting go of A after an A + B
  // hold would also count as "A long" and open the menu. True while swallowing.
  bool holdAction(uint32_t now) {
    uint32_t heldA = buttonA_.heldMs(now), heldB = buttonB_.heldMs(now);
    if (heldA > 0 && heldB > 0) together_ = true;
    if (holdFired_ || together_) {
      if (!holdFired_ && heldA >= PAIR_HOLD_MS && heldB >= PAIR_HOLD_MS) {
        holdFired_ = true;
        openPairing(now);
      }
      if (heldA == 0 && heldB == 0) holdFired_ = together_ = false;  // this frame's releases are swallowed too
      return true;
    }
    if (heldA == 0 && heldB >= FORGET_HOLD_MS) {
      holdFired_ = true;
      forgetPhones(now);
    }
    return holdFired_;
  }

  void pressA(bool isLong, uint32_t now) {
    switch (state_) {
      case State::Theme:
        if (isLong) {
          openMenu(now);
        } else {
          showTheme((current_ + 1) % themes_.count(), now);
        }
        break;
      case State::Menu:
        if (isLong) {
          showTheme(current_, now);
        } else {
          menu_.next(now);
        }
        break;
      case State::Test:
        if (isLong) {
          openMenu(now);
        } else {
          showTheme(current_, now);
        }
        break;
      case State::Pairing:
        closePairing(now);  // a touch cancels the window or skips the message
        break;
      case State::Boot:
        break;  // still starting up
    }
  }

  void pressB(uint32_t now) {
    if (state_ == State::Theme) themes_[current_].action(now);
    if (state_ == State::Menu) chooseMenuItem(now);
    if (state_ == State::Pairing) closePairing(now);
  }

  // ---------- Serial commands: test from the computer without touching the wires ----------

  // Type one of these letters in the Serial Monitor and press Enter (or let a tools/ script send it)
  void handleSerialCommands(uint32_t now) {
    while (Serial.available() > 0) {
      switch (Serial.read()) {
        case 'a':
          pressed('A', ButtonEvent::ShortPress, 0, now);
          break;
        case 'A':
          pressed('A', ButtonEvent::LongPress, 0, now);
          break;
        case 'b':
          pressed('B', ButtonEvent::ShortPress, 0, now);
          break;
        case 't':
          printFairnessTest(Serial, 10000);
          break;
        case 'e':  // as if A + B were held for 3 s
          openPairing(now);
          break;
        case 'f':  // as if B were held for 10 s
          forgetPhones(now);
          break;
        case 's':
          sendScreenshot();
          break;
        case '+':
          themes_.dice().forceNext(20);
          Serial.println("Test: sonraki atis 20");
          break;
        case '-':
          themes_.dice().forceNext(1);
          Serial.println("Test: sonraki atis 1");
          break;
        case 'm':  // memory and uptime: a long test shows whether memory slowly runs out (a leak)
          Serial.printf("MEM heap %u KB (en az %u KB), PSRAM %u KB, %lu sn\n", (unsigned)(ESP.getFreeHeap() / 1024),
                        (unsigned)(ESP.getMinFreeHeap() / 1024), (unsigned)(ESP.getFreePsram() / 1024),
                        (unsigned long)(millis() / 1000));
          break;
        case 'd':  // touch readings, to tune the touch buttons
          Serial.printf("TOUCH A %lu %lu B %lu %lu\n", (unsigned long)buttonA_.touchValue(),
                        (unsigned long)buttonA_.touchThreshold(), (unsigned long)buttonB_.touchValue(),
                        (unsigned long)buttonB_.touchThreshold());
          break;
      }
    }
  }

  // Sends the last frame to the computer as raw pixels (2 bytes each). tools/screenshot.py turns it into a PNG.
  // At 115200 baud the 115 KB take about 10 seconds; the screen stands still meanwhile.
  void sendScreenshot() {
    Serial.printf("SCREEN %d %d\n", (int)canvas_.width(), (int)canvas_.height());
    Serial.write(static_cast<const uint8_t*>(canvas_.getBuffer()), canvas_.bufferLength());
    Serial.println();
  }

  // ---------- Display helpers ----------

  void drawSplash() {
    canvas_.fillScreen(TFT_BLACK);
    splashFace_.drawIcon(canvas_, 70, 30, 100);  // the face greets you
    canvas_.setFont(&fonts::FreeSansBold12pt7b);
    canvas_.setTextDatum(textdatum_t::middle_center);
    canvas_.setTextColor(TFT_WHITE);
    canvas_.drawString("PixelCharm", 120, 156);
    canvas_.setFont(&fonts::Font2);
    canvas_.setTextColor(TFT_DARKGREY);
    canvas_.drawString(String("v") + FIRMWARE_VERSION, 120, 182);
    if (buttonA_.isTouch()) {
      // The buttons are learning their untouched value right now
      canvas_.setTextColor(TFT_LIGHTGREY);
      canvas_.drawString("Kablolara dokunma...", 120, 214);
    }
    canvas_.setFont(&fonts::Font0);
    canvas_.setTextDatum(textdatum_t::top_left);
  }

  // A small Bluetooth sign in the top right corner while a phone is connected
  void drawBluetoothIcon() {
    constexpr int X = 216, Y = 4;  // a 20x24 badge
    canvas_.fillRoundRect(X, Y, 20, 24, 6, lgfx::color565(40, 110, 230));
    // The Bluetooth rune: a vertical line with two arrow tips on the right and two crossing strokes
    uint16_t white = TFT_WHITE;
    int cx = X + 10, top = Y + 4, bottom = Y + 20;
    canvas_.drawLine(cx, top, cx, bottom, white);
    canvas_.drawLine(cx, top, cx + 4, top + 4, white);
    canvas_.drawLine(cx + 4, top + 4, cx - 4, bottom - 4, white);
    canvas_.drawLine(cx, bottom, cx + 4, bottom - 4, white);
    canvas_.drawLine(cx + 4, bottom - 4, cx - 4, top + 4, white);
  }

  // Only Wokwi's 240x320 display has rows below our 240x240 area: shade them
  void shadeWokwiRows() {
    if (display_.height() <= SCREEN_SIZE) return;
    display_.fillRect(0, SCREEN_SIZE, display_.width(), display_.height() - SCREEN_SIZE, TFT_DARKGREY);
    display_.setTextColor(TFT_LIGHTGREY, TFT_DARKGREY);
    display_.drawString("Wokwi only: outside the 240x240 area", 8, SCREEN_SIZE + 8);
  }

  void applyBrightness() {
    display_.setBrightness(BRIGHTNESS_LEVELS[brightness_] * 255 / 100);  // LovyanGFX takes 0-255
  }

  // Counts the frames sent to the display and works out the FPS once a second
  void updateFps(uint32_t now) {
    framesInWindow_++;
    if (now - fpsWindowStartMs_ < 1000) return;
    fps_ = framesInWindow_ * 1000.0f / (now - fpsWindowStartMs_);
    framesInWindow_ = 0;
    fpsWindowStartMs_ = now;
  }

  // Our real screen is 240x240. Wokwi's ILI9341 is 240x320, so we only use the top 240 rows.
  static constexpr int SCREEN_SIZE = 240;
  static constexpr uint32_t BOOT_MS = 1200;  // how long the splash stays up at least
  // Backlight levels in percent. Wokwi's backlight is wired to 3V3, so there it is only a number.
  static constexpr int BRIGHTNESS_LEVELS[] = {25, 50, 75, 100};
  static constexpr int BRIGHTNESS_STEPS = 4;
  // Pairing (button map in PLAN.md): how long to hold, and how long a new phone may pair
  static constexpr uint32_t PAIR_HOLD_MS = 3000;
  static constexpr uint32_t FORGET_HOLD_MS = 10000;
  static constexpr uint32_t PAIRING_WINDOW_MS = 30000;
  static constexpr uint32_t TYPING_WINDOW_MS = 60000;  // from the moment the phone asks for the code

#ifdef BUTTONS_TOUCH
  // Real board for now: no push buttons yet, so you touch the bare tip of the wire on GPIO 4 or 5 with a finger
  static constexpr ButtonInput BUTTON_INPUT = ButtonInput::Touch;
#else
  static constexpr ButtonInput BUTTON_INPUT = ButtonInput::PullUp;  // Wokwi's push buttons
#endif

  LGFX display_;
  LGFX_Sprite canvas_{&display_};
  Button buttonA_{PIN_BUTTON_A, BUTTON_INPUT};
  Button buttonB_{PIN_BUTTON_B, BUTTON_INPUT};
  Settings settings_;
  ThemeCatalog themes_;
  Face splashFace_;  // only for the splash: the catalog's themes load after it is up
  Menu menu_;
  TestScreen test_;
  PairingScreen pairing_;
  BleLink ble_;
  RemoteControl remote_;

  State state_ = State::Boot;
  size_t current_ = 0;  // the theme on screen (or the one to go back to from the menu)
  int brightness_ = 3;
  uint32_t bootStartMs_ = 0;
  uint32_t lastFrameMs_ = 0;
  uint32_t fpsWindowStartMs_ = 0;
  uint32_t framesInWindow_ = 0;
  float fps_ = 0;
  bool holdFired_ = false;  // a hold action fired: ignore the buttons until both are released
  bool together_ = false;   // A and B were down at the same time: not single presses
};
