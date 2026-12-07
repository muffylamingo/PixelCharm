// Unit tests for ble/protocol.h, compiled with the computer's g++ and run there: pio test -e native
//
// Most of them read docs/protocol-test-vectors.json, made by tools/make_protocol_vectors.py from
// docs/protocol.md. Each example message has its fields and the exact bytes they become. Here the firmware's
// Writer must turn the fields into those bytes, and its Reader must turn the bytes back into the same fields.
// The phone app's tests (task 2.7) check themselves against the same file: same answer key, two students.
#include <ArduinoJson.h>
#include <unity.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "ble/protocol.h"

using Bytes = std::vector<uint8_t>;
using Codes = std::map<std::string, uint8_t>;

// ---------- The names the vectors use, mapped to the firmware's own constants ----------

const Codes OPCODES = {{"INFO", protocol::INFO},          {"LIST", protocol::LIST},     {"BEGIN", protocol::BEGIN},
                       {"END", protocol::END},            {"SET_ACTIVE", protocol::SET_ACTIVE},
                       {"DELETE", protocol::DELETE},      {"ABORT", protocol::ABORT}};
const Codes RESULTS = {{"OK", protocol::OK},
                       {"UNKNOWN_COMMAND", protocol::UNKNOWN_COMMAND},
                       {"BAD_REQUEST", protocol::BAD_REQUEST},
                       {"BUSY", protocol::BUSY},
                       {"NO_SPACE", protocol::NO_SPACE},
                       {"NOT_FOUND", protocol::NOT_FOUND},
                       {"CRC_MISMATCH", protocol::CRC_MISMATCH},
                       {"SIZE_MISMATCH", protocol::SIZE_MISMATCH},
                       {"OUT_OF_ORDER", protocol::OUT_OF_ORDER},
                       {"NOT_ALLOWED", protocol::NOT_ALLOWED},
                       {"NO_UPLOAD", protocol::NO_UPLOAD},
                       {"STORAGE_ERROR", protocol::STORAGE_ERROR}};
const Codes EVENTS = {{"PROGRESS", protocol::PROGRESS},
                      {"ACTIVE_CHANGED", protocol::ACTIVE_CHANGED},
                      {"UPLOAD_FAILED", protocol::UPLOAD_FAILED}};
const Codes THEME_TYPES = {{"face", protocol::TYPE_FACE},
                           {"dice", protocol::TYPE_DICE},
                           {"picture", protocol::TYPE_PICTURE},
                           {"gif", protocol::TYPE_GIF}};
const Codes FILE_TYPES = {{"picture", protocol::TYPE_PICTURE},
                          {"gif", protocol::TYPE_GIF},
                          {"thumbnail", protocol::TYPE_THUMBNAIL}};

std::string nameOf(const Codes& codes, uint8_t value) {
  for (const auto& [name, code] : codes) {
    if (code == value) return name;
  }
  char unknown[8];
  std::snprintf(unknown, sizeof(unknown), "0x%02x", value);
  return unknown;
}

// ---------- Helpers ----------

JsonDocument vectors;
Bytes uploadFile;  // the 522-byte example file the piece messages are cut from

Bytes fromHex(const char* hex) {
  Bytes bytes;
  for (size_t i = 0; hex[i] && hex[i + 1]; i += 2) {
    unsigned value = 0;
    std::sscanf(hex + i, "%2x", &value);
    bytes.push_back(static_cast<uint8_t>(value));
  }
  return bytes;
}

std::string toHex(const Bytes& bytes) {
  std::string hex;
  char pair[3];
  for (uint8_t byte : bytes) {
    std::snprintf(pair, sizeof(pair), "%02x", byte);
    hex += pair;
  }
  return hex;
}

std::string hex32(uint32_t value) {
  char text[9];
  std::snprintf(text, sizeof(text), "%08x", value);
  return text;
}

Bytes ascii(const char* text) { return Bytes(text, text + std::string(text).size()); }

// Every example message: the plain ones and the upload walk-through
std::vector<JsonObjectConst> allMessages() {
  std::vector<JsonObjectConst> messages;
  JsonArrayConst plain = vectors["messages"], upload = vectors["upload_example"]["messages"];
  for (JsonObjectConst message : plain) messages.push_back(message);
  for (JsonObjectConst message : upload) messages.push_back(message);
  return messages;
}

