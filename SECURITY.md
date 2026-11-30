# Security Policy

## Scope

This project is a wardriving research tool: WiFi and BLE scanning with
GPS logging, for networks you own or have explicit permission to test.

Attacks are not part of it and cannot be run. `StartScan()` carries a
whitelist of the allowed modes (wardrive, GPS, off, connected) and
answers every other one with `Disabled in Pure Wardrive build` - the menu
and the CLI share that single choke point, so no path reaches a
transmitting or sniffing attack. Upstream ESP32 Marauder attack code is
still in the tree but dead: its dispatch blocks are `#if 0`, the WiFi
attack menu has no entry point left, and a Bluetooth attack submenu is
still visible while every entry it offers is rejected by the same
whitelist.

## Reporting a vulnerability

Open an issue in this repository. For issues that are exploitable in
the wild, please give a reasonable window to publish a fix before
disclosing details publicly. Codeberg has no direct profile messages,
so an issue is the reliable contact path.
