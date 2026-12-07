// The screens of task 2.9: the pairing code with a countdown, and short messages ("paired", "forgotten"...).
// Only ASCII: the fonts have no Turkish letters.
#pragma once
#include <Arduino.h>

#include "../display/lgfx_config.h"

class PairingScreen {
 public:
  // The six digits for the phone, until `windowMs` is over
  void showCode(uint32_t passkey, uint32_t now, uint32_t windowMs) {
    passkey_ = passkey;
    showingCode_ = true;
    note_ = nullptr;
    startMs_ = now;
    lengthMs_ = windowMs;
  }

  // A line under the code, e.g. after a wrong code (the window stays open)
  void setNote(const char* note) { note_ = note; }

  // Start the countdown again: a phone is asking for the code, give its owner time to type it
  void restartCountdown(uint32_t now, uint32_t windowMs) {
    startMs_ = now;
    lengthMs_ = windowMs;
  }

  // A title and two lines for `ms`, then finished()
  void showMessage(const char* title, const char* line1, const char* line2, uint16_t color, uint32_t now, uint32_t ms) {
    showingCode_ = false;
    title_ = title;
    line1_ = line1;
    line2_ = line2;
    color_ = color;
    startMs_ = now;
    lengthMs_ = ms;
  }

  bool showingCode() const { return showingCode_; }
  bool finished(uint32_t now) const { return now - startMs_ >= lengthMs_; }

  void draw(LGFX_Sprite& canvas, uint32_t now) {
    canvas.fillScreen(TFT_BLACK);
    canvas.setTextDatum(textdatum_t::middle_center);
    if (showingCode_) {
      drawCode(canvas, now);
    } else {
      drawMessage(canvas);
    }
    canvas.setFont(&fonts::Font0);
    canvas.setTextDatum(textdatum_t::top_left);
  }

 private:
  void drawCode(LGFX_Sprite& canvas, uint32_t now) {
    canvas.setFont(&fonts::FreeSansBold12pt7b);
    canvas.setTextColor(lgfx::color565(90, 160, 255));
    canvas.drawString("Eslesme", 120, 30);

    canvas.setFont(&fonts::Font2);
    canvas.setTextColor(TFT_LIGHTGREY);
    canvas.drawString("Telefonda bu kodu gir:", 120, 70);

    // "042 917": split in two like most phones show it, leading zeros kept
    char code[16];  // 7 are used; the rest keeps the compiler sure nothing gets cut
    snprintf(code, sizeof(code), "%03lu %03lu", (unsigned long)(passkey_ / 1000), (unsigned long)(passkey_ % 1000));
    canvas.setFont(&fonts::FreeSansBold24pt7b);
    canvas.setTextColor(TFT_WHITE);
    canvas.drawString(code, 120, 118);

    if (note_ != nullptr) {
      canvas.setFont(&fonts::Font2);
      canvas.setTextColor(TFT_ORANGE);
      canvas.drawString(note_, 120, 160);
    }

    // The time left: a bar that empties and the seconds
    uint32_t elapsed = now - startMs_;
    uint32_t left = elapsed < lengthMs_ ? lengthMs_ - elapsed : 0;
    constexpr int X = 30, Y = 186, W = 180, H = 10;
    canvas.drawRoundRect(X, Y, W, H, 4, TFT_DARKGREY);
    canvas.fillRoundRect(X, Y, W * left / lengthMs_, H, 4, lgfx::color565(90, 160, 255));
    char seconds[40];
    snprintf(seconds, sizeof(seconds), "%lu sn  -  dokun: iptal", (unsigned long)((left + 999) / 1000));
    canvas.setFont(&fonts::Font2);
    canvas.setTextColor(TFT_DARKGREY);
    canvas.drawString(seconds, 120, 214);
  }

  void drawMessage(LGFX_Sprite& canvas) {
    canvas.setFont(&fonts::FreeSansBold12pt7b);
    canvas.setTextColor(color_);
    canvas.drawString(title_, 120, 84);
    canvas.setFont(&fonts::Font2);
    canvas.setTextColor(TFT_LIGHTGREY);
    canvas.drawString(line1_, 120, 132);
    canvas.drawString(line2_, 120, 154);
  }

  bool showingCode_ = false;
  uint32_t passkey_ = 0;
  const char* note_ = nullptr;
  const char* title_ = "";
  const char* line1_ = "";
  const char* line2_ = "";
  uint16_t color_ = TFT_WHITE;
  uint32_t startMs_ = 0;
  uint32_t lengthMs_ = 1;
};
