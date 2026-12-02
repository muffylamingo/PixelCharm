// Answers the phone's commands (docs/protocol.md). It reads the command, looks at the themes, writes uploaded
// files and builds the reply; switching the screen and reloading the theme list are left to the App, which
// owns the screen.
#pragma once
#include <LittleFS.h>

#include <string>
#include <vector>

#include "../ble/protocol.h"
#include "../themes/catalog.h"
#include "../themes/theme_files.h"
#include "file_upload.h"

class RemoteControl {
 public:
  struct Outcome {
    std::vector<uint8_t> reply;   // empty: nothing to send back (a write too short to even have a request id)
    int showTheme = -1;           // 0 or more: the App should switch to this theme
    bool themesChanged = false;   // a theme was added, replaced or deleted: read the list again
    const char* name = "?";       // the command's name, for the Serial log
  };

  // A file piece from the Data characteristic. Returns a PROGRESS event to send, or nothing.
  std::vector<uint8_t> piece(const uint8_t* data, size_t size) { return upload_.piece(data, size); }

  // The phone left: a half-received file is thrown away (docs/protocol.md, "What happens when something goes wrong")
  void connectionLost() { upload_.abort("baglanti koptu"); }

  Outcome handle(const std::vector<uint8_t>& command, const ThemeCatalog& themes, size_t current, const char* firmware,
                 uint16_t mtu) {
    Outcome outcome;
    if (command.size() < 2) return outcome;  // no request id to answer to
    uint8_t opcode = command[0], requestId = command[1];
    protocol::Reader arguments(command.data() + 2, command.size() - 2);

    switch (opcode) {
      case protocol::INFO:
        outcome.name = "INFO";
        outcome.reply = info(requestId, themes, current, firmware);
        break;
      case protocol::LIST:
        outcome.name = "LIST";
        outcome.reply = list(requestId, arguments, themes, mtu);
        break;
      case protocol::SET_ACTIVE:
        outcome.name = "SET_ACTIVE";
        outcome.reply = setActive(requestId, arguments, themes, outcome.showTheme);
        break;
      case protocol::BEGIN:
        outcome.name = "BEGIN";
        outcome.reply = begin(requestId, arguments, mtu);
        break;
      case protocol::END: {
        outcome.name = "END";
        protocol::Result result = arguments.atEnd() ? upload_.end(outcome.themesChanged) : protocol::BAD_REQUEST;
        outcome.reply = protocol::reply(protocol::END, requestId, result).bytes();
        break;
      }
      case protocol::ABORT: {
        outcome.name = "ABORT";
        protocol::Result result = !arguments.atEnd()            ? protocol::BAD_REQUEST
                                  : upload_.abort("telefon ABORT") ? protocol::OK
                                                                   : protocol::NO_UPLOAD;
        outcome.reply = protocol::reply(protocol::ABORT, requestId, result).bytes();
        break;
      }
      case protocol::DELETE:
        outcome.name = "DELETE";
        outcome.reply = remove(requestId, arguments, themes, outcome.themesChanged);
        break;
      default:
        outcome.reply = protocol::reply(opcode, requestId, protocol::UNKNOWN_COMMAND).bytes();
        break;
    }
    return outcome;
  }

 private:
  static std::vector<uint8_t> info(uint8_t requestId, const ThemeCatalog& themes, size_t current, const char* firmware) {
    uint32_t total = LittleFS.totalBytes(), used = LittleFS.usedBytes();
    return protocol::reply(protocol::INFO, requestId, protocol::OK)
        .u8(protocol::VERSION)
        .string(firmware)
        .u32(total > used ? total - used : 0)  // free bytes
        .u32(total)
        .u8(themes.count())
        .string(themes[current].id().c_str())
        .bytes();
  }

