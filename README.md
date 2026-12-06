# espos-silentwind-gateway

Puts the live data of a **Silentwind hybrid wind/solar charge controller** into
Signal K. An ESP32 near the controller keeps a Bluetooth LE connection to it,
asks for live data once a second and sends the values to your Signal K server
over WiFi, as Signal K deltas over UDP.

> **Status: early development.** Runs on one boat; settings and paths may
> still change.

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

The values come only from fresh replies: when the controller stops answering,
nothing is sent and the values age on the server.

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

1. In the Signal K admin UI, add a data connection: **Server → Data
   Connections → Add**, Data Type *Signal K*, Signal K Source *UDP*, port
   `4123`, self handling *No self mapping*. Restart Signal K.
2. Join the `espOS-xxxx` WiFi network the device opens and enter your boat's
   WiFi.
3. In the device's web UI, under **Silentwind controller**, set *Signal K
   server* to the server's IP address and restart the device.

The device finds the controller by its name `WIN-POWER` and stores its address.
To pair it with another controller, clear the address.

The UDP connection has no login: anything on the boat's network can send to
that port. That is why the device needs no access approval, and why the port
should not be reachable from outside the boat.

**Why not the usual Signal K login over HTTPS?** The ESP32 without PSRAM has
too little memory for Bluetooth, WiFi and a TLS connection at once.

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
