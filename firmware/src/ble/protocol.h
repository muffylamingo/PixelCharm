// The byte format of the BLE protocol (docs/protocol.md): reading what the phone sends, building what we send back.
// Plain C++ with no Arduino in it, so the same code can be tested on the computer against
// docs/protocol-test-vectors.json (task 2.5).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace protocol {

constexpr uint8_t VERSION = 1;
constexpr uint8_t REPLY_BIT = 0x80;  // a reply's opcode is the command's opcode with this bit set
constexpr size_t MAX_ID_LENGTH = 24;

enum Opcode : uint8_t {
  INFO = 0x01,
  LIST = 0x02,
  BEGIN = 0x03,
  END = 0x04,
  SET_ACTIVE = 0x05,
  DELETE = 0x06,
  ABORT = 0x07,
};

enum Result : uint8_t {
  OK = 0x00,
  UNKNOWN_COMMAND = 0x01,
  BAD_REQUEST = 0x02,
  BUSY = 0x03,
  NO_SPACE = 0x04,
  NOT_FOUND = 0x05,
  CRC_MISMATCH = 0x06,
  SIZE_MISMATCH = 0x07,
  OUT_OF_ORDER = 0x08,
  NOT_ALLOWED = 0x09,
  NO_UPLOAD = 0x0A,
  STORAGE_ERROR = 0x0B,
};

enum Event : uint8_t {
  PROGRESS = 0xE1,
  ACTIVE_CHANGED = 0xE2,
  UPLOAD_FAILED = 0xE3,
};

// Theme types in LIST; the same numbers are file types in BEGIN, plus 4 for a menu thumbnail
enum ThemeType : uint8_t {
  TYPE_FACE = 0,
  TYPE_DICE = 1,
  TYPE_PICTURE = 2,
  TYPE_GIF = 3,
  TYPE_THUMBNAIL = 4,
};

constexpr uint32_t PROGRESS_STEP = 4096;  // a PROGRESS event every this many bytes of an upload

// CRC32 as in zip, PNG and Python's zlib.crc32: a 4-byte fingerprint of a file. Change one bit anywhere and
// it comes out different. Can be fed piece by piece: crc32(crc32(0, a), b) == crc32(0, a + b).
inline uint32_t crc32(uint32_t crc, const uint8_t* data, size_t size) {
  crc = ~crc;
  for (size_t i = 0; i < size; i++) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; bit++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
  }
  return ~crc;
}

// Reads a received message front to back. Reading past the end fails, and once one read failed
// every later one fails too, so a parser can do all its reads and check ok() once at the end.
class Reader {
 public:
  Reader(const uint8_t* data, size_t size) : data_(data), size_(size) {}

  uint8_t u8() { return static_cast<uint8_t>(take(1)); }
  uint16_t u16() { return static_cast<uint16_t>(take(2)); }
  uint32_t u32() { return take(4); }

  // A length byte, then that many ASCII characters
  std::string string() {
    uint8_t length = u8();
    if (!ok_ || size_ - position_ < length) {
      ok_ = false;
      return "";
    }
    std::string text(reinterpret_cast<const char*>(data_ + position_), length);
    position_ += length;
    return text;
  }

  bool ok() const { return ok_; }
  bool atEnd() const { return position_ == size_; }

 private:
  // Little-endian: the first byte is the smallest part of the number
  uint32_t take(size_t bytes) {
    if (!ok_ || size_ - position_ < bytes) {
      ok_ = false;
      return 0;
    }
    uint32_t value = 0;
    for (size_t i = 0; i < bytes; i++) value |= static_cast<uint32_t>(data_[position_ + i]) << (8 * i);
    position_ += bytes;
    return value;
  }

  const uint8_t* data_;
  size_t size_;
  size_t position_ = 0;
  bool ok_ = true;
};

// Builds a message to send, one field at a time: Writer().u8(1).string("face").bytes()
class Writer {
 public:
  Writer& u8(uint8_t value) { return put(value, 1); }
  Writer& u16(uint16_t value) { return put(value, 2); }
  Writer& u32(uint32_t value) { return put(value, 4); }
  Writer& string(const std::string& text) {
    size_t length = text.size() < 255 ? text.size() : 255;
    u8(static_cast<uint8_t>(length));
    bytes_.insert(bytes_.end(), text.begin(), text.begin() + length);
    return *this;
  }

  const std::vector<uint8_t>& bytes() const { return bytes_; }
  size_t size() const { return bytes_.size(); }

 private:
  Writer& put(uint32_t value, size_t count) {
    for (size_t i = 0; i < count; i++) bytes_.push_back(static_cast<uint8_t>(value >> (8 * i)));
    return *this;
  }

  std::vector<uint8_t> bytes_;
};

// The start of every reply: opcode with the reply bit, the request id, the result. Data follows only when OK.
inline Writer reply(uint8_t opcode, uint8_t requestId, Result result) {
  Writer writer;
  writer.u8(opcode | REPLY_BIT).u8(requestId).u8(result);
  return writer;
}

// The answer to any command that came over a link that isn't paired with a passkey (task 2.9). BLE already
// refuses such writes; this is the second lock, in our own code. Empty when there is no request id to answer to.
inline std::vector<uint8_t> notPaired(const uint8_t* command, size_t size) {
  if (size < 2) return {};
  return reply(command[0], command[1], NOT_ALLOWED).bytes();
}

// An event the device sends without being asked
inline Writer event(Event code) {
  Writer writer;
  writer.u8(code).u8(0);
  return writer;
}

// Theme ids: 1-24 characters, only a-z, 0-9 and _ (file names without the extension)
inline bool isValidId(const std::string& id) {
  if (id.empty() || id.size() > MAX_ID_LENGTH) return false;
  for (char c : id) {
    bool allowed = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
    if (!allowed) return false;
  }
  return true;
}

// The face and the die are drawn by code, not files: they can't be uploaded over or deleted
inline bool isBuiltIn(const std::string& id) { return id == "face" || id == "dice"; }

// Theme names are shown in the menu with the device's fonts: up to 24 printable ASCII characters
constexpr size_t MAX_NAME_LENGTH = 24;
inline bool isValidName(const std::string& name) {
  if (name.size() > MAX_NAME_LENGTH) return false;
  for (char c : name) {
    if (c < 0x20 || c > 0x7E) return false;
  }
  return true;
}

// BEGIN's arguments, read and checked. Everything that doesn't need the device's state is checked here;
// free space and "is another upload running?" are up to the caller.
struct BeginRequest {
  uint8_t type = 0;
  uint32_t size = 0;
  uint32_t crc = 0;
  std::string id;
  std::string name;
};

inline Result parseBegin(Reader& arguments, BeginRequest& begin) {
  begin.type = arguments.u8();
  begin.size = arguments.u32();
  begin.crc = arguments.u32();
  begin.id = arguments.string();
  begin.name = arguments.string();
  bool knownType = begin.type == TYPE_PICTURE || begin.type == TYPE_GIF || begin.type == TYPE_THUMBNAIL;
  if (!arguments.ok() || !arguments.atEnd() || !knownType || begin.size == 0 || !isValidId(begin.id) ||
      !isValidName(begin.name)) {
    return BAD_REQUEST;
  }
  if (isBuiltIn(begin.id)) return NOT_ALLOWED;
  return OK;
}

}  // namespace protocol