  // As many themes as fit in one notification, starting at the index the phone asks for
  static std::vector<uint8_t> list(uint8_t requestId, protocol::Reader& arguments, const ThemeCatalog& themes,
                                   uint16_t mtu) {
    uint8_t first = arguments.u8();
    if (!arguments.ok() || !arguments.atEnd()) return protocol::reply(protocol::LIST, requestId, protocol::BAD_REQUEST).bytes();

    size_t room = mtu - 3;  // a notification carries MTU - 3 bytes
    protocol::Writer entries;
    uint8_t count = 0;
    for (size_t i = first; i < themes.count(); i++) {
      protocol::Writer entry;
      entry.u8(themes[i].type()).string(themes[i].id().c_str()).string(themes[i].name().c_str());
      // 6 bytes of header: opcode, request id, result, total, first, count
      if (6 + entries.size() + entry.size() > room) break;
      for (uint8_t byte : entry.bytes()) entries.u8(byte);
      count++;
    }
    protocol::Writer reply = protocol::reply(protocol::LIST, requestId, protocol::OK);
    reply.u8(themes.count()).u8(first).u8(count);
    for (uint8_t byte : entries.bytes()) reply.u8(byte);
    return reply.bytes();
  }

  static std::vector<uint8_t> setActive(uint8_t requestId, protocol::Reader& arguments, const ThemeCatalog& themes,
                                        int& showTheme) {
    std::string id = arguments.string();
    if (!arguments.ok() || !arguments.atEnd() || !protocol::isValidId(id)) {
      return protocol::reply(protocol::SET_ACTIVE, requestId, protocol::BAD_REQUEST).bytes();
    }
    int index = themes.indexOf(id.c_str());
    if (index < 0) return protocol::reply(protocol::SET_ACTIVE, requestId, protocol::NOT_FOUND).bytes();
    showTheme = index;
    return protocol::reply(protocol::SET_ACTIVE, requestId, protocol::OK).bytes();
  }

  static bool isBuiltIn(const std::string& id) { return id == "face" || id == "dice"; }

  // Names are shown in the menu with the device's ASCII fonts
  static bool isValidName(const std::string& name) {
    if (name.size() > MAX_NAME_LENGTH) return false;
    for (char c : name) {
      if (c < 0x20 || c > 0x7E) return false;
    }
    return true;
  }

  std::vector<uint8_t> begin(uint8_t requestId, protocol::Reader& arguments, uint16_t mtu) {
    uint8_t type = arguments.u8();
    uint32_t size = arguments.u32();
    uint32_t crc = arguments.u32();
    std::string id = arguments.string();
    std::string name = arguments.string();
    bool known = type == protocol::TYPE_PICTURE || type == protocol::TYPE_GIF || type == protocol::TYPE_THUMBNAIL;
    protocol::Result result = protocol::OK;
    if (!arguments.ok() || !arguments.atEnd() || !known || size == 0 || !protocol::isValidId(id) || !isValidName(name)) {
      result = protocol::BAD_REQUEST;
    } else if (isBuiltIn(id)) {
      result = protocol::NOT_ALLOWED;  // the face and the die aren't files
    } else {
      result = upload_.begin(type, size, crc, id.c_str(), name.empty() ? id.c_str() : name.c_str());
    }
    protocol::Writer reply = protocol::reply(protocol::BEGIN, requestId, result);
    // The largest piece: what fits in one write (MTU - 3) after the 4-byte offset
    if (result == protocol::OK) reply.u16(mtu - 3 - 4);
    return reply.bytes();
  }

  static std::vector<uint8_t> remove(uint8_t requestId, protocol::Reader& arguments, const ThemeCatalog& themes,
                                     bool& themesChanged) {
    std::string id = arguments.string();
    protocol::Result result = protocol::OK;
    if (!arguments.ok() || !arguments.atEnd() || !protocol::isValidId(id)) {
      result = protocol::BAD_REQUEST;
    } else if (isBuiltIn(id)) {
      result = protocol::NOT_ALLOWED;
    } else if (themes.indexOf(id.c_str()) < 0 || !themeFiles::removePicture(id.c_str())) {
      result = protocol::NOT_FOUND;
    } else {
      themesChanged = true;
      Serial.printf("Tema silindi: %s\n", id.c_str());
    }
    return protocol::reply(protocol::DELETE, requestId, result).bytes();
  }

  static constexpr size_t MAX_NAME_LENGTH = 24;
  FileUpload upload_;
};
