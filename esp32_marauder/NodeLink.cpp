/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 * SPDX-License-Identifier: MIT
 *
 * PURE WARDRIVER node link over WiFi (UDP broadcast). See NodeLink.h.
 */

#include "NodeLink.h"

#include <WiFi.h>
#include <stdio.h>
#include "WiFiScan.h"  // the counters we broadcast

// The extern lives in the consumer headers, not in WiFiScan.h itself.
extern WiFiScan wifi_scan_obj;

namespace {

constexpr uint16_t kPort = 4242;   // plain UDP, one datagram per send
constexpr uint32_t kBindRetryMs = 1000;

}  // namespace

NodeLink node_link;

void NodeLink::poll(uint32_t now_ms)
{
#ifdef QEMU_DIAG
    // No radio under emulation: WiFi.mode() fails, the lwIP tcpip task
    // never starts, and udp.begin() would assert on its mailbox (seen in
    // qemu-esp9.2.2 as xQueueSemaphoreTake in NetworkUDP::begin). The
    // Nodes menu still opens - it just shows no neighbours.
    (void)now_ms;
    return;
#else
    // Lazy bind: the STA comes up after boot (and might never come up if
    // no upload WiFi is configured), so keep retrying once a second.
    if (!bound_) {
        if (self_id_ == 0) {
            const uint64_t mac = ESP.getEfuseMac();
            self_id_ = (uint16_t)(mac & 0xFFFF);
        }
        if (now_ms - last_bind_try_ms_ < kBindRetryMs)
            return;
        last_bind_try_ms_ = now_ms;
        bound_ = (udp_.begin(kPort) == 1);
        if (!bound_)
            return;
        Serial.println(String(F("[NODELINK] listening on UDP ")) + kPort);
    }

    // Send our counters every10 s - only on the LAN, never on our own AP.
    if (now_ms - last_send_ms_ >= kSendIntervalMs) {
        send(now_ms);
    }

    // Drain what the neighbours sent us.
    const int len = udp_.parsePacket();
    if (len <= 0)
        return;
    char buf[72];
    const int n = udp_.read(buf, sizeof(buf) - 1);
    if (n <= 0)
        return;
    buf[n] = '\0';

    unsigned id = 0, w = 0, b = 0, f = 0, s = 0;
    if (sscanf(buf, "PW1|%x|%u|%u|%u|%u", &id, &w, &b, &f, &s) != 5)
        return;
    if ((uint16_t)id == self_id_)
        return;  // our own broadcast (some stacks loop it back)

    // Our id or the quietest neighbour gets replaced, empty slots first.
    int slot = -1;
    int quietest = -1;
    uint32_t quietest_seen = 0xFFFFFFFF;
    for (uint8_t i = 0; i < kMaxNodes; i++) {
        if (stats_[i].valid && stats_[i].id == (uint16_t)id) {
            slot = i;
            break;
        }
        if (stats_[i].valid && stats_[i].last_seen_ms < quietest_seen) {
            quietest_seen = stats_[i].last_seen_ms;
            quietest = i;
        }
    }
    if (slot < 0) {
        for (uint8_t i = 0; i < kMaxNodes; i++) {
            if (!stats_[i].valid) {
                slot = i;
                break;
            }
        }
    }
    if (slot < 0)
        slot = quietest;
    if (slot < 0)
        return;

    stats_[slot].id = (uint16_t)id;
    stats_[slot].wifi = w;
    stats_[slot].ble = b;
    stats_[slot].flock = f;
    stats_[slot].session_s = s;
    stats_[slot].last_seen_ms = now_ms;
    stats_[slot].valid = true;
#endif
}

void NodeLink::send(uint32_t now_ms)
{
    last_send_ms_ = now_ms;
    if (WiFi.status() != WL_CONNECTED)
        return;  // no LAN, nothing to broadcast on

    const uint32_t session =
        wifi_scan_obj.wardrive_start_ms != 0
            ? (now_ms - wifi_scan_obj.wardrive_start_ms) / 1000
            : 0;
    char buf[72];
    const int n = snprintf(buf, sizeof(buf), "PW1|%04x|%u|%u|%u|%u",
                           (unsigned)self_id_,
                           (unsigned)wifi_scan_obj.beacon_frames,
                           (unsigned)wifi_scan_obj.bt_frames,
                           (unsigned)wifi_scan_obj.flock_devices,
                           (unsigned)session);
    if (n <= 0 || n >= (int)sizeof(buf))
        return;
    udp_.beginPacket(IPAddress(255, 255, 255, 255), kPort);
    udp_.write((const uint8_t*)buf, (size_t)n);
    udp_.endPacket();
}
