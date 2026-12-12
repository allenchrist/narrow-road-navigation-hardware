#include "ble_link.h"

#include <BLE2902.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>

namespace {

const char *kVehicleServiceUuid = "08f821dd-4b05-433a-b4ec-f73fd42c7b6b";
const char *kStatusCharUuid = "93a58b6e-b555-4e1f-a6b6-35ab39fa532e";
const uint16_t kBatteryServiceUuid = 0x180F;
const uint16_t kBatteryLevelUuid = 0x2A19;

BLEServer *server = nullptr;
BLECharacteristic *statusChar = nullptr;
BLECharacteristic *batteryChar = nullptr;
volatile bool isConnected = false;
volatile uint32_t connectionCount = 0;

class ServerEvents : public BLEServerCallbacks {
  void onConnect(BLEServer *) override {
    isConnected = true;
    connectionCount = connectionCount + 1;
  }
  void onDisconnect(BLEServer *) override {
    isConnected = false;
    // Let the phone (or another one) find it again
    BLEDevice::startAdvertising();
  }
};

BLECharacteristic *addNotifyCharacteristic(BLEService *service, BLEUUID uuid) {
  BLECharacteristic *c = service->createCharacteristic(
      uuid, BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
  c->addDescriptor(new BLE2902());  // lets the phone switch notifications on
  return c;
}

}  // namespace

void BleLink::begin(const char *deviceName) {
  BLEDevice::init(deviceName);
  server = BLEDevice::createServer();
  server->setCallbacks(new ServerEvents());

  BLEService *vehicle = server->createService(kVehicleServiceUuid);
  statusChar = addNotifyCharacteristic(vehicle, BLEUUID(kStatusCharUuid));
  vehicle->start();

  BLEService *battery = server->createService(BLEUUID(kBatteryServiceUuid));
  batteryChar = addNotifyCharacteristic(battery, BLEUUID(kBatteryLevelUuid));
  battery->start();

  // Start with "unknown" values until the first readings
  publish(VehicleStatus());

  BLEAdvertising *adv = BLEDevice::getAdvertising();
  adv->addServiceUUID(kVehicleServiceUuid);
  adv->setScanResponse(true);  // the name goes in the scan response
  BLEDevice::startAdvertising();
}

void BleLink::publish(const VehicleStatus &status) {
  if (!statusChar) return;

  uint8_t packet[kStatusBytes];
  encodeVehicleStatus(status, packet);
  statusChar->setValue(packet, kStatusBytes);

  uint8_t level = status.soc < 0 ? 0 : static_cast<uint8_t>(status.soc > 100 ? 100 : status.soc + 0.5f);
  batteryChar->setValue(&level, 1);

  if (isConnected) {
    statusChar->notify();
    batteryChar->notify();
  }
}

bool BleLink::connected() const { return isConnected; }

uint32_t BleLink::connections() const { return connectionCount; }
