# HomeControlStation architecture

This page is the shortest path from an empty checkout to understanding how the platform, generated integration code, concrete devices, browser UI, and ESP32 UDP network fit together.

## 1. Architecture at a glance

```mermaid
flowchart TB
    Developer["Developer adds a device type"]

    Catalog["DevicesPredefined<br/>inert opt-in packages"]

    subgraph DevicePack["DEVICE PACK — replaceable and extendable"]
        HPP["DeviceName.hpp<br/>Device class and binary contract"]
        CPP["DeviceName.cpp<br/>GPIO, sensor logic, state, services"]
        JSON["DeviceName.json<br/>ID, factory, schedule, config, state, UI"]
        HTML["AdvancedControls.html<br/>optional device-owned popup"]
    end

    subgraph BuildTime["BUILD TIME — PlatformIO pre-build"]
        Clean["Delete include/generated/"]
        Validate["Discover and validate<br/>include/devices/*/*.json"]
        Generate["Generate type registry, factory,<br/>serializers, widgets, defaults,<br/>templates and slot validators"]
    end

    subgraph Platform["PLATFORM — device-independent firmware"]
        OS["OperatingSystem<br/>fixed-rate scheduler"]
        NVM["ConfigProvider + persistent memory<br/>six local configuration slots"]
        DM["DeviceManager<br/>owns vector of Device pointers"]
        DC["DataContainer<br/>signals and callback APIs"]
        DP["DeviceProvider<br/>one public catalog and service API"]
        HTTP["HTTP server<br/>configuration and dashboard"]
        NET["NetworkDriver<br/>Wi-Fi, UDP and OTA"]
        RC["RemoteControl Server or Client"]
        RDM["RemoteDevicesManager<br/>master-side ID translation"]
    end

    subgraph RuntimeDevices["RUNTIME DEVICES — polymorphic instances"]
        Base["Device interface"]
        Instances["OnOff / LED / sensor / future type"]
    end

    Browser["Browser UI"]
    OtherNodes["Other HomeControlStation ESP32 nodes<br/>UDP port 9001"]

    Developer --> HPP
    Developer --> CPP
    Developer --> JSON
    Developer -. optional .-> HTML
    Catalog -->|"copy selected package"| HPP
    Catalog -->|"copy selected package"| CPP
    Catalog -->|"copy selected package"| JSON
    Catalog -. "copy optional template" .-> HTML
    HPP --> Validate
    CPP --> Validate
    JSON --> Validate
    HTML --> Validate
    Clean --> Validate --> Generate
    Generate --> DM
    Generate --> HTTP
    NVM --> DM
    OS --> DM
    DM --> Base --> Instances
    Instances --> DC
    DM --> DC
    DC --> DP
    DP --> HTTP --> Browser
    DP --> RC
    RC --> NET <--> OtherNodes
    RDM --> DP
    RC --> RDM
```

The important boundary is simple:

- **Platform code** knows the `Device` interface, common configuration/state containers, common service payload shapes, and generated registries. It does not construct concrete classes manually.
- **Device code** owns hardware behavior and the meaning of its custom bytes. Its JSON description tells the generators how the platform should construct, schedule, expose, configure, and render it.
- **Generated code** is the compile-time adapter between those two sides. Never edit it manually.

## 2. What happens on every compilation

The scripts are registered as PlatformIO `pre:` scripts in `platformio.ini` and execute before C++ compilation.

```mermaid
flowchart TD
    Start["platformio run"] --> BI["1. generate_build_info.py"]
    BI --> BIO["Write src/build_info.h<br/>timestamp, developer, Git hash"]
    BIO --> Registry["2. generate_device_registry.py"]
    Registry --> Delete["Delete the entire include/generated directory"]
    Delete --> Scan["Scan include/devices/*/*.json"]
    Scan --> Found{"Any active descriptions?"}
    Found -- no --> Fallback["Generate nothing<br/>compile static no-device fallbacks"]
    Fallback --> Compile
    Found -- yes --> Check
    Check{"Every registered description valid?"}
    Check -- no --> Fail["Stop the build with a validation error"]
    Check -- yes --> Core["Generate core device integration"]
    Core --> Config["3. generate_device_config_widgets.py"]
    Config --> ConfigScan["Scan the same device descriptions"]
    ConfigScan --> ConfigOut["Generate configuration-page metadata"]
    ConfigOut --> Compile["PlatformIO discovers and compiles current C++ sources"]
    Compile --> Link["Link firmware.bin"]

    Core --> Types["GeneratedDeviceTypes.hpp"]
    Core --> Factory["GeneratedDeviceRegistry.hpp"]
    Core --> State["GeneratedDeviceStateSerializer.hpp"]
    Core --> Pack["GeneratedDeviceConfiguration.hpp"]
    Core --> Widgets["GeneratedDeviceWidgets.hpp<br/>widgets/Generated*Widget.hpp"]
    Core --> Advanced["GeneratedAdvancedControlTemplates.hpp<br/>GeneratedAdvancedControlsSize.inc"]
    ConfigOut --> ConfigWidgets["GeneratedDeviceConfigWidgets.hpp"]
```

When active descriptions exist, all device-dependent outputs are recreated under `include/generated/`. Deleting or renaming a device cannot leave a stale factory case, widget, or serializer in an incremental build. With an empty concrete-device catalog, `include/generated/` remains absent and the platform uses static no-device fallbacks from `include/devices/fallback/`. The firmware still compiles and treats every received or persisted device type as unknown.

