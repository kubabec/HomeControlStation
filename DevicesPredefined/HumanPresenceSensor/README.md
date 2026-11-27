# HumanPresenceSensor

The HLK-LD2410S radar produces presence and delayed-absence DigitalEvents. The
ESP32-S3 DevKitC-1 and SuperMini profiles are supported. The 4-inch display
profile does not support this device. Physical compatibility, detection and
UART protocol operation must be verified with the actual board and room before
relying on it; HCS is not a safety or security system.

## Wiring

Verify the pin labels on your actual LD2410S board. Use a regulated **3.3 V**
supply capable of its peak current and a common ground. Do not connect its
power or signal pins to 5 V.

| LD2410S | GPIO mode | UART mode |
| --- | --- | --- |
| 3V3 | 3.3 V | 3.3 V |
| GND | ESP32 GND | ESP32 GND |
| OT2 | Configured common Pin | Not connected |
| OT1 | Not connected | Configured common Pin (ESP32 RX) |
| RX | Not connected | UART TX GPIO (ESP32 TX) |

OT2 is assumed HIGH for presence. GPIO mode uses a plain input; check this
polarity on the purchased module. UART uses 115200 baud, 8N1 and the LD2410S
V1.00 generic protocol for firmware 1.1.x, **not** the LD2410/B/C protocol.
UART 1 and UART 2 are individually exclusive; each UART sensor needs two
different GPIOs and a separate UART. Check the physical board pinout and
onboard peripherals: HCS conservatively accepts GPIO 1, 2 and 4-10 for this
device, but an accepted pin might not be exposed or free on a particular
board. Never share pins or a UART with another peripheral.

## Devices Management

Activate this example with
`sh DevicesPredefined/activate-examples.sh HumanPresenceSensor`, rebuild and
upload the firmware. In **Settings -> Devices Management**, select
`HumanPresenceSensor`, enable the slot, set its name and room, and choose:

* **GPIO OT2:** common Pin connects to OT2. Configure radar range, sensitivity
  and radar absence delay separately through the Hi-Link serial tool. GPIO
  alone cannot configure or verify these settings.
* **UART 1 or 2:** common Pin connects to OT1; the additional UART TX GPIO
  connects to RX. Set the nearest and farthest distance gates. Each step is
  approximately 0.7 m, and nearest must be lower than farthest. HCS reads the
  other generic radar parameters, writes the requested gates, checks the
  response and reads back the values before accepting reports. The activation
  write also starts streaming on supported firmware. Detailed sensitivity
  thresholds are not modified; use an external configuration tool if needed.
  UART settings are applied again after restart and when recovering from a
  communication failure.
* **Human gone delay:** 0-65535 seconds, default 30. This is an HCS delay after
  the radar reports absence, not the radar's own internal absence delay.

The two supported PlatformIO profiles enable `HUMAN_PRESENCE_SENSOR_SUPPORTED`;
other firmware profiles must explicitly enable that build flag.

Saving a valid configuration restarts the station. A mode-dependent pin,
conflicting GPIO or UART, invalid distance gate or unsupported pin is rejected.
Review logs if the radar version, settings, acknowledgements or reports fail.
The room widget displays `Unknown` when UART reports are unavailable; GPIO
mode cannot reliably detect disconnection or a powered-off radar.

## Behavior and events

The first valid reading initializes the state without an event. Later, an
absent-to-present change sends `Human detected` (trigger 1). When the radar
reports absence, HCS starts the configured countdown but remains logically
present. A presence report cancels the countdown. Continuous reported absence
until its end sends `Human gone` (trigger 2) once. A zero delay emits the gone
event on the first absence report. The radar's own absence delay comes first,
so the elapsed time since the person leaves is longer than the HCS delay.
In UART mode, expiration is confirmed by the next valid absence report rather
than by a stale reading, adding up to one radar reporting interval.

The reusable `Human present` and `Human absent` conditions use this logical
state. When UART reports are unavailable, conditions fail instead of treating
the sensor as absent; recovery restarts an interrupted absence countdown.

On the event receiver, cause each transition, copy its 64-bit ID from
**Unmapped events**, and add a DigitalEvent mapping to the desired device
action. `Turn on` for detection and `Turn off` for absence are typically more
reliable than toggling both. Event IDs depend on node MAC, device type, slot ID
and trigger ID; changing these can require remapping. Existing DigitalEvent
delivery is queued/retried but not durable through all outages and restarts.

## Installation and calibration

Radar can detect through some walls and doors and can respond to pets, moving
curtains, fans or reflections. Range gates do not define room boundaries.
Adjust mounting orientation and gate settings and test stationary occupants,
an empty room, adjacent rooms, and recovery after power and network failures.
Actual range, delay and firmware behavior must be checked on the specific
board. [Hi-Link datasheet](https://www.tinytronics.nl/product_files/006002_HLK-LD2410S_datasheet.pdf)
and [serial protocol](https://www.tinytronics.nl/product_files/006002_HLK-LD2410S%20serial%20communication%20protocol-V1.00.pdf).
