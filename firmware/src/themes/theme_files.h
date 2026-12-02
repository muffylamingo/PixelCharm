// Where a theme's files live on the LittleFS disk, and adding or removing a theme in /themes/index.json.
// ThemeCatalog reads index.json; this is the part that writes it (uploads and DELETE from the phone).
//
//   /themes/index.json            the list of picture themes, in menu order
//   /themes/<id>.jpg or .gif      the picture
//   /themes/thumbs/<id>.jpg       its 64x64 menu thumbnail
#pragma once
#include <ArduinoJson.h>
#include <LittleFS.h>

namespace themeFiles {

constexpr const char* INDEX = "/themes/index.json";
constexpr const char* THUMBS = "/themes/thumbs";

inline String picturePath(const String& id, bool gif) { return "/themes/" + id + (gif ? ".gif" : ".jpg"); }
inline String thumbnailPath(const String& id) { return String(THUMBS) + "/" + id + ".jpg"; }

// Replaces `target` with `source`. LittleFS renames over an existing file in one step, so even if the power
// goes off right then, `target` is either the whole old file or the whole new one.
inline bool replace(const String& source, const String& target) {
  if (LittleFS.rename(source, target)) return true;
  LittleFS.remove(target);  // in case this LittleFS version refuses to rename over a file
  return LittleFS.rename(source, target);
}

// Reads index.json; a missing or broken one counts as an empty list
inline void readIndex(JsonDocument& index) {
  File file = LittleFS.open(INDEX);
  if (!file || deserializeJson(index, file)) index.clear();
  if (!index["version"].is<int>()) index["version"] = 1;
  if (!index["themes"].is<JsonArray>()) index["themes"].to<JsonArray>();
}

// Writes index.json the same way an upload is written: to a temporary file first, then renamed
inline bool writeIndex(const JsonDocument& index) {
  const String temporary = String(INDEX) + ".tmp";
  File file = LittleFS.open(temporary, "w");
  if (!file) return false;
  bool ok = serializeJsonPretty(index, file) > 0;
  file.close();
  return ok && replace(temporary, INDEX);
}

// Takes the theme with this id out of the list. True if it was there.
inline bool removeEntry(JsonDocument& index, const String& id) {
  JsonArray themes = index["themes"];
  for (size_t i = 0; i < themes.size(); i++) {
    String file = themes[i]["file"] | "";
    if (file == picturePath(id, false) || file == picturePath(id, true)) {
      themes.remove(i);
      return true;
    }
  }
  return false;
}

// A picture that was just uploaded: added at the end of the menu, or kept in its place if the id was already there
inline bool addPicture(const String& id, const String& name, bool gif) {
  JsonDocument index;
  readIndex(index);
  JsonArray themes = index["themes"];
  JsonObject entry;
  for (JsonObject existing : themes) {
    String file = existing["file"] | "";
    if (file == picturePath(id, false) || file == picturePath(id, true)) entry = existing;
  }
  if (entry.isNull()) entry = themes.add<JsonObject>();
  // Was it a GIF before and now a JPEG (or the other way round)? The old file is no longer listed: remove it
  LittleFS.remove(picturePath(id, !gif));
  entry["name"] = name;
  entry["type"] = gif ? "gif" : "image";
  entry["file"] = picturePath(id, gif);
  entry["thumb"] = thumbnailPath(id);
  return writeIndex(index);
}

// DELETE from the phone: out of the list first, then the files. False if there was no such theme.
inline bool removePicture(const String& id) {
  JsonDocument index;
  readIndex(index);
  if (!removeEntry(index, id)) return false;
  writeIndex(index);
  LittleFS.remove(picturePath(id, false));
  LittleFS.remove(picturePath(id, true));
  LittleFS.remove(thumbnailPath(id));
  return true;
}

}  // namespace themeFiles