### Active catalog versus predefined catalog

Packages under `DevicesPredefined` are always inert. The device set for a firmware image is the concrete package directories currently copied into `include/devices` and `src/device`. Before building a preset, use the catalog helper to overlay both trees of every wanted package. Activation is additive and copies files rather than linking them, so it neither removes other active packages nor propagates later catalog edits automatically. The registry generator scans only active descriptions, while PlatformIO compiles only active sources under `src`.

For example, an OnOff-only preset contains active `include/devices/OnOffDevice` and `src/device/OnOffDevice` trees copied from the matching predefined overlay. LED device packages also require both trees from the `DevicesPredefined/LedStrip` support package. See `DevicesPredefined/README.md` for exact selection and dependency instructions.

### Inputs and generated consumers

| Device description section | Generated result | Runtime consumer |
|---|---|---|
| `deviceType` | Stable `DevType`, names, known-type lookup | NVM validation, HTTP state |
| `implementation` | Guarded include and factory case | `DeviceManager` |
| `lifecycle.update.schedule` | `cycleIntervalMs` registration metadata | `DeviceManager::cyclic()` |
| `configuration.customBytes` | Browser encoder, defaults, value checks and GPIO claims | HTTP configuration page and `DeviceManager` |
| `state.httpFields` | `DeviceDescription::customBytes` serializer | Dashboard JSON |
| `ui.controls` and `ui.readouts` | Per-device room widget JavaScript | Dashboard renderer |
| `ui.advancedControls` | Embedded HTML pattern and payload sizing | Generic advanced-controls loader |

Optional `implementation.buildGuard` values are resolved by the C++ preprocessor using `SystemDefinition.hpp`. JSON remains the catalog source, while build guards decide whether guarded implementation branches enter a particular firmware image.

## 3. Boot and local-device lifecycle

```mermaid
sequenceDiagram
    participant Main as Arduino setup
    participant OS as OperatingSystem
    participant Config as ConfigProvider
    participant DM as DeviceManager
    participant Registry as Generated registry
    participant Device as Concrete Device
    participant DC as DataContainer
    participant Net as NetworkDriver
    participant Apps as HTTP and RC applications

    Main->>OS: init()
    OS->>Config: load node and NVM configuration
    OS->>DC: publish node role and callbacks
    OS->>DM: init()
    loop six NVM device slots
        DM->>Registry: validate known type, values and GPIO claims
        alt enabled and valid registered type
            DM->>Registry: create(typeId, config, RuntimeContext)
            Registry-->>DM: unique_ptr<Device>
        else unknown, disabled, conflicting, malformed, or empty catalog
            Registry-->>DM: nullptr
        end
    end
    DM->>Device: assign extended memory when required
    DM->>Device: init()
    DM->>DC: publish SIG_LOCAL_COLLECTION
    OS->>Net: connect Wi-Fi or create service AP
    OS->>Apps: start HTTP and RC server/client from node configuration
    OS->>Apps: initialize DeviceProvider
```

After boot, `OperatingSystem::task10ms()` invokes `DeviceManager::cyclic()` every 10 ms. The manager uses generated scheduling metadata:

```mermaid
flowchart LR
    Tick["10 ms manager tick"] --> Each["For each Device instance"]
    Each --> Schedule{"cycleIntervalMs"}
    Schedule -- "0" --> Run["device.cyclic() every manager tick"]
    Schedule -- "> 0 and elapsed" --> Run
    Schedule -- "not elapsed" --> Skip["skip this tick"]
    Run --> State["device updates its internal state"]
    State --> Publish{"1 second elapsed?"}
    Skip --> Publish
    Publish -- yes --> Desc["collect DeviceDescription values"]
    Desc --> Local["SIG_LOCAL_COLLECTION"]
```

The one-second state publication is independent of the device's own acquisition interval. A sensor may acquire once per minute while the dashboard and UDP node hash continue using the latest state.

### Local configuration, persistence, and restart

The `/localDevices` page renders common slot fields plus generated controls for every active type. When a slot changes to another type, controls use schema `default` values rather than unrelated zero-filled bytes. Defaults are presentation values until Save; stored values are preserved when rendering an existing slot of the same type.

Configuration replacement is transactional across all six slots:

```mermaid
sequenceDiagram
    participant Browser
    participant HTTP as HTTP handler
    participant DM as DeviceManager
    participant Registry as Generated validator
    participant OS as OperatingSystem
    participant Config as ConfigProvider
    participant PM as PersistentMemoryAccess

    Browser->>HTTP: submit six slots and 20 custom bytes each
    HTTP->>DM: setLocalSetupViaJson(payload)
    DM->>DM: validate JSON types, IDs, names and exact lengths
    loop every enabled slot
        DM->>Registry: validateConfiguration(slot, claimed GPIO map)
        Registry->>Registry: check known type, bounds/options,<br/>GPIO range, ADC role and conflicts
    end
    alt any slot invalid
        DM-->>HTTP: false; retain current RAM mirror
        Note over DM,OS: no restart is scheduled
    else complete set valid
        DM->>DM: replace configuration RAM mirror
        DM->>OS: schedule reset after response delay
        OS->>DM: deinit()
        DM->>Config: write six device blocks to merged RAM mirror
        OS->>Config: deinit() last
        Config->>PM: save merged image and safe-shutdown flag
        PM->>PM: commit full-width checksum
        OS->>OS: ESP.restart()
    end
```

