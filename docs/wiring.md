# Wiring

On the circuit diagram inside our indoor unit (CA35YR03G, diagram 1897944), the optional Wi-Fi module connects to `W950` on the control board. `X950` is a separate connector for a wired controller.

The Wi-Fi module's 4-wire connector carries power and one differential pair (RS-485 style, half duplex).

| Wire on our unit | Function |
|---|---|
| Red | 5 V |
| Black | GND |
| White | Data, normal polarity (a TTL UART adapter could read it directly) |
| Yellow | Data, inverted |

**Check the colours and voltages on your own unit with a meter.** They may differ.

From the polarity above, white should go to the transceiver's A and yellow to B. If you receive only garbage, swap A and B.

| MAX3485 module (automatic direction) | D1 mini |
|---|---|
| TXD | D7 (GPIO13), hardware UART0 RX, swapped |
| RXD | D1 (GPIO5), software UART TX |

Notes:

- **Receive on the hardware UART.** Receiving through a software UART reset the ESP8266 about 3 times per hour.
- D8 (GPIO15) is avoided because it must be low at boot and the module's RXD input may pull it high.
- The logger moves to UART1 (D4), because UART0 belongs to the bus.
- Remove the stock Wi-Fi module. The ESP acts as the bus master in its place.
