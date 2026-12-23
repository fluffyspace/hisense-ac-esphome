# Hisense split AC: local control with ESPHome

Local control of a Hisense split air conditioner, without the cloud. An ESP8266 with an RS-485 transceiver takes the place of the ConnectLife Wi-Fi module on the indoor unit's internal bus.

We found no usable description of this bus for our unit, so the commands here were worked out by reverse engineering. This is not an official Hisense document.

- [docs/protocol.md](docs/protocol.md): framing, checksum, every known command, status bytes, example frames
- [docs/wiring.md](docs/wiring.md): hardware and connector
- [components/hisense_ac](components/hisense_ac): ESPHome external component
- [example.yaml](example.yaml): complete example configuration

## Tested hardware

| | |
|---|---|
| Indoor unit | **Hisense CA35YR03G** (rated 3400 W cooling, 3800 W heating) |
| Outdoor unit | Model number to be added |
| ConnectLife device type | Split Air Conditioner, feature code `104` (`冷暖节能无功率`, i.e. cooling/heating, energy saving, no power reporting) |
| Replaced module | ConnectLife Wi-Fi module **AEH-W4G2**, hardware V1.00, PN 2144940 (FCC ID 2AGCCAEH-W4G2) |
| Controller | Wemos D1 mini (ESP8266) + MAX3485 TTL-RS485 module |
| ESPHome | 2026.9.0 |

Only one unit has been tested. Other models may use different bytes.

## What works

| Function | Control |
|---|---|
| Power, mode | off, heat, cool, dry, fan only, auto |
| Target temperature | 16 to 32 °C, 1 °C steps |
| Fan | auto + 5 speeds |
| Vertical swing | on/off |
| Turbo, energy saving, quiet | on/off |
| Sleep profile | off, general, old, young, kids |

## Known limits

- No command for compressor power is known. The unit regulates it itself.
- The AC beeps once for every write.
- In heat mode the status does not report the selected fan speed. The component shows the last speed it sent.
- The ESP8266 still had occasional hardware watchdog resets with this wiring (about 0.4 per hour in a 24.6 hour test). It recovers by itself.

## Safety

The indoor unit contains mains voltage. Disconnect it at the breaker before opening it. You do this at your own risk, and it may void the warranty.

## Contributing

Reports from other models are welcome: open an issue with the model number and what worked, plus captured frames if you have them.

## License

[MIT](LICENSE)
