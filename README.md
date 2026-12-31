# Glasses for the Blind

An embedded assistive system designed to help visually impaired users detect nearby obstacles through audio feedback.

The project runs on a Raspberry Pi 5 and uses an ultrasonic distance sensor, Bluetooth audio output, and GPIO-controlled peripherals.

## Features

- **Distance Measurement:** Periodic distance measurements using an HC-SR04 ultrasonic sensor.
- **Audio Warnings:** Beep-based warnings whose duration changes according to the measured distance.
- **Bluetooth Audio:** Discovery, selection, and connection of Bluetooth audio devices.
- **Physical Pairing Control:** A button initiates a new Bluetooth audio device search.
- **Status Indicator:** An LED indicates that a Bluetooth device search is in progress.
- **Multithreaded Design:** Separate threads handle sensor measurements, warning generation, button events, and LED control.

## Hardware

- Raspberry Pi 5
- HC-SR04 ultrasonic distance sensor
- Bluetooth audio device (e.g. Bluetooth headphones)
- Push button
- LED and current-limiting resistor

### GPIO Connections

The application uses BCM GPIO numbering.

| Component | Raspberry Pi GPIO |
|---|---:|
| Ultrasonic sensor TRIG | GPIO 23 |
| Ultrasonic sensor ECHO | GPIO 24 |
| Push button | GPIO 26 |
| Status LED | GPIO 16 |

*Note: The HC-SR04 ECHO output is typically 5V. A voltage divider or suitable level shifter must be used to protect the Raspberry Pi's 3.3V GPIO input.*

## Software Architecture

The application is written in C and organized into functional modules:

| Module | Responsibility |
|---|---|
| `main.c` | Application entry point |
| `app.c` | Application lifecycle, shared state, and thread management |
| `sensor.c` | Ultrasonic sensor interface and distance measurement |
| `warning.c` | Warning logic and beep duration calculation |
| `audio.c` | Audio playback using ALSA |
| `bluetooth.c` | Bluetooth device discovery and connection |
| `bluetooth_common.c` | Shared Bluetooth functionality |
| `button.c` | Button event handling |
| `led.c` | Status LED control |

The application uses POSIX threads for concurrent operation and synchronization primitives to coordinate shared state between threads.

## Configuration

Hardware pins and operating parameters are defined in:

```text
include/config.h
```

Some configurable parameters include:

- Valid sensor measurement range: 2–400 cm.
- Warning distance range: 10–150 cm.
- Sensor measurement interval.
- Minimum and maximum beep duration.
- GPIO assignments and timing parameters.

## Dependencies

The application relies on the following software components:

- GLib / GIO – D-Bus communication with BlueZ.
- BlueZ – Bluetooth management.
- BlueALSA – Bluetooth audio integration with ALSA.
- ALSA – Audio playback.
- libgpiod – GPIO access.
- POSIX threads – Concurrent execution and synchronization.

## Building

The application can be built independently using the provided Makefile:

```bash
make
```

The Makefile supports external toolchain configuration through command-line variables, allowing it to use Buildroot's cross-compilation toolchain when building as a Buildroot package.

For the complete Raspberry Pi 5 system configuration and build instructions, see:

[Buildroot Raspberry Pi 5 – Glasses Configuration](https://github.com/shaii120/buildroot-rpi5-glasses)

## Target Platform

- Raspberry Pi 5
- Linux
- Buildroot 2026.08 (course-provided source tree)