Generated GPIO ownership is global to all enabled local slots. Required pins must fit the current ESP32-S3 target (`0..48`, excluding `22..32`), optional fields may use `255`, and no two claimed fields may share a GPIO. A common field marked `hardwareRole: "adc"` is restricted to Wi-Fi-safe ADC1 GPIO `1..10`. Device-specific numeric bounds and select options are generated from JSON. More complex relationships and all service payloads remain the responsibility of C++.

The same generated validation runs while restoring NVM, before device construction. A malformed or conflicting persisted slot is skipped, so it cannot initialize GPIO hardware; valid later slots can still load because GPIO claims are transactional per slot. Type IDs and byte layouts are permanent deployed contracts: changing their meaning requires an explicit migration rather than silently reusing existing NVM bytes.

### Scheduled restarts

Each node runs `SafeResetManager` in the OS's 100 ms task. The first eligibility
check is due after 30 hours of uptime. The manager uses the ESP32's monotonic
timer, so the node can restart at any time of day, including before its clock is
synchronized.

The manager reads the local device IDs from `SIG_LOCAL_COLLECTION` and calls
`DEVSERVICE_ESP_RESET_ALLOWED` through `SIG_LOCAL_DEVICE_SERVICES.serviceCall_set3`.
`DeviceManager` dispatches the query to the live instance on that node. Each
supporting device writes a single byte to the output buffer. `SERV_SUCCESS` with
`1` permits the restart, `SERV_SUCCESS` with `0` vetoes it, and
`SERV_NOT_SUPPORTED` lets the manager continue to the next device.

`OnOffDevice`, `LedWS1228bDeviceType`, `SegmentedLedStripWS2812`, and
`WarmColdLedStrip` veto while on or completing a power transition. Any active
segment can veto on a segmented strip. The warm/cold strip applies temperature
changes immediately and tracks the brightness transition during a power fade.

The manager stops at the first veto, unexpected service result, or unavailable
local service data. It waits 20 minutes and then starts a new pass over the
local collection. If all devices permit the restart, the OS starts a 500 ms
countdown and checks the devices again before committing to the restart. A veto
during that final check starts the same 20-minute wait. Explicit restart
requests, including configuration and firmware updates, use the regular OS
reset path.

### Restart reasons

`CBK_RESET_DEVICE` carries a delay in milliseconds and a `RestartReason`.
The OS saves the pending reason when it begins the restart. The first formerly
reserved byte of the 244-byte `ConfigData` holds the reason, so existing
configuration and device block offsets stay the same. Read the recorded value
through the DataContainer callback `CBK_GET_LAST_RESET_REASON`. A boot without a recorded
intentional software restart reports `Unknown` (0).

Arduino OTA and web firmware updates use the same OS reset path. A factory
reset saves a fresh, unconfigured image with the factory-reset reason and
clears the device and extended-memory data in the same commit.

## 4. One public device catalog

`DataContainer` is the in-process message bus. Components publish typed values and callback APIs under shared signal IDs rather than including each other's concrete implementations.

| Callback | Provider | Use |
|---|---|---|
| `CBK_GET_CURRENT_TIME` | `TimeMaster` | Supplies an `RtcTime` for digital-event timestamps. Events can still be queued before the callback is available. |
| `CBK_GET_KNOWN_DISPLAYS` | `DisplayServer` | Supplies a snapshot of discovered `DisplayInfo` records to the Display terminals page. |
| `CBK_STAGE_DIGITAL_EVENT_CONFIG` | `DigitalEventReceiver` | Copies mappings and enabling conditions to the NVM RAM mirror. HTTP commits the mirror after staging. |
| `CBK_GET_CREDENTIALS_ROLLOUT_STATUS_JSON` | `ConfigProvider` | Returns credentials rollout status to HTTP. The provider delegates to `CredentialsRollout`. |
| `CBK_GET_FIRMWARE_VERSIONS_JSON` | `SoftwareUpdater` | Returns the firmware release list to the web update panel. |
| `CBK_GET_KNOWN_REMOTE_NODE_COUNT` | `RemoteDevicesManager` | Counts occupied remote-node slots, including saved mappings for offline nodes. |
| `CBK_RESET_REMOTE_NODE_LAYOUT` | `RemoteDevicesManager` | Clears and commits the master’s layout, then schedules a restart with reason `RemoteNodeLayoutReset`. |

```mermaid
flowchart LR
    DM["DeviceManager"] -->|"local descriptions"| Local["SIG_LOCAL_COLLECTION"]
    RCS["RemoteControlServer"] -->|"raw remote descriptions"| Tunnel["SIG_RC_DEVICES_INTERNAL_TUNNEL"]
    Tunnel --> RDM["RemoteDevicesManager"]
    RDM -->|"globally mapped remote IDs"| Remote["SIG_REMOTE_COLLECTION"]
    Local --> Provider["DeviceProvider"]
    Remote --> Provider
    Provider -->|"merged catalog"| All["SIG_DEVICE_COLLECTION"]
    Provider -->|"unified service functions"| API["SIG_DEVICE_SERVICES"]
    All --> HTTP["HTTP dashboard"]
    API --> HTTP
    All --> Hash["runtime node hash"]
```

Local device IDs are retained. On a master, `RemoteDevicesManager` maps each remote `{node MAC, node-local device ID}` to a stable public ID range. `DeviceProvider` remembers whether each public ID is local or remote and routes every common service call accordingly.