// ---------- Fields -> bytes, with the firmware's Writer ----------

Bytes encode(JsonObjectConst message) {
  JsonObjectConst f = message["fields"];
  std::string characteristic = message["characteristic"].as<std::string>();
  protocol::Writer w;

  if (characteristic == "data") {  // a file piece: offset, then that part of the file
    uint32_t offset = f["offset"], length = f["length"];
    w.u32(offset);
    for (uint32_t i = 0; i < length; i++) w.u8(uploadFile.at(offset + i));
    return w.bytes();
  }

  if (f["event"].is<const char*>()) {
    std::string event = f["event"].as<std::string>();
    w = protocol::event(static_cast<protocol::Event>(EVENTS.at(event)));
    if (event == "PROGRESS") w.u32(f["bytes_received"]);
    if (event == "ACTIVE_CHANGED") w.string(f["id"].as<std::string>());
    if (event == "UPLOAD_FAILED") w.u8(RESULTS.at(f["result"].as<std::string>()));
    return w.bytes();
  }

  std::string opcode = f["opcode"].as<std::string>();
  uint8_t requestId = f["request_id"];

  if (characteristic == "control") {  // a command from the app
    w.u8(OPCODES.at(opcode)).u8(requestId);
    if (opcode == "LIST") w.u8(f["first"]);
    if (opcode == "SET_ACTIVE" || opcode == "DELETE") w.string(f["id"].as<std::string>());
    if (opcode == "BEGIN") {
      w.u8(FILE_TYPES.at(f["file_type"].as<std::string>()))
          .u32(f["size"])
          .u32(std::stoul(f["crc32"].as<std::string>(), nullptr, 16))
          .string(f["id"].as<std::string>())
          .string(f["name"].as<std::string>());
    }
    return w.bytes();
  }

  // A reply from the device: data only when the result is OK
  std::string result = f["result"].as<std::string>();
  w = protocol::reply(OPCODES.at(opcode), requestId, static_cast<protocol::Result>(RESULTS.at(result)));
  if (result != "OK") return w.bytes();
  if (opcode == "INFO") {
    w.u8(f["protocol_version"])
        .string(f["firmware"].as<std::string>())
        .u32(f["free_bytes"])
        .u32(f["total_bytes"])
        .u8(f["theme_count"])
        .string(f["active_id"].as<std::string>());
  }
  if (opcode == "LIST") {
    JsonArrayConst entries = f["entries"];
    w.u8(f["total"]).u8(f["first"]).u8(entries.size());
    for (JsonObjectConst entry : entries) {
      w.u8(THEME_TYPES.at(entry["type"].as<std::string>())).string(entry["id"].as<std::string>()).string(entry["name"].as<std::string>());
    }
  }
  if (opcode == "BEGIN") w.u16(f["max_piece"]);
  return w.bytes();
}

// ---------- Bytes -> fields, with the firmware's Reader ----------

