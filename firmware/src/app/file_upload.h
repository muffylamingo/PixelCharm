// Receives one file from the phone (docs/protocol.md, "Uploading a theme"), like a delivery of numbered boxes:
//
//   BEGIN  "40 boxes are coming, here is the packing list" (size + CRC32)  -> open /themes/.upload.tmp
//   pieces each box says where it goes (offset). A box out of order ends the delivery right away, and the
//          phone hears it at once (UPLOAD_FAILED) instead of waiting for a PROGRESS that would never come
//   END    check the count and the CRC against the list -> only then rename the file to its real name
//
// Until END has checked everything, the boxes wait in the garage (.upload.tmp): a theme with the same id stays
// untouched, and a half-finished upload never shows up in the menu. Runs in loop(), never in the Bluetooth task.
#pragma once
#include <LittleFS.h>

#include <cstring>
#include <vector>

#include "../ble/protocol.h"
#include "../themes/theme_files.h"

class FileUpload {
 public:
  static constexpr const char* TEMPORARY = "/themes/.upload.tmp";
  static constexpr uint32_t RESERVE = 16 * 1024;      // always leave this much room: LittleFS needs some to work
  static constexpr uint32_t MAX_GIF = 1536 * 1024;    // a GIF is read whole into PSRAM when it comes on screen

  // At start-up: a file left over from an upload that the power cut off
  static void removeLeftover() {
    if (LittleFS.exists(TEMPORARY) && LittleFS.remove(TEMPORARY)) Serial.println("Yukleme: yarim kalmis dosya silindi");
  }

  bool active() const { return active_; }

  protocol::Result begin(uint8_t type, uint32_t size, uint32_t crc, const String& id, const String& name) {
    if (active_) return protocol::BUSY;
    uint32_t total = LittleFS.totalBytes(), used = LittleFS.usedBytes();
    uint32_t free = total > used ? total - used : 0;
    // The temporary file and an old theme with the same id both exist until END, so only free space counts
    if (type == protocol::TYPE_GIF && size > MAX_GIF) return protocol::NO_SPACE;
    if (size + RESERVE > free) return protocol::NO_SPACE;
    file_ = LittleFS.open(TEMPORARY, "w", true);  // true: make the /themes folder if it isn't there yet
    if (!file_) return protocol::STORAGE_ERROR;

    active_ = true;
    type_ = type;
    size_ = size;
    expectedCrc_ = crc;
    id_ = id;
    name_ = name;
    received_ = reported_ = 0;
    crc_ = 0;
    buffered_ = 0;
    strayWarned_ = false;
    startMs_ = millis();
    Serial.printf("Yukleme basladi: %s (tur %u, %lu bayt)\n", id.c_str(), type, (unsigned long)size);
    return protocol::OK;
  }

  // One piece from the Data characteristic: u32 offset + bytes. Returns an event to send (PROGRESS, or
  // UPLOAD_FAILED if this piece ended the upload), or nothing.
  std::vector<uint8_t> piece(const uint8_t* data, size_t size) {
    if (!active_) {
      // Pieces the phone had already sent when the upload failed or was aborted: say it once, not 30 times
      if (!strayWarned_) Serial.println("Yukleme: devam eden yukleme yok, gelen parcalar atiliyor");
      strayWarned_ = true;
      return {};
    }
    protocol::Reader reader(data, size);
    uint32_t offset = reader.u32();
    const uint8_t* bytes = data + 4;
    size_t length = reader.ok() ? size - 4 : 0;
    if (!reader.ok() || offset != received_) {
      // A lost piece (write without response under pressure) shows up here: the next offset doesn't match
      Serial.printf("Yukleme: beklenen konum %lu, gelen %lu\n", (unsigned long)received_, (unsigned long)offset);
      return fail(protocol::OUT_OF_ORDER, "parca sirasi bozuk");
    }
    if (length > size_ - received_) return fail(protocol::SIZE_MISMATCH, "BEGIN'de soylenenden fazla bayt");

    crc_ = protocol::crc32(crc_, bytes, length);
    received_ += length;
    // Collect pieces into 4 KB blocks: the flash is written a block at a time, which is much faster than
    // 240 bytes at a time, and each block is exactly one PROGRESS step
    while (length > 0) {
      size_t room = sizeof(buffer_) - buffered_;
      size_t take = length < room ? length : room;
      memcpy(buffer_ + buffered_, bytes, take);
      buffered_ += take;
      bytes += take;
      length -= take;
      if (buffered_ == sizeof(buffer_) && !flush()) return fail(protocol::STORAGE_ERROR, "flash'a yazilamadi");
    }
    if (received_ == size_ && !flush()) return fail(protocol::STORAGE_ERROR, "flash'a yazilamadi");

    // PROGRESS every 4 KB and at the last byte. Sent after the block is on the flash, so when the phone sees it
    // those bytes are safe and it may send more (it stays at most 8 KB ahead of the last PROGRESS)
    if (received_ / protocol::PROGRESS_STEP > reported_ / protocol::PROGRESS_STEP || received_ == size_) {
      reported_ = received_;
      return protocol::event(protocol::PROGRESS).u32(received_).bytes();
    }
    return {};
  }