Only the master shows **Known remote nodes** and **Reset remote layout** in its **System info** card. The existing `GET /lastDigitalEvent` Settings poll includes the count. A service-mode `POST /lastDigitalEvent?remoteLayout=reset` clears the layout and pauses mapping updates until the master restarts. Rediscovery can assign different public device IDs and invalidate automated events or button mappings that used the previous IDs. The Settings page asks for confirmation before submitting the reset.

## 5. ESP32 UDP network flow

Every ESP32 runs the same platform. Node configuration independently selects whether HTTP is enabled and whether the node is the UDP **RC server (master)** or **RC client (slave)**. UDP remote-control frames use port `9001`.

### Discovery, state synchronization, and health monitoring

```mermaid
sequenceDiagram
    participant M as Master RC Server
    participant MN as Master NetworkDriver
    participant SN as Slave NetworkDriver
    participant S as Slave RC Client
    participant SD as Slave DeviceProvider
    participant RDM as Master RemoteDevicesManager
    participant UI as Master HTTP UI

    M->>MN: broadcast REQUEST_NODE_INITIAL_DATA
    MN-->>SN: UDP port 9001
    SN->>S: route RC frame
    S->>SD: read SIG_DEVICE_COLLECTION and runtime hash
    S-->>M: RESPONSE_NODE_INITIAL_DATA<br/>MAC, hash, device count
    M->>M: register node by MAC and IP
    M->>S: REQUEST_NODE_DETAILED_DATA_FROM_SPECIFIC_SLAVE
    loop one frame per published device
        S-->>M: RESPONSE_NODE_DETAILED_DATA_FROM_SPECIFIC_SLAVE<br/>serialized DeviceDescription
    end
    M->>RDM: SIG_RC_DEVICES_INTERNAL_TUNNEL
    RDM->>RDM: map node-local IDs to master-visible IDs
    RDM->>UI: SIG_REMOTE_COLLECTION joins public catalog

    loop keep-alive operation
        M->>S: REQUEST_KEEP_ALIVE
        S-->>M: RESPONSE_KEEP_ALIVE with MAC and runtime hash
        alt hash changed
            M->>S: request detailed descriptions again
            S-->>M: refreshed DeviceDescription frames
            M->>UI: update merged catalog
        end
    end

    opt slave sees no master activity
        S->>M: broadcast DISCOVER_ME_MESSAGE
        M->>S: REQUEST_NODE_INITIAL_DATA
    end
```

An undiscovered slave broadcasts `DISCOVER_ME_MESSAGE` immediately and every 500 ms until discovery completes. The master responds in every discovery state and can collect detailed device data during its initial discovery window. Once the device list is complete, the master unicasts `NODE_DISCOVERY_COMPLETE` with the slave MAC; repeated discovery requests let it resend a lost confirmation. A slave resumes rapid discovery after 45 seconds without master activity. Older masters do not send the confirmation, so the slave also accepts a keep-alive following a detailed-data request as a legacy compatibility fallback; this cannot prove that every description was received.

The master periodically broadcasts discovery even after entering keep-alive mode, so legacy slaves can join an already running network. A changed slave runtime hash triggers detailed-data refresh rather than continuous transmission of every state byte.

The runtime hash is an order-sensitive 16-bit CRC over configuration and device descriptions, including all state bytes. A service response with a changed hash also schedules a full slave refresh, since the response contains only one device. The compact hash can still collide.

The master removes a node and its remote devices after more than 80 seconds without valid node activity. Initial and detailed discovery data, keep-alive responses, and matching RC responses count as activity; outgoing requests do not. Node-list and device-list signals are both updated on removal.

### User command to a local or remote device

```mermaid
sequenceDiagram
    participant B as Browser or platform application
    participant DP as Master DeviceProvider
    participant Local as Master DeviceManager
    participant RDM as RemoteDevicesManager
    participant RCS as Master RC Server
    participant RCC as Slave RC Client
    participant SDP as Slave DeviceProvider
    participant SDM as Slave DeviceManager
    participant D as Device

    B->>DP: service(publicDeviceId, service, parameters)
    alt public ID is local
        DP->>Local: common DeviceServicesAPI
        Local->>D: virtual service overload
        D-->>B: result
    else public ID is remote
        DP->>RDM: common DeviceServicesAPI
        RDM->>RCS: queue RcRequest with node MAC and local ID
        RCS-->>RCC: UDP RC_REQUEST
        RCC->>SDP: dispatch SERVICE_CALL_REQ
        SDP->>SDM: SIG_LOCAL_DEVICE_SERVICES
        SDM->>D: virtual service overload
        D-->>SDP: result and updated description
        SDP-->>RCS: UDP RC_RESPONSE
        RCS->>RDM: correlate request ID and type
        RDM-->>DP: complete pending service
        RDM->>RCS: update cached slave description and hash
        DP-->>B: result
    end
```

The service overloads are common transport shapes:

- `serviceCall_NoParams`: command only.
- `serviceCall_1`: small byte parameters.
- `serviceCall_2`: floating-point parameters.
- `serviceCall_3`: opaque variable-size bytes, including generic advanced controls and extended data.

Device-specific byte interpretation stays in the concrete device implementation and, for browser popups, its device-owned HTML controller.

### Display terminal and local device control