// Returns false if the bytes didn't read cleanly (too short, or bytes left over)
bool decode(const std::string& characteristic, const Bytes& bytes, JsonDocument& fields) {
  protocol::Reader r(bytes.data(), bytes.size());

  if (characteristic == "data") {
    uint32_t offset = r.u32();
    fields["offset"] = offset;
    fields["length"] = bytes.size() - 4;
    // The piece's bytes must be exactly that part of the example file
    for (size_t i = 4; i < bytes.size(); i++) {
      if (bytes[i] != uploadFile.at(offset + i - 4)) return false;
    }
    return r.ok();
  }

  uint8_t first = r.u8();
  if (characteristic == "control") {
    std::string opcode = nameOf(OPCODES, first);
    fields["opcode"] = opcode;
    fields["request_id"] = r.u8();
    if (opcode == "LIST") fields["first"] = r.u8();
    if (opcode == "SET_ACTIVE" || opcode == "DELETE") fields["id"] = r.string();
    if (opcode == "BEGIN") {
      fields["file_type"] = nameOf(FILE_TYPES, r.u8());
      fields["size"] = r.u32();
      fields["crc32"] = hex32(r.u32());
      fields["id"] = r.string();
      fields["name"] = r.string();
    }
    return r.ok() && r.atEnd();
  }

  // Status: 0x81-0xDF is a reply, 0xE0-0xEF an event (docs/protocol.md: check the range, not just the top bit)
  if (first >= 0xE0) {
    std::string event = nameOf(EVENTS, first);
    fields["event"] = event;
    if (r.u8() != 0) return false;
    if (event == "PROGRESS") fields["bytes_received"] = r.u32();
    if (event == "ACTIVE_CHANGED") fields["id"] = r.string();
    if (event == "UPLOAD_FAILED") fields["result"] = nameOf(RESULTS, r.u8());
    return r.ok() && r.atEnd();
  }

  std::string opcode = nameOf(OPCODES, first & ~protocol::REPLY_BIT);
  fields["opcode"] = opcode;
  fields["request_id"] = r.u8();
  std::string result = nameOf(RESULTS, r.u8());
  fields["result"] = result;
  if (result == "OK" && opcode == "INFO") {
    fields["protocol_version"] = r.u8();
    fields["firmware"] = r.string();
    fields["free_bytes"] = r.u32();
    fields["total_bytes"] = r.u32();
    fields["theme_count"] = r.u8();
    fields["active_id"] = r.string();
  }
  if (result == "OK" && opcode == "LIST") {
    fields["total"] = r.u8();
    fields["first"] = r.u8();
    uint8_t count = r.u8();
    JsonArray entries = fields["entries"].to<JsonArray>();
    for (uint8_t i = 0; i < count; i++) {
      JsonObject entry = entries.add<JsonObject>();
      entry["type"] = nameOf(THEME_TYPES, r.u8());
      entry["id"] = r.string();
      entry["name"] = r.string();
    }
  }
  if (result == "OK" && opcode == "BEGIN") fields["max_piece"] = r.u16();
  return r.ok() && r.atEnd();
}

// ---------- Tests ----------

// The numbers in protocol.h are the numbers in docs/protocol.md (via the vectors file)
void codes_match_the_document() {
  const std::pair<const char*, const Codes*> tables[] = {
      {"opcodes", &OPCODES}, {"results", &RESULTS}, {"events", &EVENTS}, {"theme_types", &THEME_TYPES},
      {"file_types", &FILE_TYPES}};
  for (const auto& [table, codes] : tables) {
    JsonObjectConst documented = vectors["codes"][table];
    TEST_ASSERT_EQUAL_MESSAGE(documented.size(), codes->size(), table);
    for (JsonPairConst code : documented) {
      std::string what = std::string(table) + "." + code.key().c_str();
      TEST_ASSERT_TRUE_MESSAGE(codes->count(code.key().c_str()) == 1, what.c_str());
      TEST_ASSERT_EQUAL_UINT8_MESSAGE(code.value().as<uint8_t>(), codes->at(code.key().c_str()), what.c_str());
    }
  }
  TEST_ASSERT_EQUAL_UINT8(vectors["protocol_version"].as<uint8_t>(), protocol::VERSION);
}

void crc32_matches_the_examples() {
  for (JsonObjectConst example : vectors["crc32"].as<JsonArrayConst>()) {
    Bytes input = example["input_ascii"].is<const char*>() ? ascii(example["input_ascii"]) : uploadFile;
    uint32_t expected = std::stoul(example["crc32"].as<std::string>(), nullptr, 16);
    TEST_ASSERT_EQUAL_HEX32(expected, protocol::crc32(0, input.data(), input.size()));
  }
}

// The device computes the CRC piece by piece as the file arrives: it must come out the same as all at once
void crc32_piece_by_piece_equals_all_at_once() {
  uint32_t whole = protocol::crc32(0, uploadFile.data(), uploadFile.size());
  for (size_t piece : {1u, 7u, 240u, 521u}) {
    uint32_t crc = 0;
    for (size_t at = 0; at < uploadFile.size(); at += piece) {
      size_t length = std::min(piece, uploadFile.size() - at);
      crc = protocol::crc32(crc, uploadFile.data() + at, length);
    }
    TEST_ASSERT_EQUAL_HEX32(whole, crc);
  }
}

