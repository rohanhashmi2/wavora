# Wavora

**Atmosphere, engineered.**

Wavora is a local-first lighting controller that unifies independently controlled RF lights in a single interface. Built on an ESP32 and a CC1101 radio, it provides browser-based control without modifying the lights or requiring a separate application server or cloud service.

## Dashboard

<p align="center">
  <img src="docs/images/dashboard-desktop.png" width="65%" alt="Wavora desktop dashboard" />
  <img src="docs/images/dashboard-mobile.jpg" width="30%" alt="Wavora mobile dashboard" />
</p>

## Features

- Responsive desktop and mobile dashboard.
- Individual and master power and brightness controls.
- Individual temperature control and global Warm, Neutral and Cool preference.
- Six predefined lighting scenes with scene details.
- Persistent device availability settings.
- Individual and global Resync for recalibrating estimated lighting levels.
- Authenticated local REST API and USB Serial control.
- Automatic Wi-Fi reconnection and mDNS discovery.
- Standalone operation without internet access.

## Supported devices

| Device | Brightness levels | Temperature levels |
| --- | ---: | ---: |
| Corner Right | 7 | 7 |
| Corner Left | 7 | 7 |
| Spiral Lamp | 7 | 7 |
| LED Strip | 11 | 11 |

Each light is independently addressable. Additional RF devices require protocol identification and firmware configuration.

## Architecture

```mermaid
flowchart TD
    Browser[Web browser] -->|Local HTTP| ESP[ESP32 / Wavora]
    Serial[USB Serial] --> ESP
    ESP -->|SPI and RMT| Radio[CC1101]
    Radio -->|433 MHz RF| Right[Corner Right]
    Radio --> Left[Corner Left]
    Radio --> Spiral[Spiral Lamp]
    Radio --> Strip[LED Strip]
```

The ESP32 hosts the dashboard, processes requests, maintains lighting estimates and transmits RF commands through the CC1101. One lighting worker serializes commands from the web interface and USB Serial.

## Hardware and software

- ESP32-WROOM-32 development board.
- CC1101 433 MHz transceiver with antenna.
- Jumper wires and USB data cable.

Follow the [RF engineering reference](docs/rf-reference.md) for wiring. Power the CC1101 at 3.3 V, disconnect USB before rewiring and attach the antenna before transmitting.

| Software | Reference version |
| --- | --- |
| Arduino IDE | 2.3.11 |
| Espressif ESP32 board package | 4.0.0 |
| RadioLib | 8.0.0 (specified dependency; confirm installed version) |

## Getting started

### 1. Configure Wi-Fi

Copy [`firmware/wavora/arduino_secrets.h.example`](firmware/wavora/arduino_secrets.h.example) to `firmware/wavora/arduino_secrets.h` and configure your secured 2.4 GHz network using `SECRET_SSID` and `SECRET_PASS`.

Wi-Fi is optional. Omit the secrets file or leave a definition commented out to build without the networking libraries. USB Serial remains available. Do not share the secrets file or firmware binaries built with real credentials.

### 2. Build and upload

1. Open [`firmware/wavora/wavora.ino`](firmware/wavora/wavora.ino) in Arduino IDE, retaining its neighboring source files.
2. Select **DOIT ESP32 DEVKIT V1** (`esp32:esp32:esp32doit-devkit-v1`).
3. Set **Core Debug Level** to **None**.
4. Select **Verify/Compile**.
5. Select the appropriate USB port and upload when ready.

Verify does not modify the board; Upload writes firmware.

### 3. Configure administrator access

Connect the board directly over USB, close Arduino Serial Monitor and run these commands from the repository root in a trusted, non-logged interactive terminal. Replace the port with the one shown in Arduino IDE.

```sh
python3 tools/admin/admin_usb.py /dev/cu.usbserial-YOUR_PORT status
python3 tools/admin/admin_usb.py /dev/cu.usbserial-YOUR_PORT create
```

Use `create` only when the device reports `unprovisioned`. Confirm the operation with `CONFIRM` and save the generated 256-bit access key in your password manager. Wavora displays it once and stores only its verifier.

See the [administrator guide](tools/admin/README.md) for verification, rotation and forgotten-key recovery. Do not pass keys as command-line arguments or use a network serial bridge.

### 4. Open the dashboard

Open [http://wavora.local/](http://wavora.local/) from a device on the same local network. Sign in with username `admin` and the generated access key as the password.

**HTTP is unencrypted. Use Wavora only on a trusted LAN and never expose it to the public internet.**

If discovery fails, use Serial `net` to inspect connectivity and diagnose mDNS. The numeric IP is for diagnostics; authenticated HTTP requires the `wavora.local` host.

## Lighting scenes

| Scene | Purpose |
| --- | --- |
| Cozy | Relaxed lighting |
| Movie | Reduced lighting for movies |
| Gaming | Lighting for gaming |
| Hangout | General social lighting |
| Late Night | Low-intensity lighting |
| Ambient | Subtle background lighting |

Device display names, room metadata and scene targets are configurable in [`HouseholdConfig.h`](firmware/wavora/HouseholdConfig.h). See the [architecture](docs/architecture.md) for configuration rules and default targets.

## Serial interface

Open Serial Monitor at **115200 baud** with LF or CRLF line endings.

| Command | Action |
| --- | --- |
| `m` | Display command menu |
| `a1` | Turn all enabled lights on |
| `a0` | Turn all enabled lights off |
| `state 1` | Display estimated lighting state for device 1 |
| `devices` | Display device availability |
| `net` | Display network diagnostics |
| `jobs` | Display worker diagnostics |
| `scene cozy` | Activate Cozy |
| `set a b 50` | Set eligible lights to 50% brightness |

Device selectors `1`–`4` address Corner Right, Corner Left, Spiral Lamp and LED Strip. See the [command and recovery guide](docs/radio-recovery.md) for all commands and troubleshooting.

## Limitations

- RF commands do not provide lamp acknowledgment. Lighting state is estimated, not measured.
- Original handheld remotes, missed RF commands and lamp restarts can make estimates stale.
- Resync explicitly recalibrates eligible lighting levels and visibly changes lighting.
- Equal brightness percentages do not imply equal physical light output.
- Disabling a light excludes it from Wavora commands without changing its physical power.

## Repository structure

```text
wavora/
├── firmware/
│   ├── wavora/             # Production firmware
│   ├── legacy/             # Original RF controller
│   └── tests/              # Automated verification
├── tools/
│   ├── admin/              # Administrator provisioning
│   ├── frequency-scanner/
│   ├── pulse-capture/
│   └── web-probe/
└── docs/                   # Technical documentation
```

## Documentation

| Document | Description |
| --- | --- |
| [System architecture](docs/architecture.md) | Firmware, scheduling and state management |
| [Web architecture](docs/web-architecture.md) | REST API, authentication and networking |
| [Design system](docs/design-system.md) | Visual standards and interface behavior |
| [RF reference](docs/rf-reference.md) | Hardware, frequencies and RF protocol |
| [Radio recovery](docs/radio-recovery.md) | Serial commands, calibration and troubleshooting |
| [Testing](docs/testing.md) | Test commands, verification and resource measurements |
| [Administrator guide](tools/admin/README.md) | USB credential provisioning, rotation and recovery |
| [Web probe guide](tools/web-probe/README.md) | Isolated HTTP and HTTPS resource measurements |
| [Contributor instructions](AGENTS.md) | Repository rules, Git policy and verification scope |
