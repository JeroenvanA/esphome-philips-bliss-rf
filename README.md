# Philips Bliss ceiling fan for ESPHome / Home Assistant

Control a **Philips Bliss ceiling fan with light** from Home Assistant, without opening the fan.
The fan has no Wi-Fi, Zigbee or Bluetooth: its remote uses a proprietary 2.4 GHz protocol. This
ESPHome component speaks that protocol through a cheap **nRF24L01+** radio module.

- **Light**: on/off, brightness (10 levels) and colour temperature (13 levels, 2700-6500 K)
- **Fan**: 6 speeds, direction and natural wind
- **Buttons**: night light and the 1 / 2 / 4 hour timers
- **Confirmed**: the fan answers every command, and it is repeated until that answer is heard
- **The original remote keeps working**: its key presses are picked up and shown in Home Assistant

## Supported models

| Model | Status |
|---|---|
| Philips Bliss 929004749701 (9290047497), black, 28W+35W | Tested |

Older Bliss models with a *Bluetooth* remote use a different protocol and will not work. The manual
of a compatible fan mentions "Wireless RF mode frequency band: 2.4G". Does yours work too? Please
open an issue so it can be added to the list.

## Hardware

- An ESP32 board (developed on an M5Stack AtomS3 Lite)
- An nRF24L01+ module; the version with antenna (PA/LNA) works well
- Recommended: the matching adapter board with 3.3 V regulator (AMS1117)

| nRF24 adapter | AtomS3 Lite |
|---|---|
| VCC | 5V (**only** with the adapter board; a bare module needs 3.3 V) |
| GND | G |
| CE | G38 |
| CSN | G8 |
| SCK | G5 |
| MO (MOSI) | G6 |
| MI (MISO) | G7 |
| IRQ | not connected |

Connect everything with the power off and check VCC and GND twice. Never power a PA/LNA module
without its antenna. Place it in the same room as the fan.

## Installation

Requires ESPHome 2026.11 or newer. A complete example is in
[examples/atoms3-lite.yaml](examples/atoms3-lite.yaml).

```yaml
external_components:
  - source: github://JeroenvanA/esphome-philips-bliss-rf

spi:
  clk_pin: GPIO5
  mosi_pin: GPIO6
  miso_pin: GPIO7

bliss_rf:
  cs_pin: GPIO8
  ce_pin: GPIO38
  # remote_id: [0x00, 0x00, 0x00, 0x00, 0x00]

light:
  - platform: bliss_rf
    name: "Light"

fan:
  - platform: bliss_rf
    name: "Fan"
```

### 1. Find your remote id

1. Install it without `remote_id` and open the ESPHome log.
2. Press a few keys on the original remote, close to the antenna.
3. Copy the line that appears into your YAML and install again:

   `Found a remote (key: light on/off), use  remote_id: [0x.., 0x.., 0x.., 0x.., 0x..]`

### 2. Match Home Assistant with the fan

The fan confirms commands but never reports its state, and light on/off is a single toggle key. Do
this once after installing:

1. Turn the light and fan off with the remote.
2. If Home Assistant shows the light as on, press the `flip_light_state` button.
3. Turn the light on in Home Assistant and press `calibrate_light`.

## Options

**`bliss_rf`**

| Option | Default | |
|---|---|---|
| `cs_pin`, `ce_pin` | required | |
| `remote_id` | | 5 bytes, see above |
| `channels` | `[2, 26, 50, 74]` | RF channels (2400 + n MHz) |
| `tx_power` | `medium` | `min`, `low`, `medium` or `high`. PA/LNA modules amplify this further; stay within your local limits |

**`light`**: `brightness_levels` (10), `color_levels` (13), `cold_white_color_temperature` (6500 K),
`warm_white_color_temperature` (2700 K), and all standard light options.

**`fan`**: `natural_wind_name` ("Natural wind"), and all standard fan options.

**`binary_sensor`**: on while the fan answers, off when a command got no reply.

**`button`**: `type` is one of

| Type | |
|---|---|
| `night_light` | Night light |
| `timer_1h`, `timer_2h`, `timer_4h` | Switch the fan off after this time |
| `calibrate_light` | Go to the darkest and warmest level and back |
| `flip_light_state`, `flip_direction_state` | Correct what Home Assistant shows, sends nothing |

## Good to know

- Keep the fan permanently powered. With the wall switch off it cannot receive anything, and after a
  power cut the light may come back in a different state than Home Assistant shows.
- Moving a slider takes a moment: the component presses "brighter" or "cooler" the right number of
  times for you.
- Use it only with your own fan.

## Troubleshooting

| Log | Meaning |
|---|---|
| `nRF24 not found, check the wiring` | Power, a loose wire, or MOSI and MISO swapped |
| `No reply to ...` | No power on the fan, wrong `remote_id`, or too far away |

## Credits

The protocol is documented in [docs/PROTOCOL.md](docs/PROTOCOL.md). It turned out to be closely
related to the one in [ratpic83/esphome-brilliant-rf](https://github.com/ratpic83/esphome-brilliant-rf)
(MIT); without that work this would have taken much longer.

Not affiliated with Philips or Signify. The names are used only to describe compatibility.

## License

[MIT](LICENSE)