void writer_makes_the_example_bytes() {
  for (JsonObjectConst message : allMessages()) {
    std::string expected = message["hex"].as<std::string>();
    std::string made = toHex(encode(message));
    TEST_ASSERT_EQUAL_STRING_MESSAGE(expected.c_str(), made.c_str(), message["name"].as<const char*>());
  }
}

void reader_gets_the_example_fields_back() {
  for (JsonObjectConst message : allMessages()) {
    const char* name = message["name"];
    JsonDocument fields;
    bool clean = decode(message["characteristic"].as<std::string>(), fromHex(message["hex"]), fields);
    TEST_ASSERT_TRUE_MESSAGE(clean, name);
    std::string expected, got;
    serializeJson(message["fields"], expected);
    serializeJson(fields, got);
    // Compared as JSON values, so the order of the keys doesn't matter; the texts show up if it fails
    std::string what = std::string(name) + ": expected " + expected + ", got " + got;
    TEST_ASSERT_TRUE_MESSAGE(fields.as<JsonObjectConst>() == message["fields"].as<JsonObjectConst>(), what.c_str());
  }
}

// Writes the device must refuse. Those that only need the bytes are checked here; END and ABORT without an
// upload depend on whether one is running (app/file_upload.h), which the board tests cover.
void refused_writes_get_the_right_result() {
  int checked = 0;
  for (JsonObjectConst refused : vectors["refused"].as<JsonArrayConst>()) {
    std::string name = refused["name"].as<std::string>();
    Bytes bytes = fromHex(refused["hex"]);
    uint8_t expected = RESULTS.at(refused["expected_result"].as<std::string>());
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(refused["request_id"].as<uint8_t>(), bytes.at(1), name.c_str());
    protocol::Reader arguments(bytes.data() + 2, bytes.size() - 2);
    uint8_t got;
    if (bytes[0] == protocol::BEGIN) {
      protocol::BeginRequest request;
      got = protocol::parseBegin(arguments, request);
    } else if (bytes[0] == protocol::DELETE) {
      std::string id = arguments.string();
      got = !arguments.ok() || !protocol::isValidId(id) ? protocol::BAD_REQUEST
            : protocol::isBuiltIn(id)                   ? protocol::NOT_ALLOWED
                                                        : protocol::OK;
    } else if (OPCODES.count(nameOf(OPCODES, bytes[0])) == 0) {
      got = protocol::UNKNOWN_COMMAND;
    } else {
      continue;  // END / ABORT without an upload: see above
    }
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(expected, got, name.c_str());
    checked++;
  }
  TEST_ASSERT_GREATER_OR_EQUAL(5, checked);
}

void begin_accepts_a_good_request() {
  Bytes bytes = fromHex(vectors["upload_example"]["messages"][0]["hex"]);  // begin_request
  protocol::Reader arguments(bytes.data() + 2, bytes.size() - 2);
  protocol::BeginRequest request;
  TEST_ASSERT_EQUAL_UINT8(protocol::OK, protocol::parseBegin(arguments, request));
  TEST_ASSERT_EQUAL_UINT8(protocol::TYPE_PICTURE, request.type);
  TEST_ASSERT_EQUAL_UINT32(522, request.size);
  TEST_ASSERT_EQUAL_HEX32(0xd64383a9, request.crc);
  TEST_ASSERT_EQUAL_STRING("06_example", request.id.c_str());
  TEST_ASSERT_EQUAL_STRING("Example", request.name.c_str());
}

// ---------- Edge cases the vectors don't cover ----------

void reader_fails_past_the_end_and_stays_failed() {
  const uint8_t data[] = {0x01, 0x02, 0x03};
  protocol::Reader r(data, sizeof(data));
  TEST_ASSERT_EQUAL_HEX16(0x0201, r.u16());  // little-endian: the first byte is the small end
  TEST_ASSERT_TRUE(r.ok());
  TEST_ASSERT_EQUAL_UINT32(0, r.u32());      // only 1 byte left: fails...
  TEST_ASSERT_FALSE(r.ok());
  TEST_ASSERT_EQUAL_UINT8(0, r.u8());        // ...and every later read fails too, even one that would fit
  TEST_ASSERT_FALSE(r.ok());
}