The `DisplayS34inch` PlatformIO environment builds the Guition 480×480 UI in
this repository, on top of the normal HCS operating system and device manager.
The display role runs `DisplayClient` rather than `DisplayServer`; it does not
prevent the node from hosting its own configured GPIO devices or selecting
Master/Slave operation.

The client reads `SIG_LOCAL_COLLECTION` after OS initialization and places
those devices first in the UI. It merges the synchronized master device list
after local devices. Local toggle, brightness, color-temperature, and LED-slot actions call
`SIG_LOCAL_DEVICE_SERVICES` directly, so they do not depend on a master
connection. `DeviceManager` publishes local state changes through the existing
device-description and remote-control synchronization path.

The WarmColdLedStrip tile toggles the light on a short press. A long press opens
brightness and color-temperature sliders; the latter runs from warm on the left
to cold on the right, reversing the device service's 100=warm, 0=cold scale.
Remote temperature changes use the `SET_COLOR_TEMPERATURE` display action, so
both the terminal and master firmware need this protocol action. Room navigation
arrows are shown only when the merged device list contains multiple rooms.

When the master sends a device list, `DisplayServer` excludes entries whose
device MAC matches the requesting display's MAC. State updates and action
responses carry the device MAC so same-numbered local and remote IDs remain
distinct; state changes for a display's own devices are not sent back to that
display. After 15 seconds without protocol activity, a non-interactive warning
covers only the display's top bar. Local controls remain visible and actionable,
and the warning clears after communication resumes.

The top-left app-bar switch toggles the whole current room and is driven only
by the master. `DisplayServer` computes a per-room state from
`SIG_DEVICE_COLLECTION` using the web UI rule (`isEnabled == 1` is on, `0` is
off, `2`/`3` are non-switchable) and sends it as `ROOM_STATE_CHUNK` on list
sync, whenever the device collection changes the result, and with each
keep-alive. A tap sends `ROOM_TOGGLE_REQUEST`; the server picks the direction
(any device on turns the room off, otherwise on) and calls
`DEVSERVICE_ROOM_STATE_CHANGE`, as the web room toggle does. The switch is dimmed
and inactive for rooms with only non-switchable devices, unknown rooms, or when
the master is offline. Local devices are ignored by this feature.

Source map: `src/os/app/display/DisplayClient.cpp`,
`src/os/app/display/DisplayServer.cpp`, `src/os/app/display/DisplayRuntime.cpp`,
and `src/display/HomeControlScreen.cpp`.

### Firmware updates

The service-mode configuration UI links to a target-aware software updater.
`SoftwareUpdater` fetches a manifest from
`<HCS_UPDATE_SERVER>/software/<target>/manifest.json`; the build target selects
`s3-c1`, `s3-supermini`, or `s3-display4inch`. A release supplies a firmware
path, byte size, and SHA-256 digest. The updater uses the configured CA to
validate TLS, checks the downloaded size and digest, writes the image to the
inactive OTA partition, and exposes progress and status to the web UI. The user
must confirm restart after a successful install.

ArduinoOTA is a separate update path. It writes the inactive application slot,
then schedules the normal shutdown and restart rather than rebooting immediately.
The SuperMini partition table provides two `0x1F0000`-byte OTA slots. An OTA
upload does not replace the partition table already installed on the device;
older devices may require a separately planned serial partition migration.

The service-mode endpoints are `/softwareUpdateVersions`,
`/softwareUpdateStatus`, `/softwareUpdateInstall&<version>`, and
`/softwareUpdateRestart`. The update server base URL is configured by
`HCS_UPDATE_SERVER` in `platformio.ini`. Core implementation:
`src/os/drivers/softwareupdater.cpp` and
`src/os/app/http/requestCallbacks/constantHandlers.cpp`.

## 6. Adding a new device type

Create matching active include and source directories:

```text
include/devices/MyDevice/
├── MyDevice.hpp
├── MyDevice.json
└── AdvancedControls.html       # optional

src/device/MyDevice/
└── MyDevice.cpp
```

Ready-made packages are not active in a clean checkout. Select only the required entries from `DevicesPredefined` and copy both their `include/` and `src/` overlays before building. When a newly developed package is ready for reuse, store both path trees under `DevicesPredefined/MyDevice`.

Then follow this flow:

```mermaid
flowchart TD
    A["1. Choose a stable unique type ID<br/>never use 255"] --> B["2. Implement MyDevice : public Device"]
    B --> C["3. Implement init, cyclic, description,<br/>identity, memory and service behavior"]
    C --> D["4. Describe constructor arguments and<br/>optional build guard in MyDevice.json"]
    D --> E["5. Describe schedule, configuration bytes,<br/>state fields, services and room UI"]
    E --> E2["6. Declare safe field defaults,<br/>bounds and GPIO/ADC roles"]
    E2 --> F{"Advanced popup required?"}
    F -- no --> G["7. Run platformio run"]
    F -- yes --> H["Add device-owned HTML controller<br/>and fixed or bounded payload size"]
    H --> G
    G --> I{"Generator validation passes?"}
    I -- no --> J["Fix the reported schema, file,<br/>ID, layout or payload problem"]
    J --> G
    I -- yes --> K["Factory, scheduler, HTTP configuration,<br/>state JSON and widgets are connected"]
    K --> L["Configure a local NVM slot through<br/>the HTTP device-management page"]
    L --> M["Build the catalog into the master and<br/>every slave that may host that type"]
    M --> N["Slave publishes it; master discovers it;<br/>dashboard renders and controls it"]
```

