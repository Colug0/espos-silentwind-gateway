# espos-silentwind-gateway

Puts the live data of a **Silentwind hybrid wind/solar charge controller** into
Signal K. An ESP32 near the controller keeps a Bluetooth LE connection to it,
asks for live data once a second and sends the values to your Signal K server
over WiFi.

> **Status: early development.** Nothing works yet; this README describes the
> goal.

## What appears in Signal K

`<id>` is the name you give the controller in the device's settings.

| Path | Unit | What |
|---|---|---|
| `electrical.chargers.<id>.voltage` | V | battery voltage |
| `electrical.chargers.<id>.current` | A | charge current into the battery (wind + solar) |
| `electrical.chargers.<id>.power` | W | total charge power |
| `electrical.wind.<id>.voltage` | V | wind turbine voltage |
| `electrical.wind.<id>.current` | A | wind turbine current |
| `electrical.wind.<id>.power` | W | wind turbine power |
| `electrical.wind.<id>.brake` | bool | turbine is braked |
| `electrical.solar.<id>.panelVoltage` | V | solar panel voltage |
| `electrical.solar.<id>.panelCurrent` | A | solar panel current |
| `electrical.solar.<id>.panelPower` | W | solar panel power |

Nothing is needed on the server side apart from approving the device once.

## Hardware

| Board | Status |
|---|---|
| ESP32 DevKit with a WROOM-32 module, chip revision 3.0 or later, 4 MB flash | in development |

The controller's radio (Microchip BM77) is weak. Mount the ESP32 within a few
metres of the controller and power it over USB. Older ESP32 chips (revision
below 3.0) run the firmware but cannot take signed updates over the air.

The controller accepts one Bluetooth connection at a time. While the
Silentwind phone app is connected, the gateway waits; to use the app,
switch the gateway off.

## First setup

1. Join the `espOS-xxxx` WiFi network the device opens and enter your boat's
   WiFi.
2. Approve the device's access request in Signal K under
   **Security → Access Requests**.
3. In the device's web UI, enter the controller's Bluetooth address and an id.

## Updates

Over the air through the signalk-espos-manager plugin. A board that ran other
firmware needs one USB flash first.

## When it misbehaves

`http://<device>/api/v1/logs` shows the device log. Issues:
https://github.com/Colug0/espos-silentwind-gateway/issues

## Building

ESP-IDF v6.1.1 (the version in `.idf-version`), on Linux or WSL2:

```bash
git clone --recurse-submodules https://github.com/Colug0/espos-silentwind-gateway.git
cd espos-silentwind-gateway
. ~/esp/esp-idf-v6.1.1/export.sh
scripts/build.sh -B build build
```

## License

Apache-2.0.
