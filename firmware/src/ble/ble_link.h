// The Bluetooth side of the device: advertises as "PixelCharm", offers the services in docs/protocol.md,
// and hands the phone's commands over to the main loop.
//
// NimBLE runs in its own FreeRTOS task, next to the Arduino loop: two cooks in one kitchen. If the Bluetooth
// task touched the themes, the screen or the flash while loop() was drawing, they would get in each other's
// way. So onWrite() only puts what arrived on a queue (an order rack), and loop() takes it from there.
//
// Commands, file pieces and "the phone left" all go on the same queue, so loop() sees them in the order they
// happened: the last piece of a file always comes before the END that follows it.
//
// Security (task 2.9): the PixelCharm service only talks to a paired phone. Pairing uses LE Secure Connections
// with a passkey: the device shows six digits, the phone's owner types them in. A new phone can only pair while
// the pairing window is open (A + B held for 3 s); phones paired before are remembered in NVS and need no code.
#pragma once
#include <NimBLEDevice.h>
#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include <atomic>
#include <cstring>
#include <vector>

#include "protocol.h"

namespace uuids {
constexpr const char* SERVICE = "a8cf0001-90ff-4289-a952-96f6af47e3b5";
constexpr const char* CONTROL = "a8cf0002-90ff-4289-a952-96f6af47e3b5";
constexpr const char* DATA = "a8cf0003-90ff-4289-a952-96f6af47e3b5";
constexpr const char* STATUS = "a8cf0004-90ff-4289-a952-96f6af47e3b5";
}  // namespace uuids

class BleLink : public NimBLEServerCallbacks, public NimBLECharacteristicCallbacks {
 public:
  enum class Kind : uint8_t {
    Command,       // written to Control
    Piece,         // written to Data: part of a file
    Disconnected,  // the phone left (no data)
  };

  // What happened with pairing, for the screen
  enum class PairingEvent : uint8_t {
    None,
    CodeAsked,  // a new phone started pairing: its owner is typing the code now
    Paired,     // a new phone typed the right code
    Failed,   // pairing didn't work: a wrong code, or the phone has a key the device has forgotten
    Refused,  // a new phone tried to pair while the pairing window was closed
  };

  struct Packet {
    Kind kind;
    bool trusted;  // came over a link encrypted with a passkey-paired key (checked again in loop(): defense in depth)
    uint16_t size;
    uint8_t data[244];  // the biggest write at an MTU of 247
  };