### Device implementation responsibilities

The class derives from `Device` and owns:

- GPIO/bus/sensor setup in `init()`.
- Non-blocking periodic work in `cyclic()`; its invocation interval comes from JSON.
- `DeviceDescription`, including common fields and documented custom state bytes.
- Supported `service()` overloads and validation of their payloads.
- Optional extended-memory length and use.
- The binary contract shared with its optional advanced-controls HTML controller.

### JSON responsibilities

Use `include/devices/device.schema.json` and a predefined description such as `DevicesPredefined/OnOffDevice/include/devices/OnOffDevice/OnOffDevice.json` as references. At minimum, verify:

1. `deviceType.enumValue` is stable and unique; `255` is reserved.
2. `implementation.header` and `implementation.source` point to real files.
3. `implementation.factory.arguments` matches an allowed generated runtime argument list.
4. `implementation.manager.registered` is `true` for a constructible device.
5. `lifecycle.update.schedule` is either every manager cycle or a fixed positive interval.
6. Configuration-byte offsets and state-byte offsets match the C++ implementation.
7. HTTP state fields describe how custom state bytes become browser JSON.
8. UI controls reference services actually implemented by the class.
9. Advanced-control fixed or maximum dynamic payload size does not exceed 391 bytes.
10. C++ `static_assert` checks any packed binary layout shared with HTML.
11. Every nonzero-constrained generated control has a safe `default`.
12. GPIO fields declare valid bounds and optionality; ADC common pins use `hardwareRole: "adc"`, and conditional GPIOs use `claimWhen` when needed.

### Digital-event actions

Digital events map one external 64-bit event ID to one action on one concrete device. Room targets are not supported. The `/digBtn` page obtains the target device type from `DeviceDescription` and shows only that type's `digitalEventActions` entries.

Each device JSON may declare named, fixed actions:

```json
"digitalEventActions": [
    { "id": 21, "label": "Turn on", "service": "DEVSERVICE_STATE_SWITCH", "parameters": { "a": 1 } },
    { "id": 23, "label": "Toggle", "service": "DEVSERVICE_STATE_SWITCH", "toggleState": true }
]
```

The generator accepts only implemented `serviceCall_1` services because a mapping persists only an action ID, not a variable payload. Values `a` through `e` are fixed bytes copied into `ServiceParameters_set1`; `toggleState` derives `a` from the current device state when the action is attempted. Variable-sized `serviceCall_3` operations must be represented by a device-owned preset service or another compact `serviceCall_1` command.

The NVM contract is fixed. Blocks `e_BLOCK_DIGITAL_EVENT_1` through `e_BLOCK_DIGITAL_EVENT_6` and the packed six-byte record must not move or grow. Its byte layout is `mappingId`, `uint32_t deviceId`, `actionId`. Legacy byte-zero values `11` (room) and `12` (device) are reserved: room mappings are ignored, while legacy device mappings are assigned a new mapping ID in RAM and retain action IDs `21`/`22`/`23`. New mapping IDs therefore never use `11` or `12`.

### Enabling conditions

Settings exposes `/enablingConditions`, where up to 20 reusable conditions can be assigned a stable condition ID, a device, and one device-owned predicate. A DigitalEvent mapping may reference up to three condition IDs. Before executing its queued action, the receiver requests `DEVSERVICE_CHECK_ENABLING_CONDITION` from each selected device and waits asynchronously for the one-byte boolean response. The same service route supports local and remote devices. The relationship is logical AND; a false result, failed service, unknown condition, missing device, or unsupported predicate fails closed and abandons that mapping execution. A mapping without conditions remains unconditional.

Device predicates are declared under `enablingConditions` in the device JSON and generated into `GeneratedEnablingConditions.hpp`. Supported state sources are `isEnabled`, a single `customBytes[N]`, or a byte span containing a native `float32`; comparisons are equality, less-than, greater-than, and inclusive range. Each supporting device handles the common condition service and supplies state captured at request time. Sensor implementations may perform an immediate hardware sample before invoking the generated predicate evaluator. Remote responses use the existing `serviceCall_3` output-buffer transport, so the event task remains non-blocking while it waits.

Remote nodes running firmware from before the condition-service protocol reject this request. For those nodes only, the master evaluates the same JSON predicate against the node's last advertised `DeviceDescription` and suppresses the expected unsupported-service warning. This preserves existing installations while upgraded nodes use live service evaluation.

The persistent layout retains legacy blocks 0-27 unchanged and appends condition definitions in blocks 28-30 and mapping assignments in blocks 31-33. Compile-time assertions guard the block count, append boundaries, record sizes, and configuration size.

The original DigitalEvent blocks remain unchanged. Three appended `e_BLOCK_ENABLING_CONDITIONS_*` blocks persist 20 six-byte definitions, and three appended `e_BLOCK_DIGITAL_EVENT_CONDITIONS_*` blocks persist up to 21 four-byte mapping assignments. Extended device memory is capped at 1200 bytes to reserve NVS capacity for reliable atomic updates and fixed platform tables.

### Event delivery and action scheduling

The master keeps bounded in-memory event and action queues. Mappings for one device execute in order; a busy or pending device does not prevent other devices from progressing. A service that remains busy without accepting a request times out after 30 seconds; an accepted asynchronous request is polled until its completion. Remote event actions use a local owner token so another caller cannot consume their completion; this does not change remote-control packets. Recent mapping states and failures appear on the Unmapped Events page and failures are logged/notified. Success means the service reported success, not that physical hardware was verified. Queues and history are not replayed after reboot.