  // END: size right? CRC right? Then the temporary file becomes the real one. `themesChanged` is set when a
  // picture or GIF was added or replaced, so the App reads the theme list again.
  protocol::Result end(bool& themesChanged) {
    if (!active_) return protocol::NO_UPLOAD;
    protocol::Result result = protocol::OK;
    if (received_ != size_) result = protocol::SIZE_MISMATCH;
    else if (crc_ != expectedCrc_) result = protocol::CRC_MISMATCH;
    file_.close();
    active_ = false;
    if (result != protocol::OK) {
      LittleFS.remove(TEMPORARY);
      Serial.printf("Yukleme basarisiz: %s, sonuc %u (%lu/%lu bayt). Gecici dosya silindi\n", id_.c_str(), result,
                    (unsigned long)received_, (unsigned long)size_);
      return result;
    }

    bool thumbnail = type_ == protocol::TYPE_THUMBNAIL;
    if (thumbnail) LittleFS.mkdir(themeFiles::THUMBS);  // false if it already exists, that's fine
    String target = thumbnail ? themeFiles::thumbnailPath(id_) : themeFiles::picturePath(id_, type_ == protocol::TYPE_GIF);
    if (!themeFiles::replace(TEMPORARY, target)) {
      LittleFS.remove(TEMPORARY);
      Serial.printf("Yukleme: %s yazilamadi\n", target.c_str());
      return protocol::STORAGE_ERROR;
    }
    if (!thumbnail) {
      if (!themeFiles::addPicture(id_, name_, type_ == protocol::TYPE_GIF)) return protocol::STORAGE_ERROR;
      themesChanged = true;
    }
    uint32_t ms = millis() - startMs_;
    Serial.printf("Yukleme tamam: %s, %lu bayt %lu ms'de (%.1f KB/s), CRC %08lX\n", target.c_str(),
                  (unsigned long)size_, (unsigned long)ms, ms ? size_ / 1.024f / ms : 0.0f, (unsigned long)crc_);
    return protocol::OK;
  }

  // ABORT from the phone, or the connection dropped: forget the upload and its temporary file
  bool abort(const char* why) {
    if (!active_) return false;
    file_.close();
    LittleFS.remove(TEMPORARY);
    active_ = false;
    Serial.printf("Yukleme iptal (%s): %s, %lu/%lu bayt gelmisti. Gecici dosya silindi\n", why, id_.c_str(),
                  (unsigned long)received_, (unsigned long)size_);
    return true;
  }

 private:
  bool flush() {
    bool ok = buffered_ == 0 || file_.write(buffer_, buffered_) == buffered_;
    buffered_ = 0;
    return ok;
  }

  // A piece ended the upload: drop it now and tell the phone why, so it stops sending
  std::vector<uint8_t> fail(protocol::Result result, const char* why) {
    abort(why);  // the pieces still on their way get one line in the log, then are ignored
    return protocol::event(protocol::UPLOAD_FAILED).u8(result).bytes();
  }

  bool active_ = false;
  uint8_t type_ = 0;
  uint32_t size_ = 0, expectedCrc_ = 0;
  String id_, name_;
  File file_;
  uint32_t received_ = 0;  // bytes taken so far (some may still be in buffer_)
  uint32_t reported_ = 0;  // the last PROGRESS sent
  uint32_t crc_ = 0;
  bool strayWarned_ = false;
  uint32_t startMs_ = 0;
  uint8_t buffer_[protocol::PROGRESS_STEP];
  size_t buffered_ = 0;
};