  void begin(const char* firmwareVersion) {
    queue_ = xQueueCreate(QUEUE_LENGTH, sizeof(Packet));
    NimBLEDevice::init(NAME);
    NimBLEDevice::setMTU(PREFERRED_MTU);  // the phone and the device settle on the smaller of their two wishes
    // Bonding: remember the keys (NimBLE keeps them in NVS). MITM: ask for a passkey. SC: LE Secure Connections,
    // where both sides work out the key with ECDH and never send it over the air.
    NimBLEDevice::setSecurityAuth(true, true, true);
    // The device has a screen but no keyboard: with the phone's keyboard that makes "passkey entry"
    NimBLEDevice::setSecurityIOCap(BLE_HS_IO_DISPLAY_ONLY);

    NimBLEServer* server = server_ = NimBLEDevice::createServer();
    server->setCallbacks(this);
    server->advertiseOnDisconnect(true);  // be findable again as soon as the phone leaves

    // Standard services: any BLE app knows what these are
    NimBLEService* info = server->createService("180A");
    info->createCharacteristic("2A29", NIMBLE_PROPERTY::READ)->setValue("PixelCharm");  // manufacturer
    info->createCharacteristic("2A24", NIMBLE_PROPERTY::READ)->setValue("DevKit");      // model
    info->createCharacteristic("2A26", NIMBLE_PROPERTY::READ)->setValue(firmwareVersion);
    NimBLEService* battery = server->createService("180F");
    battery_ = battery->createCharacteristic("2A19", NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
    uint8_t level = 100;  // no battery yet: Phase 4 measures it
    battery_->setValue(&level, 1);

    // Our own service (docs/protocol.md): commands in, file pieces in, replies and events out.
    // _ENC + _AUTHEN: only over an encrypted link whose key came from a passkey. Anyone else gets "insufficient
    // authentication" from NimBLE before our code sees the write, and Android then asks its user to pair.
    // Status can't be read at all; the READ_ flags make NimBLE ask the phone to pair as soon as it subscribes.
    NimBLEService* pixelCharm = server->createService(uuids::SERVICE);
    control_ = pixelCharm->createCharacteristic(
        uuids::CONTROL, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_ENC | NIMBLE_PROPERTY::WRITE_AUTHEN);
    data_ = pixelCharm->createCharacteristic(
        uuids::DATA, NIMBLE_PROPERTY::WRITE_NR | NIMBLE_PROPERTY::WRITE_ENC | NIMBLE_PROPERTY::WRITE_AUTHEN);
    status_ = pixelCharm->createCharacteristic(
        uuids::STATUS, NIMBLE_PROPERTY::NOTIFY | NIMBLE_PROPERTY::READ_ENC | NIMBLE_PROPERTY::READ_AUTHEN);
    control_->setCallbacks(this);
    data_->setCallbacks(this);
    server->start();

    // The advertisement has room for 31 bytes: the service's 128-bit UUID goes in it, so a phone can look for
    // PixelCharm devices only. The name goes in the scan response, a second packet the phone asks for.
    NimBLEAdvertising* advertising = NimBLEDevice::getAdvertising();
    advertising->enableScanResponse(true);
    advertising->setName(NAME);
    advertising->addServiceUUID(uuids::SERVICE);
    advertising->start();
    Serial.printf("BLE: '%s' olarak reklam yapiyor, %d esles(me) kayitli\n", NAME, NimBLEDevice::getNumBonds());
  }

  // Main loop: takes the next packet from the queue. False when none is waiting.
  bool next(Packet& packet) { return xQueueReceive(queue_, &packet, 0) == pdTRUE; }

  // Main loop: sends a reply or an event to the phone on the Status characteristic. Only to a paired phone: a
  // stranger may subscribe (that part isn't locked in BLE), but it hears nothing, except a NOT_ALLOWED reply
  // (evenIfNotPaired) that tells it why its command did nothing.
  void send(const std::vector<uint8_t>& message, bool evenIfNotPaired = false) {
    if (message.empty() || !connected_ || !(trusted_ || evenIfNotPaired)) return;
    status_->notify(message.data(), message.size());
  }

  bool connected() const { return connected_; }

  // ---------- Pairing, from loop() ----------

  // Lets one new phone pair with this passkey (0-999999), until closePairing()
  void openPairing(uint32_t passkey) {
    passkey_ = passkey;
    pairingOpen_ = true;
  }
  void closePairing() { pairingOpen_ = false; }

  // What happened since the last call (once each)
  PairingEvent pairingEvent() { return static_cast<PairingEvent>(pairingEvent_.exchange(0)); }

  // Forgets every paired phone; a phone connected right now is sent away
  void forgetAllPhones() {
    if (connected_) server_->disconnect(connectionHandle_);
    NimBLEDevice::deleteAllBonds();
    Serial.println("BLE: butun eslesmeler silindi");
  }

  int pairedPhones() const { return NimBLEDevice::getNumBonds(); }

  // The MTU agreed with the phone right now. Asked from NimBLE each time instead of remembered: the phone may
  // agree on it a moment before or after onConnect() runs, so a remembered value can be stale.
  uint16_t mtu() const { return connected_ ? server_->getPeerMTU(connectionHandle_) : 23; }

  // True once after the phone connected or left, so the screen can show or hide the Bluetooth icon
  bool connectionChanged() { return changed_.exchange(false); }

 private:
  // ---------- These run in the Bluetooth task, not in loop() ----------

  void onConnect(NimBLEServer*, NimBLEConnInfo& connection) override {
    connectionHandle_ = connection.getConnHandle();
    trusted_ = false;  // until onAuthenticationComplete() says otherwise
    newPairing_ = false;
    refused_ = false;
    connected_ = true;
    changed_ = true;
    Serial.printf("BLE: baglandi (%s), MTU %u\n", connection.getAddress().toString().c_str(), connection.getMTU());
  }

  void onDisconnect(NimBLEServer*, NimBLEConnInfo&, int reason) override {
    connected_ = false;
    trusted_ = false;
    changed_ = true;
    Packet packet{Kind::Disconnected, false, 0, {}};
    // This one may wait a little for room: loop() must hear about it to throw away a half-received file
    xQueueSend(queue_, &packet, pdMS_TO_TICKS(100));
    Serial.printf("BLE: baglanti koptu (sebep %d), yeniden reklam\n", reason);
  }

  void onMTUChange(uint16_t mtu, NimBLEConnInfo&) override { Serial.printf("BLE: MTU %u bayt\n", mtu); }

  // A phone we have no key for wants to pair, and NimBLE asks which six digits to show. Only while the window is
  // open; otherwise the phone is sent away (and gets a random number nobody saw, so the pairing fails anyway).
  uint32_t onPassKeyDisplay() override {
    if (!pairingOpen_) {
      refused_ = true;
      pairingEvent_ = static_cast<uint8_t>(PairingEvent::Refused);
      server_->disconnect(connectionHandle_);
      Serial.println("BLE: eslesme penceresi kapali, yeni telefon reddedildi");
      return esp_random() % 1000000;
    }
    newPairing_ = true;
    pairingEvent_ = static_cast<uint8_t>(PairingEvent::CodeAsked);
    Serial.println("BLE: yeni telefon eslesiyor, kod ekranda");
    return passkey_;
  }

  // The link is encrypted now (or it failed). A paired phone that comes back lands here too, without a passkey.
  void onAuthenticationComplete(NimBLEConnInfo& connection) override {
    if (connection.isEncrypted() && connection.isAuthenticated()) {
      trusted_ = true;
      if (newPairing_) pairingEvent_ = static_cast<uint8_t>(PairingEvent::Paired);
      Serial.printf("BLE: sifreli ve dogrulanmis (%s, %u bayt anahtar)\n", newPairing_ ? "yeni eslesme" : "kayitli telefon",
                    connection.getSecKeySize());
      return;
    }
    // A wrong code, a phone that gave up, or one that paired "just works" (no passkey, so no MITM protection):
    // not good enough. A bond made without a passkey is not kept.
    if (connection.isEncrypted() && connection.isBonded()) NimBLEDevice::deleteBond(connection.getIdAddress());
    if (!refused_) pairingEvent_ = static_cast<uint8_t>(PairingEvent::Failed);
    server_->disconnect(connection.getConnHandle());
    Serial.printf("BLE: eslesme olmadi (sifreli %d, dogrulanmis %d)\n", connection.isEncrypted(), connection.isAuthenticated());
  }

  void onWrite(NimBLECharacteristic* characteristic, NimBLEConnInfo& connection) override {
    const NimBLEAttValue& value = characteristic->getValue();
    Packet packet;
    packet.kind = characteristic == data_ ? Kind::Piece : Kind::Command;
    packet.trusted = connection.isEncrypted() && connection.isAuthenticated();
    packet.size = value.size() < sizeof(packet.data) ? value.size() : sizeof(packet.data);
    memcpy(packet.data, value.data(), packet.size);
    // Don't wait: if loop() is far behind and the rack is full, this packet is dropped. A dropped command makes
    // the phone time out; a dropped piece makes the next offset wrong, so the upload ends with OUT_OF_ORDER.
    if (xQueueSend(queue_, &packet, 0) != pdTRUE) Serial.println("BLE: kuyruk dolu, paket atildi");
  }

  // ---------- Settings ----------

  static constexpr const char* NAME = "PixelCharm";
  static constexpr uint16_t PREFERRED_MTU = 247;
  // The phone stays at most 8 KB ahead of the last PROGRESS: 8192 / 240 = 35 pieces, plus room for commands.
  // 48 x 248 bytes = about 12 KB of RAM.
  static constexpr size_t QUEUE_LENGTH = 48;

  QueueHandle_t queue_ = nullptr;
  NimBLEServer* server_ = nullptr;
  NimBLECharacteristic* battery_ = nullptr;
  NimBLECharacteristic* control_ = nullptr;
  NimBLECharacteristic* data_ = nullptr;
  NimBLECharacteristic* status_ = nullptr;
  // Written by the Bluetooth task, read by loop(): atomic, so each side always sees a whole value
  std::atomic<bool> connected_{false};
  std::atomic<bool> changed_{false};
  std::atomic<uint16_t> connectionHandle_{0};
  std::atomic<bool> trusted_{false};       // this connection is encrypted with a passkey-paired key
  std::atomic<bool> pairingOpen_{false};   // written by loop(): a new phone may pair now
  std::atomic<uint32_t> passkey_{0};       // written by loop(): the six digits on the screen
  std::atomic<uint8_t> pairingEvent_{0};   // a PairingEvent for loop()
  // Only used inside the Bluetooth task
  bool newPairing_ = false;  // the passkey was asked for on this connection
  bool refused_ = false;     // this connection was sent away for pairing outside the window
};