Legacy nodes retain event messages 100/102 and event-ID-only acknowledgment 101. Updated slaves probe the master with message 103 (four-byte session ID) and use the enhanced protocol only after an updated master replies with 104 containing the same session ID. Message 105 contains session ID (4 bytes), occurrence sequence (4), event ID (8), and optional source (up to 31); message 106 acknowledges the first eight bytes. Integer fields use the existing native little-endian ESP32 encoding. The master acknowledges only after admitting the occurrence, and keeps a bounded 128-occurrence deduplication history in RAM. Updated senders retry the same occurrence up to eight times at two-second intervals, then report failure. Legacy senders and masters retain their existing formats and retry behavior. Neither protocol guarantees delivery, execution, or exactly-once behavior across lost acknowledgments, history eviction, or reboot.

OnOffDevice and WarmColdLedStrip restore their last nonzero brightness when switched back on during the current run. An uninitialized LED strip reports failure instead of reporting a successful switch.

RFManager polls the interrupt-driven receiver in a dedicated task and queues timestamped frames for the main loop. The main loop handles learning and fires DigitalEvents; a 200 ms reception gap completes a press, 600 ms distinguishes long presses, and the existing 2 s cooldown remains in effect. Queue overflow is logged and the incomplete press is discarded.

The **RF Buttons** card in `/config` reads the learned-button count and learning state from `SIG_RF_BUTTONS_CTRL_API`. The receiver starts in its idle state. **Start RF Learning** opens the `TIMEOUT_RF_BUTTON_LEARNING_MS` window (30 seconds) and ends early when a button is learned or recognized as already known. **Clear all RF buttons** cancels learning and clears the local registry. Learning and clearing stage the RF blocks and commit through `CBK_COMMIT_NVM_DATA`. The existing two-block storage layout holds up to 12 complete button records.

The Settings page uses its existing one-second `GET /lastDigitalEvent` poll for both the event and the RF fields `RfButtonCount`, `RfLearningActive` and `RfAvailable`. On-demand actions use `POST /lastDigitalEvent?rf=start` and `POST /lastDigitalEvent?rf=clear`, with the same service-access check and the updated status in the response.

### RTC events

Settings exposes `/rtcEvents`, where up to ten user-defined schedules generate ordinary source-aware DigitalEvents with source `TimeMaster`. Event IDs are entered as decimal strings so the browser never converts 64-bit values through JavaScript's limited integer representation. A generated RTC event follows the same mapping, enabling-condition, local/remote action, and Unmapped Events paths as RF and device-generated events.

TimeMaster supports four recurrence modes:

- **One shot** fires at or after its selected local date and minute, then removes itself from RAM and commits the shortened table immediately.
- **Every N hours** repeats every 1-168 hours from a selected local date and time.
- **Every day** fires at a selected local time.
- **Selected weekdays** fires at a selected local time on any selected Sunday-Saturday day.

Evaluation begins only after the node has synchronized with NTP at least once. TimeMaster evaluates at most once per epoch minute, preventing its 10 ms application cycle from generating duplicates. Recurring events are not replayed for minutes missed while powered off; an overdue one-shot fires once after valid time becomes available.

Each schedule is a compile-time-checked 16-byte record containing the 64-bit event ID, wall-clock anchor, hour interval, recurrence mode, and weekday mask. TimeMaster stores ten records in its own versioned, checksummed 170-byte NVS blob under the `rtc_events` namespace. Saving an RTC table and removing a fired one-shot update only this small blob; neither operation rewrites or moves ConfigProvider's standard image or device extended memory.

The ConfigProvider layout remains the deployed 34-block condition layout. With the 244-byte `ConfigData`, its standard EEPROM image remains 1950 bytes including framing and checksum. The 1200-byte extended region starts at byte 1950, producing a 3150-byte EEPROM blob. Original 28-block images retain their existing atomic migration path from extended base 1650. Keeping RTC persistence separate and limiting extended memory leave enough headroom in the 16 KB NVS partition for old and new blob generations during atomic updates.

Hardware target identity is assigned by the PlatformIO build target, not by the user. `ESP32-S3-c1`, `ESP32-S3-SuperMini`, and `ESP32-S3-4InchDisplay` use stable persisted type values, while a separate initialization marker distinguishes a virgin device from a configured device. Firmware updates migrate legacy type values and preserve Wi-Fi, Master/Slave, device-slot, and extended-memory configuration without requiring a new setup.

### Event occurrence and compatibility

An event occurrence consists of a 64-bit event ID and a human-readable Source. Platform producers use the source-aware callback `CBK_FIRE_DIGITAL_EVENT_WITH_SOURCE`; the original `CBK_FIRE_DIGITAL_EVENT` callback remains available and assigns a legacy source.

Network compatibility is additive:

- Message ID `100` retains its exact legacy payload: one transmission byte followed by the 64-bit event ID.
- Message ID `102` carries the same prefix followed by 1-31 source bytes.
- Message ID `101` confirmations remain the original 64-bit event ID payload for both forms.
- New receivers accept both event message IDs. Old software can therefore continue sending events without modification.
- A source-aware transmitter sends `102` first and an unchanged `100` companion with the same transmission byte. New receivers deduplicate the companion; old receivers ignore `102` and execute `100`.

