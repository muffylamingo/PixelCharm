// The Bluetooth side of the device: advertises as "PixelCharm", offers the services in docs/protocol.md,
// and hands the phone's commands over to the main loop.
//
// NimBLE runs in its own FreeRTOS task, next to the Arduino loop: two cooks in one kitchen. If the Bluetooth
// task touched the themes, the screen or the flash while loop() was drawing, they would get in each other's
// way. So onWrite() only puts what arrived on a queue (an order rack), and loop() takes it from there.
//
// Commands, file pieces and "the phone left" all go on the same queue, so loop() sees them in the order they
// happened: the last piece of a file always comes before the END that follows it.
#pragma once
#include <NimBLEDevice.h>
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

  struct Packet {
    Kind kind;
    uint16_t size;
    uint8_t data[244];  // the biggest write at an MTU of 247
  };

  void begin(const char* firmwareVersion) {
    queue_ = xQueueCreate(QUEUE_LENGTH, sizeof(Packet));
    NimBLEDevice::init(NAME);
    NimBLEDevice::setMTU(PREFERRED_MTU);  // the phone and the device settle on the smaller of their two wishes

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

    // Our own service (docs/protocol.md): commands in, file pieces in, replies and events out
    NimBLEService* pixelCharm = server->createService(uuids::SERVICE);
    control_ = pixelCharm->createCharacteristic(uuids::CONTROL, NIMBLE_PROPERTY::WRITE);
    data_ = pixelCharm->createCharacteristic(uuids::DATA, NIMBLE_PROPERTY::WRITE_NR);
    status_ = pixelCharm->createCharacteristic(uuids::STATUS, NIMBLE_PROPERTY::NOTIFY);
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
    Serial.printf("BLE: '%s' olarak reklam yapiyor\n", NAME);
  }

  // Main loop: takes the next packet from the queue. False when none is waiting.
  bool next(Packet& packet) { return xQueueReceive(queue_, &packet, 0) == pdTRUE; }

  // Main loop: sends a reply or an event to the phone on the Status characteristic
  void send(const std::vector<uint8_t>& message) {
    if (connected_) status_->notify(message.data(), message.size());
  }

  bool connected() const { return connected_; }

  // The MTU agreed with the phone right now. Asked from NimBLE each time instead of remembered: the phone may
  // agree on it a moment before or after onConnect() runs, so a remembered value can be stale.
  uint16_t mtu() const { return connected_ ? server_->getPeerMTU(connectionHandle_) : 23; }

  // True once after the phone connected or left, so the screen can show or hide the Bluetooth icon
  bool connectionChanged() { return changed_.exchange(false); }

 private:
  // ---------- These run in the Bluetooth task, not in loop() ----------

  void onConnect(NimBLEServer*, NimBLEConnInfo& connection) override {
    connectionHandle_ = connection.getConnHandle();
    connected_ = true;
    changed_ = true;
    Serial.printf("BLE: baglandi (%s), MTU %u\n", connection.getAddress().toString().c_str(), connection.getMTU());
  }

  void onDisconnect(NimBLEServer*, NimBLEConnInfo&, int reason) override {
    connected_ = false;
    changed_ = true;
    Packet packet{Kind::Disconnected, 0, {}};
    // This one may wait a little for room: loop() must hear about it to throw away a half-received file
    xQueueSend(queue_, &packet, pdMS_TO_TICKS(100));
    Serial.printf("BLE: baglanti koptu (sebep %d), yeniden reklam\n", reason);
  }

  void onMTUChange(uint16_t mtu, NimBLEConnInfo&) override { Serial.printf("BLE: MTU %u bayt\n", mtu); }

  void onWrite(NimBLECharacteristic* characteristic, NimBLEConnInfo&) override {
    const NimBLEAttValue& value = characteristic->getValue();
    Packet packet;
    packet.kind = characteristic == data_ ? Kind::Piece : Kind::Command;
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
};
