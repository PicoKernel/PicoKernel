# Roadmap

This is a high-level view of where PicoKernel stands. It is a statement of intent, not a commitment to dates. Detailed work is tracked in the [issue tracker](https://codeberg.org/PicoKernel/PicoKernel/issues).

## Implemented

- Cooperative round-robin scheduler
- Memory allocator with heap integrity checks
- Kernel IPC queues
- Panic handler
- LittleFS flash storage
- Wi-Fi scan, station and access-point support
- Raw 802.11 packet capture in monitor mode
- USB serial console and line editor

## In Progress

- Serial shell

## Planned

- Boot loader with A/B kernel slots
- Loadable, signed modules
- Preemptive scheduling
- Build profiles and configuration flags
- Automated testing and performance tracking in CI
- Web terminal
- ESP32-S3 peer support
