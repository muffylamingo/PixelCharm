// Answers the phone's commands (docs/protocol.md). It only reads the command, looks at the themes and builds
// the reply; actually switching the screen is left to the App, which owns the screen.
// Task 2.3: INFO, LIST and SET_ACTIVE. Uploading and deleting (BEGIN, END, DELETE, ABORT) come in task 2.4.
#pragma once
#include <LittleFS.h>

#include <string>
#include <vector>

#include "../ble/protocol.h"
#include "../themes/catalog.h"

class RemoteControl {
 public:
  struct Outcome {
    std::vector<uint8_t> reply;  // empty: nothing to send back (a write too short to even have a request id)
    int showTheme = -1;          // 0 or more: the App should switch to this theme
    const char* name = "?";      // the command's name, for the Serial log
  };

  Outcome handle(const std::vector<uint8_t>& command, const ThemeCatalog& themes, size_t current, const char* firmware,
                 uint16_t mtu) const {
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
};