Retries are deduplicated by sender IPv4 address plus transmission byte, allowing different nodes to generate events at nearly the same time. A global event debounce is intentionally not used.

When an occurrence has no mapping, the receiver stores it in a newest-first, ten-entry RAM list instead of creating a UI notification. The list is not persisted and clears on reboot. Settings exposes it at `/unmappedEvents`, where the user can copy an ID and configure it at `/digBtn`. Saving the mapping table removes every occurrence whose event ID is present in the final validated mapping set; rejected rows do not clear history.

### Device-generated events

Device JSON may declare `digitalEventTriggers`, each with a stable one-byte `id` and a label. A matching `fireDeviceEvent` factory argument injects `std::function<void(uint8_t)>` into that device. `GeneratedDigitalEventTriggers.hpp` validates the trigger and derives its 64-bit event ID with FNV-1a over:

1. the node MAC address;
2. the stable device type;
3. the configured device instance ID;
4. the stable trigger ID.

The configured device name becomes Source. This keeps event identity unique across nodes and multiple same-type sensors without exposing network code to device implementations. The legacy raw `fireDigitalEvent` factory argument remains supported for existing packages.

### Network deployment rule

The UDP protocol transports numeric type IDs and `DeviceDescription` bytes, not C++ implementations or JSON metadata. Therefore:

- A slave needs the generated factory and concrete implementation to instantiate the physical device.
- The master needs the same JSON-derived state and widget metadata to understand and render that remote type.
- The safest deployment is to build the same device catalog into all HomeControlStation nodes, then use NVM slot configuration to select which physical devices each node actually instantiates.

## 7. Source map

| Concern | Primary source |
|---|---|
| Build script ordering | `platformio.ini` |
| Device registry generation | `extra/generate_device_registry.py` |
| Configuration widget generation | `extra/generate_device_config_widgets.py` |
| Device metadata schema | `include/devices/device.schema.json` |
| Generic device abstraction and services | `include/devices/device.hpp` |
| Compile-time optional hardware | `include/SystemDefinition.hpp` |
| NVM restoration, factory use and scheduling | `src/os/app/devicemanager.cpp` |
| Scheduled restart eligibility and final check | `src/os/app/SafeResetManager.cpp` and `src/os/HomeStation_os.cpp` |
| In-process signals and APIs | `include/os/datacontainer/signals.hpp` |
| Public local/remote device routing | `src/os/app/deviceProvider.cpp` |
| Digital-event action registry | `include/generated/GeneratedDigitalEventActions.hpp` |
| Device event trigger registry and ID derivation | `include/generated/GeneratedDigitalEventTriggers.hpp` |
| Device enabling-condition registry and evaluator | `include/generated/GeneratedEnablingConditions.hpp` |
| Digital-event mapping and NVM compatibility | `src/os/app/DigitalEvent/DigitalEventReceiver.cpp` |
| Wi-Fi, UDP dispatch and OTA | `src/os/drivers/networkdriver.cpp` |
| HTTP-triggered firmware updates | `src/os/drivers/softwareupdater.cpp` and `src/os/app/http/requestCallbacks/` |
| Guition 4-inch display client and UI | `src/os/app/display/DisplayClient.cpp`, `src/os/app/display/DisplayRuntime.cpp`, and `src/display/` |
| Master discovery and RC transport | `src/os/app/remoteControl/remotecontrolserver.cpp` |
| Slave discovery responses and RC handling | `src/os/app/remoteControl/remoteControlClient.cpp` |
| Master remote ID mapping | `src/os/app/RemoteDevicesManager.cpp` |
| HTTP server and dashboard | `src/os/app/http/` and `include/os/app/http/` |
| Predefined device examples | `DevicesPredefined/` (OnOff, button, DHT, LED, blind, contact, gate, and aquarium packages) |
| Preset selection instructions | `DevicesPredefined/README.md` |

## 8. Timing and limits quick reference

| Item | Current behavior |
|---|---|
| Network driver task | Every 2 ms |
| Device, provider, and RC task | Every 10 ms |
| HTTP server task | Every 100 ms when enabled |
| Local description publication | Every 1 second |
| Scheduled restart eligibility | After 30 hours of node uptime |
| Scheduled restart retry and countdown | Retry after 20 minutes if blocked. Recheck after a 500 ms countdown before restarting. |
| Browser full device refresh | Every 1 second |
| Master discovery retry during normal operation | Every 30 seconds |
| Master keep-alive scheduling | Requests are considered every 2.3 seconds; each node is rate-limited by its own request timestamp |
| Local NVM device slots | 6 |
| Configuration custom bytes per slot | 20 |
| Required GPIO range | `0..48`, excluding ESP32-S3 `22..32`; claimed assignments must be unique |
| Wi-Fi-safe ADC role | ADC1 GPIO `1..10` |
| Reserved unknown device type | 255 |
| Device description custom bytes | 50 |
| Generic advanced-control payload | Maximum 391 bytes |
| Reusable enabling conditions | 20 |
| Conditions per DigitalEvent mapping | 3, combined with logical AND |
| Extended device memory | 1500 bytes total |

---

**Mental model:** JSON describes integration, defaults, and hardware claims; generated code connects and validates it; `DeviceManager` transactionally persists and owns local instances; `DataContainer` distributes state and APIs; `DeviceProvider` hides local-versus-remote routing; and the RC server/client pair carries the same service and description model across UDP.