void reader_refuses_a_string_longer_than_the_message() {
  const uint8_t data[] = {5, 'a', 'b'};  // says 5 characters, has 2
  protocol::Reader r(data, sizeof(data));
  TEST_ASSERT_EQUAL_STRING("", r.string().c_str());
  TEST_ASSERT_FALSE(r.ok());
}

void writer_cuts_strings_at_255() {
  protocol::Writer w;
  w.string(std::string(300, 'x'));
  TEST_ASSERT_EQUAL_UINT8(255, w.bytes()[0]);
  TEST_ASSERT_EQUAL(256, w.size());
}

void theme_ids_follow_the_rules() {
  for (const char* good : {"face", "02_luffy", "a", "abcdefghijklmnopqrstuvwx"}) {
    TEST_ASSERT_TRUE_MESSAGE(protocol::isValidId(good), good);
  }
  for (const char* bad : {"", "Luffy", "02-luffy", "kedi.jpg", "a b", "abcdefghijklmnopqrstuvwxy", "çay"}) {
    TEST_ASSERT_FALSE_MESSAGE(protocol::isValidId(bad), bad);
  }
}

void names_must_be_printable_ascii() {
  TEST_ASSERT_TRUE(protocol::isValidName(""));  // empty: the device uses the id
  TEST_ASSERT_TRUE(protocol::isValidName("Gun Batimi"));
  TEST_ASSERT_FALSE(protocol::isValidName("Gün Batımı"));      // the device's fonts have no ü or ı
  TEST_ASSERT_FALSE(protocol::isValidName("line\nbreak"));
  TEST_ASSERT_FALSE(protocol::isValidName(std::string(25, 'x')));
}

// ---------- Unity's entry point ----------

void setUp() {}
void tearDown() {}

bool loadVectors() {
  // pio test runs from the firmware folder; the vectors live next to the protocol document
  for (const char* path : {"../docs/protocol-test-vectors.json", "docs/protocol-test-vectors.json"}) {
    std::ifstream file(path);
    if (file && !deserializeJson(vectors, file)) {
      uploadFile = fromHex(vectors["upload_example"]["file_hex"]);
      return true;
    }
  }
  return false;
}

// Task 2.9: a command over a link that isn't paired gets NOT_ALLOWED with its own opcode and request id
void commands_before_pairing_get_not_allowed() {
  int checked = 0;
  for (JsonObjectConst write : vectors["before_pairing"].as<JsonArrayConst>()) {
    std::string name = write["name"].as<std::string>();
    Bytes command = fromHex(write["hex"]);
    Bytes expected = fromHex(write["reply_hex"]);
    Bytes got = protocol::notPaired(command.data(), command.size());
    TEST_ASSERT_EQUAL_size_t_MESSAGE(expected.size(), got.size(), name.c_str());
    if (!expected.empty()) TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(expected.data(), got.data(), expected.size(), name.c_str());
    checked++;
  }
  TEST_ASSERT_GREATER_OR_EQUAL_MESSAGE(4, checked, "before_pairing vectors missing");
}

int main() {
  UNITY_BEGIN();
  if (!loadVectors()) {
    std::printf("docs/protocol-test-vectors.json not found or not valid JSON\n");
    UNITY_END();
    return 1;
  }
  RUN_TEST(codes_match_the_document);
  RUN_TEST(crc32_matches_the_examples);
  RUN_TEST(crc32_piece_by_piece_equals_all_at_once);
  RUN_TEST(writer_makes_the_example_bytes);
  RUN_TEST(reader_gets_the_example_fields_back);
  RUN_TEST(refused_writes_get_the_right_result);
  RUN_TEST(commands_before_pairing_get_not_allowed);
  RUN_TEST(begin_accepts_a_good_request);
  RUN_TEST(reader_fails_past_the_end_and_stays_failed);
  RUN_TEST(reader_refuses_a_string_longer_than_the_message);
  RUN_TEST(writer_cuts_strings_at_255);
  RUN_TEST(theme_ids_follow_the_rules);
  RUN_TEST(names_must_be_printable_ascii);
  return UNITY_END();
}
