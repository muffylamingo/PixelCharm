// The list of every theme the device can show: the built-in face and d20 first, then the pictures and GIFs
// listed in /themes/index.json on the LittleFS disk. Uploads and DELETE from the phone change that file
// (theme_files.h), and then the App calls reloadPictures().
#pragma once
#include <ArduinoJson.h>
#include <LittleFS.h>

#include <memory>
#include <vector>

#include "dice.h"
#include "face.h"
#include "picture.h"
#include "theme_files.h"

class ThemeCatalog {
 public:
  static constexpr size_t BUILT_IN = 2;  // face and dice, always first

  void load() {
    themes_.clear();
    themes_.emplace_back(new Face);
    dice_ = new Dice;
    themes_.emplace_back(dice_);
    // false = if there is no disk yet, don't format one: better to see the message below
    mounted_ = LittleFS.begin(false, "/littlefs", 5, "littlefs");
    if (!mounted_) {
      Serial.println("LittleFS acilamadi: once 'Upload Filesystem Image' ile resimleri yukle");
      return;
    }
    loadPictures();
  }

  // After an upload or a DELETE: the face and the die stay, the pictures are read again from index.json.
  // Any theme object handed out before is gone afterwards, so the App must leave() the one on screen first.
  void reloadPictures() {
    themes_.resize(BUILT_IN);
    if (mounted_) loadPictures();
  }

  bool diskReady() const { return mounted_; }

  size_t count() const { return themes_.size(); }
  Theme& operator[](size_t index) { return *themes_[index]; }
  const Theme& operator[](size_t index) const { return *themes_[index]; }

  // Where the theme with this id is in the list, or -1 if there is none
  int indexOf(const String& id) const {
    for (size_t i = 0; i < themes_.size(); i++) {
      if (themes_[i]->id() == id) return i;
    }
    return -1;
  }

  // Like indexOf, but a theme that is gone (a deleted picture) falls back to the face
  size_t find(const String& id) const {
    int index = indexOf(id);
    return index >= 0 ? index : 0;
  }

  Dice& dice() { return *dice_; }  // for the d20's Serial test commands

 private:
  void loadPictures() {
    File file = LittleFS.open(themeFiles::INDEX);
    if (!file) {
      Serial.printf("%s yok: sadece yuz ve zar var\n", themeFiles::INDEX);
      return;
    }
    // index.json: {"version": 1, "themes": [{"name": "Luffy", "type": "image", "file": "/themes/...", "thumb": "..."}]}
    JsonDocument index;
    DeserializationError error = deserializeJson(index, file);
    if (error) {
      Serial.printf("%s okunamadi: %s\n", themeFiles::INDEX, error.c_str());
      return;
    }
    for (JsonObject entry : index["themes"].as<JsonArray>()) {
      String type = entry["type"] | "";
      String name = entry["name"] | "Resim";
      String path = entry["file"] | "";
      String thumb = entry["thumb"] | "";
      if (!LittleFS.exists(path)) {
        Serial.printf("Tema atlandi, dosya yok: %s\n", path.c_str());
      } else if (type == "image") {
        themes_.emplace_back(new ImageTheme(name, path, thumb));
      } else if (type == "gif") {
        themes_.emplace_back(new GifTheme(name, path, thumb));
      } else {
        Serial.printf("Tema atlandi, bilinmeyen tur: %s\n", type.c_str());
      }
    }
    Serial.printf("Temalar: %u (2 hazir + %u resim). Disk %u / %u KB dolu\n", (unsigned)themes_.size(),
                  (unsigned)(themes_.size() - 2), (unsigned)(LittleFS.usedBytes() / 1024),
                  (unsigned)(LittleFS.totalBytes() / 1024));
  }

  std::vector<std::unique_ptr<Theme>> themes_;
  Dice* dice_ = nullptr;  // also owned by themes_
  bool mounted_ = false;
};
