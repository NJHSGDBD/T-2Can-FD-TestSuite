/*
 * T-2Can-FD V1.0 - VW PQ35 CAN1 monitor with opt-in OBD-II link probe
 *
 * Boots in LISTEN_ONLY (receive only).  The user must explicitly press the
 * "start OBD probe" button in the web page before CAN1 is switched to Normal
 * mode.  Only standard, read-only OBD-II Mode 01 requests are sent:
 *   0x7DF / 0x7E0..0x7E7  PID 0x00 (supported PIDs)
 *   then supported basic PIDs 0x0C, 0x0D, 0x05, 0x11
 * The probe stops automatically after 30 seconds (or 120 requests, or when
 * the initial address sweep gets no response) and resets the controller back
 * to LISTEN_ONLY.  No UDS, writes, security access, or vehicle control code.
 */

#include <Arduino.h>
#include <SPI.h>
#include <WiFi.h>
#include <WebServer.h>
#include <esp_mac.h>
#include <string.h>

#include "mcp2518fd_can.h"
#include "pin_config.h"

#ifndef T_2Can_Fd
#error "This sketch requires the T-2Can-FD pin configuration (T_2Can_Fd)."
#endif

static const char *AP_PASSWORD = "12345678";
static const uint8_t AP_CHANNEL = 13; // ch1 saturated in office 2.4GHz; ch13 clean -> reliable association
static const uint8_t AP_MAX_CLIENTS = 3;
static const uint16_t RING_CAPACITY = 300;
static const uint16_t RX_BUDGET_PER_LOOP = 64;

enum FrameFlag : uint8_t
{
    FRAME_EXTENDED = 0x01,
    FRAME_RTR = 0x02,
};

struct CapturedFrame
{
    uint32_t seq;
    uint32_t ms;
    uint32_t id;
    uint8_t len;
    uint8_t flags;
    uint8_t data[8];
};

static mcp2518fd Can_A(MCP2518_CS);
static WebServer server(80);

static CapturedFrame g_ring[RING_CAPACITY];
static uint16_t g_ring_head = 0;
static uint16_t g_ring_count = 0;
static uint32_t g_next_seq = 1;
static uint32_t g_total_frames = 0;
static uint32_t g_history_overwritten = 0;
static uint8_t g_std_seen[2048 / 8] = {};
static uint16_t g_unique_std = 0;

static bool g_can_ready = false;
static uint8_t g_can_mode = 0xFF;
static uint32_t g_can_init_ms = 0;
static uint32_t g_last_rx_ms = 0;
static char g_ap_ssid[32] = "T2CAN-SNIFF";
static char g_ap_ip[16] = "192.168.4.1";

enum class DiagPhase : uint8_t
{
    Idle,
    DiscoverFunctional,
    DiscoverPhysical,
    Live,
};

static const uint32_t DIAG_MAX_DURATION_MS = 30000UL;
static const uint32_t DIAG_MAX_REQUESTS = 120UL;
static const uint8_t DIAG_LIVE_PIDS[] = {0x0C, 0x0D, 0x05, 0x11};
static const uint8_t DIAG_LIVE_PID_COUNT = sizeof(DIAG_LIVE_PIDS) / sizeof(DIAG_LIVE_PIDS[0]);

static bool g_diag_active = false;
static DiagPhase g_diag_phase = DiagPhase::Idle;
static bool g_diag_waiting = false;
static bool g_diag_found = false;
static uint32_t g_diag_start_ms = 0;
static uint32_t g_diag_deadline_ms = 0;
static uint32_t g_diag_wait_until_ms = 0;
static uint32_t g_diag_next_send_ms = 0;
static uint32_t g_diag_requests = 0;
static uint32_t g_diag_responses = 0;
static uint32_t g_diag_timeouts = 0;
static uint32_t g_diag_nrc = 0;
static uint32_t g_diag_request_id = 0x7DF;
static uint32_t g_diag_responder = 0;
static uint8_t g_diag_phys_index = 0;
static uint8_t g_diag_live_index = 0;
static uint8_t g_diag_current_pid = 0;
static char g_diag_result[220] = "尚未启动诊断（上电默认只监听）";
static char g_diag_last_tx[80] = "-";
static char g_diag_last_rx[220] = "-";
static char g_diag_value[160] = "-";

static void handleObdResponse(uint32_t id, uint8_t len, const uint8_t *raw,
                              bool extended, bool rtr);

static uint32_t readRegister(uint16_t address)
{
    SPI.beginTransaction(SPISettings(4000000, MSBFIRST, SPI_MODE0));
    digitalWrite(MCP2518_CS, LOW);
    SPI.transfer((cINSTRUCTION_READ << 4) | ((address >> 8) & 0x0F));
    SPI.transfer(address & 0xFF);
    uint32_t value = 0;
    for (uint8_t i = 0; i < 4; ++i)
    {
        value |= (uint32_t)SPI.transfer(0x00) << (8 * i);
    }
    digitalWrite(MCP2518_CS, HIGH);
    SPI.endTransaction();
    return value;
}

static void buildApIdentity()
{
    uint8_t mac[6] = {};
    esp_efuse_mac_get_default(mac);
    snprintf(g_ap_ssid, sizeof(g_ap_ssid), "T2CAN-%02X%02X", mac[4], mac[5]);
}

static bool initWifiAp()
{
    buildApIdentity();
    WiFi.persistent(false);
    WiFi.mode(WIFI_AP);
    WiFi.setSleep(false);
    bool ok = WiFi.softAP(g_ap_ssid, AP_PASSWORD, AP_CHANNEL, false, AP_MAX_CLIENTS);
    snprintf(g_ap_ip, sizeof(g_ap_ip), "%s", WiFi.softAPIP().toString().c_str());
    Serial.printf("[WiFi] AP %s | SSID=%s | password=%s | URL=http://%s/\n",
                  ok ? "started" : "FAILED", g_ap_ssid, AP_PASSWORD, g_ap_ip);
    return ok;
}

static void recordFrame(uint32_t id, uint8_t len, bool extended, bool rtr, const uint8_t *data)
{
    CapturedFrame &frame = g_ring[g_ring_head];
    frame.seq = g_next_seq++;
    frame.ms = millis();
    frame.id = id;
    frame.len = len > 8 ? 8 : len;
    frame.flags = (extended ? FRAME_EXTENDED : 0) | (rtr ? FRAME_RTR : 0);
    memset(frame.data, 0, sizeof(frame.data));
    if (!rtr)
    {
        memcpy(frame.data, data, frame.len);
    }

    ++g_total_frames;
    g_last_rx_ms = frame.ms;

    if (!extended && id < 2048 && !rtr)
    {
        uint16_t index = (uint16_t)id;
        uint8_t mask = (uint8_t)(1U << (index & 7));
        if (!(g_std_seen[index >> 3] & mask))
        {
            g_std_seen[index >> 3] |= mask;
            ++g_unique_std;
        }
    }

    g_ring_head = (g_ring_head + 1) % RING_CAPACITY;
    if (g_ring_count < RING_CAPACITY)
    {
        ++g_ring_count;
    }
    else
    {
        ++g_history_overwritten;
    }
}

static void pollCanA()
{
    if (!g_can_ready)
    {
        return;
    }

    uint16_t budget = RX_BUDGET_PER_LOOP;
    while (budget-- > 0 && Can_A.checkReceive() == CAN_MSGAVAIL)
    {
        uint8_t raw[64] = {};
        uint8_t len = 0;
        Can_A.readMsgBuf(&len, raw);
        uint32_t id = (uint32_t)Can_A.getCanId();
        bool extended = Can_A.isExtendedFrame();
        bool rtr = Can_A.isRemoteRequest();
        handleObdResponse(id, len, raw, extended, rtr);
        recordFrame(id, len > 8 ? 8 : len, extended, rtr, raw);
    }
}

static bool initCanAListenOnly()
{
    // Request listen-only before begin(); Longan_CANFD applies mcpMode after
    // configuration. CAN1 is 40 MHz on T-2Can-FD V1.0.
    Can_A.setMode(CAN_LISTEN_ONLY_MODE);
    SPI.begin(MCP2518_SCLK, MCP2518_MISO, MCP2518_MOSI, MCP2518_CS);
    g_can_init_ms = millis();
    uint8_t begin_rc = Can_A.begin(CAN20_500KBPS, MCP2518FD_40MHz);
    Can_A.__flgFDF = 0; // classic CAN only; never used for transmit here

    uint8_t mode = 0xFF;
    uint32_t start = millis();
    while (millis() - start < 300)
    {
        mode = Can_A.getMode();
        if (mode == CAN_LISTEN_ONLY_MODE)
        {
            break;
        }
        delay(2);
    }
    g_can_mode = mode;

    uint32_t control = readRegister(cREGADDR_CiCON);
    uint32_t nominal = readRegister(cREGADDR_CiNBTCFG);
    bool registers_ok = control != 0 && control != 0xFFFFFFFFUL &&
                        nominal != 0 && nominal != 0xFFFFFFFFUL;
    g_can_ready = begin_rc == CAN_OK && mode == CAN_LISTEN_ONLY_MODE && registers_ok;

    Serial.printf("[CAN1] MCP2518FD init %s | rc=%u mode=%u expected=%u clock=40MHz classic=500k\n",
                  g_can_ready ? "OK" : "FAIL", (unsigned)begin_rc, (unsigned)mode,
                  (unsigned)CAN_LISTEN_ONLY_MODE);
    Serial.printf("[CAN1] CiCON=0x%08lX CiNBTCFG=0x%08lX (listen-only: no ACK, no TX)\n",
                  (unsigned long)control, (unsigned long)nominal);
    return g_can_ready;
}

static void formatFrameHex(char *out, size_t out_size, uint32_t id, uint8_t len, const uint8_t *raw)
{
    int pos = snprintf(out, out_size, "0x%03lX#", (unsigned long)id);
    for (uint8_t i = 0; i < len && i < 8 && pos > 0 && (size_t)pos + 3 < out_size; ++i)
    {
        pos += snprintf(out + pos, out_size - (size_t)pos, "%02X", raw[i]);
    }
}

static void sendObdMode01(uint32_t tx_id, uint8_t pid, uint32_t wait_ms)
{
    uint8_t payload[8] = {0x02, 0x01, pid, 0x00, 0x00, 0x00, 0x00, 0x00};
    Can_A.sendMsgBuf(tx_id, 0, 8, payload);
    ++g_diag_requests;
    g_diag_current_pid = pid;
    g_diag_waiting = true;
    uint32_t now = millis();
    g_diag_wait_until_ms = now + wait_ms;
    g_diag_next_send_ms = g_diag_wait_until_ms;
    snprintf(g_diag_last_tx, sizeof(g_diag_last_tx),
             "0x%03lX#02 01 %02X 00 00 00 00 00", (unsigned long)tx_id, (unsigned)pid);
    Serial.printf("[DIAG] TX 0x%03lX: 02 01 %02X 00 00 00 00 00 (request #%lu)\n",
                  (unsigned long)tx_id, (unsigned)pid, (unsigned long)g_diag_requests);
}

static void handleObdResponse(uint32_t id, uint8_t len, const uint8_t *raw,
                              bool extended, bool rtr)
{
    if (!g_diag_active || extended || rtr || len == 0 || id < 0x7E8 || id > 0x7EF)
    {
        return;
    }

    formatFrameHex(g_diag_last_rx, sizeof(g_diag_last_rx), id, len, raw);
    uint8_t pci = raw[0];
    uint8_t pci_type = pci >> 4;
    uint8_t sf_len = pci & 0x0F;
    if (pci_type == 1)
    {
        snprintf(g_diag_result, sizeof(g_diag_result),
                 "收到 ISO-TP 多帧首帧 (%.80s)，第一版只处理单帧 OBD 响应",
                 g_diag_last_rx);
        return;
    }
    if (pci_type != 0 || sf_len < 1 || (uint16_t)sf_len + 1 > len)
    {
        return;
    }

    const uint8_t *p = raw + 1;
    if (p[0] == 0x7F)
    {
        if (sf_len < 3 || !g_diag_waiting)
        {
            return;
        }
        g_diag_waiting = false;
        ++g_diag_responses;
        ++g_diag_nrc;
        g_diag_next_send_ms = millis() + 300;
        Serial.printf("[DIAG] RX 0x%03lX negative response: service=0x%02X NRC=0x%02X\n",
                      (unsigned long)id, (unsigned)p[1], (unsigned)p[2]);
        if (g_diag_phase != DiagPhase::Live)
        {
            g_diag_found = true;
            g_diag_phase = DiagPhase::Live;
            g_diag_request_id = id - 8;
            g_diag_responder = id;
            g_diag_live_index = 0;
        }
        else
        {
            g_diag_live_index = (uint8_t)((g_diag_live_index + 1) % DIAG_LIVE_PID_COUNT);
        }
        snprintf(g_diag_result, sizeof(g_diag_result),
                 "ECU 0x%03lX 有响应但返回 NRC 0x%02X (service 0x%02X)",
                 (unsigned long)id, (unsigned)p[2], (unsigned)p[1]);
        return;
    }

    if (sf_len < 3 || p[0] != 0x41 || !g_diag_waiting || p[1] != g_diag_current_pid)
    {
        return;
    }

    bool discovery = (g_diag_phase != DiagPhase::Live);
    uint8_t pid = p[1];
    g_diag_waiting = false;
    ++g_diag_responses;
    g_diag_next_send_ms = millis() + 300;
    g_diag_responder = id;

    if (discovery)
    {
        g_diag_found = true;
        g_diag_phase = DiagPhase::Live;
        g_diag_request_id = id - 8;
        g_diag_live_index = 0;
    }

    if (pid == 0x00 && sf_len >= 6)
    {
        uint32_t mask = ((uint32_t)p[2] << 24) | ((uint32_t)p[3] << 16) |
                        ((uint32_t)p[4] << 8) | (uint32_t)p[5];
        snprintf(g_diag_result, sizeof(g_diag_result),
                 "ECU 0x%03lX 已响应；PID00 支持位图=0x%08lX，开始轮询 PID 0C/0D/05/11",
                 (unsigned long)id, (unsigned long)mask);
    }
    else if (pid == 0x0C && sf_len >= 4)
    {
        unsigned rpm = (((unsigned)p[2] << 8) | p[3]) / 4U;
        snprintf(g_diag_value, sizeof(g_diag_value), "PID 0C 发动机转速 = %u rpm", rpm);
        snprintf(g_diag_result, sizeof(g_diag_result), "轮询中：已收到 PID 0C");
    }
    else if (pid == 0x0D && sf_len >= 3)
    {
        snprintf(g_diag_value, sizeof(g_diag_value), "PID 0D 车速 = %u km/h", (unsigned)p[2]);
        snprintf(g_diag_result, sizeof(g_diag_result), "轮询中：已收到 PID 0D");
    }
    else if (pid == 0x05 && sf_len >= 3)
    {
        snprintf(g_diag_value, sizeof(g_diag_value), "PID 05 冷却液温度 = %d C", (int)p[2] - 40);
        snprintf(g_diag_result, sizeof(g_diag_result), "轮询中：已收到 PID 05");
    }
    else if (pid == 0x11 && sf_len >= 3)
    {
        snprintf(g_diag_value, sizeof(g_diag_value), "PID 11 节气门 = %.1f %%", p[2] * 100.0 / 255.0);
        snprintf(g_diag_result, sizeof(g_diag_result), "轮询中：已收到 PID 11");
    }
    else
    {
        snprintf(g_diag_result, sizeof(g_diag_result), "轮询中：收到 PID %02X 正响应", (unsigned)pid);
    }

    Serial.printf("[DIAG] RX 0x%03lX %s | %s\n", (unsigned long)id,
                  g_diag_last_rx, discovery ? "discovery" : g_diag_value);

    if (!discovery)
    {
        g_diag_live_index = (uint8_t)((g_diag_live_index + 1) % DIAG_LIVE_PID_COUNT);
    }
}

static bool enterNormalMode()
{
    Can_A.__setMode(CAN_NORMAL_MODE);
    uint8_t mode = 0xFF;
    uint32_t start = millis();
    while (millis() - start < 400)
    {
        mode = Can_A.getMode();
        if (mode == CAN_NORMAL_MODE)
        {
            break;
        }
        delay(2);
    }
    g_can_mode = mode;
    bool ok = (mode == CAN_NORMAL_MODE);
    Serial.printf("[DIAG] CAN1 switch to NORMAL %s | mode=%u\n", ok ? "OK" : "FAIL", (unsigned)mode);
    return ok;
}

static void stopDiagnostics(const char *reason)
{
    bool was_active = g_diag_active;
    g_diag_active = false;
    g_diag_phase = DiagPhase::Idle;
    g_diag_waiting = false;
    snprintf(g_diag_result, sizeof(g_diag_result), "%s", reason);
    Serial.printf("[DIAG] stopped: %s\n", reason);
    if (was_active || g_can_mode != CAN_LISTEN_ONLY_MODE)
    {
        // reset the controller to abort any queued TX, then re-enter the
        // default receive-only state.
        initCanAListenOnly();
    }
}

static bool startDiagnostics()
{
    if (g_diag_active)
    {
        return true;
    }
    if (!g_can_ready)
    {
        snprintf(g_diag_result, sizeof(g_diag_result), "CAN1 未就绪，不能启动诊断");
        return false;
    }
    if (!enterNormalMode())
    {
        snprintf(g_diag_result, sizeof(g_diag_result), "无法切换到 Normal 模式，保持/恢复只监听");
        initCanAListenOnly();
        return false;
    }

    g_diag_active = true;
    g_diag_phase = DiagPhase::DiscoverFunctional;
    g_diag_waiting = false;
    g_diag_found = false;
    g_diag_start_ms = millis();
    g_diag_deadline_ms = g_diag_start_ms + DIAG_MAX_DURATION_MS;
    g_diag_next_send_ms = g_diag_start_ms;
    g_diag_requests = 0;
    g_diag_responses = 0;
    g_diag_timeouts = 0;
    g_diag_nrc = 0;
    g_diag_request_id = 0x7DF;
    g_diag_responder = 0;
    g_diag_phys_index = 0;
    g_diag_live_index = 0;
    g_diag_current_pid = 0;
    snprintf(g_diag_result, sizeof(g_diag_result), "主动诊断中：正在探测 0x7DF PID 00");
    snprintf(g_diag_last_tx, sizeof(g_diag_last_tx), "-");
    snprintf(g_diag_last_rx, sizeof(g_diag_last_rx), "-");
    snprintf(g_diag_value, sizeof(g_diag_value), "-");
    Serial.println("[DIAG] ACTIVE: manual start; OBD-II Mode 01 read-only requests enabled");
    return true;
}

static void serviceDiagnostics()
{
    if (!g_diag_active)
    {
        return;
    }
    uint32_t now = millis();
    if (now >= g_diag_deadline_ms || g_diag_requests >= DIAG_MAX_REQUESTS)
    {
        stopDiagnostics(g_diag_found ? "30 秒诊断窗口结束，已自动回到只监听"
                                     : "30 秒内未收到 OBD 响应，已自动回到只监听");
        return;
    }

    if (g_diag_waiting)
    {
        if (now < g_diag_wait_until_ms)
        {
            return;
        }
        g_diag_waiting = false;
        ++g_diag_timeouts;
        if (g_diag_phase == DiagPhase::DiscoverFunctional)
        {
            g_diag_phase = DiagPhase::DiscoverPhysical;
            g_diag_phys_index = 0;
            g_diag_next_send_ms = now;
            Serial.println("[DIAG] 0x7DF timeout -> probe 0x7E0..0x7E7 one at a time");
        }
        else if (g_diag_phase == DiagPhase::DiscoverPhysical)
        {
            ++g_diag_phys_index;
            if (g_diag_phys_index >= 8)
            {
                stopDiagnostics("0x7DF 和 0x7E0..0x7E7 均无 OBD 响应，已自动回到只监听");
                return;
            }
            g_diag_next_send_ms = now;
        }
        else if (g_diag_phase == DiagPhase::Live)
        {
            g_diag_live_index = (uint8_t)((g_diag_live_index + 1) % DIAG_LIVE_PID_COUNT);
            g_diag_next_send_ms = now + 60;
        }
    }

    if (now < g_diag_next_send_ms)
    {
        return;
    }

    if (g_diag_phase == DiagPhase::DiscoverFunctional)
    {
        g_diag_request_id = 0x7DF;
        sendObdMode01(0x7DF, 0x00, 450);
    }
    else if (g_diag_phase == DiagPhase::DiscoverPhysical)
    {
        g_diag_request_id = 0x7E0 + g_diag_phys_index;
        sendObdMode01(g_diag_request_id, 0x00, 320);
    }
    else if (g_diag_phase == DiagPhase::Live)
    {
        uint8_t pid = DIAG_LIVE_PIDS[g_diag_live_index];
        sendObdMode01(g_diag_request_id, pid, 450);
    }
}

static void appendHexByte(String &out, uint8_t value)
{
    static const char hex[] = "0123456789ABCDEF";
    out += hex[(value >> 4) & 0x0F];
    out += hex[value & 0x0F];
}

static void sendJson(const String &body)
{
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "application/json", body);
}

static void handleRoot()
{
    server.sendHeader("Cache-Control", "no-store");
    server.send_P(200, "text/html; charset=utf-8", PSTR(R"HTML(<!doctype html>
<html lang="zh-CN"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>VW PQ35 CAN Monitor</title>
<style>
:root{color-scheme:dark}body{margin:0;background:#0f151b;color:#e8eef2;font:14px system-ui,Arial,sans-serif}
header{padding:16px 16px 10px;background:#17212b;border-bottom:1px solid #293b4c}
h1{margin:0;font-size:21px}small,.muted{color:#94a8b8}.rowline{display:flex;justify-content:space-between;gap:10px;padding:7px 0;border-bottom:1px solid #26343f}
.wrap{padding:12px}.card{background:#18242f;border:1px solid #2b3d4d;border-radius:10px;padding:12px;margin-bottom:12px}
.pill{display:inline-block;padding:3px 8px;border-radius:999px;background:#163a33;color:#61dfae;font-size:12px;margin-top:7px}
.big{font-size:24px;color:#65e3b4;font-weight:650}.warn{color:#ffb36b}.bad{color:#ff8585}
button{border:1px solid #405b70;background:#24394a;color:#e8eef2;border-radius:7px;padding:10px 13px;font-size:14px;margin:4px 4px 4px 0}
button:active{background:#36566e}
button:disabled{opacity:.45}
.diagbanner{display:none;background:#ff8a00;color:#1b1000;font:800 17px system-ui,Arial,sans-serif;text-align:center;padding:12px 8px;letter-spacing:.3px;position:sticky;top:0;z-index:50;box-shadow:0 4px 18px #ff8a0055}
.diagbanner.on{display:block}
.diagpill{background:#ff8a00!important;color:#1b1000!important;font-weight:800}
.diagcard{border-color:#8d5a18}.diagbtn{background:#b65300;border-color:#ffb340;color:#fff;font-weight:700}
.diagbtn.stop{background:#792b2b;border-color:#e27b7b}
#frames{font-family:Consolas,monospace;font-size:12.5px;line-height:1.55;height:55vh;overflow:auto;background:#070b0f;border:1px solid #2d3e4b;border-radius:8px;padding:8px 9px;white-space:nowrap}
.fr{padding:3px 0;border-bottom:1px solid #16222c}.seq{color:#768c9d}.t{color:#9bb6c8}.id{color:#7bd4ff;font-weight:700}.dlc{color:#9eaab4}.dat{color:#e7edaa}.meta{color:#e5945a}
.empty{color:#8296a6;padding:18px 4px}
</style></head><body>
<div id="diagbanner" class="diagbanner">⚠ 主动诊断中 · 正在发送 OBD 只读请求</div>
<header><h1>VW PQ35 动力 CAN 监听</h1><div class="muted">T-2Can-FD V1.0 · CAN1 (MCP2518FD) · 500 kbps · Classic CAN</div><div id="modepill" class="pill">LISTEN ONLY · 不发 ACK / 不发帧</div></header>
<main class="wrap">
<div class="card"><div class="rowline"><span>控制器状态</span><b id="canstate">检查中…</b></div><div class="rowline"><span>已收帧数</span><b class="big" id="total">0</b></div><div class="rowline"><span>不同标准 ID</span><b id="uniq">0</b></div><div class="rowline"><span>最近一帧</span><b id="last">尚未收到</b></div><div class="rowline"><span>历史缓存</span><b id="ring">0 / 300</b></div><div class="muted" id="hint" style="margin-top:8px">接车后若帧数一直为 0：确认接的是 CAN1、CANH/CANL 未反接、车辆已上电，且取的是 500 kbps 动力 CAN。</div></div>
<div class="card diagcard"><div class="rowline"><span>OBD 诊断探测（主动）</span><b id="diagactive">未启动 · 纯监听</b></div>
<div class="muted" style="margin:8px 0">点击后才临时切到 Normal，仅发送标准 OBD-II Mode 01 只读请求；不发写请求、不清故障码、不做编码。最多 30 秒或 120 次请求，随后自动停止并恢复 LISTEN ONLY。</div>
<button id="diagbtn" class="diagbtn">开始 OBD 诊断探测</button>
<div class="rowline"><span>请求 / 响应 / 超时 / NRC</span><span id="diagcounts">0 / 0 / 0 / 0</span></div>
<div class="rowline"><span>诊断状态</span><span id="diagstate">尚未启动诊断</span></div>
<div class="muted" id="diagdetail" style="margin-top:7px">最近响应：-<br>解码值：-</div></div>
<div><button id="pause">暂停刷新</button><button id="clear">清空计数</button><button id="csv">保存当前列表 CSV</button></div>
<div class="muted" style="margin:8px 0">显示最近 300 帧；暂停后可以滚动屏幕。正常监听模式不会发送任何 CAN 帧；只有点击“开始 OBD 诊断探测”后才会主动发送只读请求。</div>
<div id="frames"><div class="empty">等待 CAN1 报文…</div></div>
<p class="muted">这是 2011 VW Cross Golf (PQ35) 台架/诊断用监听固件。本固件未实现任何车辆控制功能。请驻车时使用，勿边驾驶边操作。</p>
</main>
<script>
let paused=false, lastFrames=[], lastStatus=null;
const $=id=>document.getElementById(id);
const fmtId=f=>(f.ext?'扩展 ':'标准 ')+'0x'+Number(f.id).toString(16).toUpperCase().padStart(f.ext?8:3,'0');
const render=()=>{
  const box=$('frames');
  if(!lastFrames.length){box.innerHTML='<div class="empty">等待 CAN1 报文…</div>';return;}
  box.innerHTML=lastFrames.map(f=>'<div class="fr"><span class="seq">#'+f.seq+'</span> <span class="t">'+(f.ms/1000).toFixed(3)+'s</span> <span class="id">'+fmtId(f)+'</span> <span class="dlc">['+f.len+']</span> <span class="dat">'+(f.rtr?'RTR':(f.data||'—'))+'</span>'+(f.rtr?' <span class="meta">RTR</span>':'')+'</div>').join('');
  box.scrollTop=box.scrollHeight;
};
const update=s=>{
  lastStatus=s;
  $('diagbanner').className='diagbanner'+(s.diagActive?' on':'');
  $('modepill').textContent=s.diagActive?'主动诊断中 · 会发送 OBD 请求':'LISTEN ONLY · 不发 ACK / 不发帧';
  $('modepill').className='pill'+(s.diagActive?' diagpill':'');
  $('canstate').textContent=s.canReady?(s.diagActive?'NORMAL · 主动诊断':'LISTEN_ONLY · 正常'):'初始化失败 / 模式='+s.mode;
  $('canstate').className=s.canReady?(s.diagActive?'warn':''):'bad';
  $('total').textContent=s.total;
  $('uniq').textContent=s.uniqueStd;
  $('ring').textContent=s.ringCount+' / '+s.ringCapacity;
  if(s.lastRxAgeMs===null){$('last').textContent='尚未收到';$('last').className='warn';}
  else{$('last').textContent=(s.lastRxAgeMs/1000).toFixed(1)+' 秒前';$('last').className=(s.lastRxAgeMs>2000?'warn':'');}
  $('hint').textContent=s.canReady?(s.diagActive?'⚠ 主动诊断中：CAN1 已临时切到 Normal，只发送 OBD-II Mode 01 只读请求。':'AP '+s.ssid+' · '+s.url):'CAN1 初始化失败。请查看 USB 串口 115200 的启动日志。';
  $('diagactive').textContent=s.diagActive?'主动诊断中 · NORMAL':'未启动 · 纯监听';
  $('diagactive').className=s.diagActive?'warn':'';
  $('diagbtn').textContent=s.diagActive?'停止诊断 · 回到只监听':'开始 OBD 诊断探测';
  $('diagbtn').className='diagbtn'+(s.diagActive?' stop':'');
  $('diagbtn').disabled=!s.canReady&&!s.diagActive;
  $('diagcounts').textContent=s.diagRequests+' / '+s.diagResponses+' / '+s.diagTimeouts+' / '+s.diagNrc;
  $('diagstate').textContent=s.diagResult||'-';
  $('diagdetail').innerHTML='最近响应：'+s.diagLastRx+'<br>最近请求：'+s.diagLastTx+'<br>解码值：'+s.diagValue;
};
const refresh=async()=>{
  if(paused)return;
  try{
    const rs=await Promise.all([fetch('/api/status',{cache:'no-store'}),fetch('/api/frames',{cache:'no-store'})]);
    const s=await rs[0].json(), d=await rs[1].json();
    update(s);
    if(d.frames.length!==lastFrames.length || (d.frames.length && d.frames[d.frames.length-1].seq!==lastFrames[lastFrames.length-1].seq)){lastFrames=d.frames;render();}
  }catch(e){$('canstate').textContent='连接断开，重试中…';$('canstate').className='bad';}
};
$('pause').onclick=()=>{paused=!paused;$('pause').textContent=paused?'继续刷新':'暂停刷新';if(!paused)refresh();};
$('clear').onclick=async()=>{await fetch('/api/clear',{method:'POST'});paused=false;$('pause').textContent='暂停刷新';lastFrames=[];await refresh();};
$('diagbtn').onclick=async()=>{const active=lastStatus&&lastStatus.diagActive;await fetch(active?'/api/diag/stop':'/api/diag/start',{method:'POST'});paused=false;$('pause').textContent='暂停刷新';await refresh();};
$('csv').onclick=()=>{
  const rows=['seq,time_ms,id,extended,rtr,len,data'];lastFrames.forEach(f=>rows.push(f.seq+','+f.ms+','+Number(f.id)+','+(f.ext?1:0)+','+(f.rtr?1:0)+','+f.len+',"'+f.data+'"'));
  const a=document.createElement('a');a.href=URL.createObjectURL(new Blob([rows.join('\r\n')],{type:'text/csv'}));a.download='vw_pq35_can1_frames.csv';document.body.appendChild(a);a.click();setTimeout(()=>{URL.revokeObjectURL(a.href);a.remove();},1000);
};
refresh();setInterval(refresh,600);
</script></body></html>)HTML"));
}

static void handleStatus()
{
    String out;
    out.reserve(1100);
    out += F("{\"canReady\":");
    out += g_can_ready ? F("true") : F("false");
    out += F(",\"mode\":");
    out += (unsigned)g_can_mode;
    out += F(",\"diagActive\":");
    out += g_diag_active ? F("true") : F("false");
    out += F(",\"diagRequests\":");
    out += (unsigned long)g_diag_requests;
    out += F(",\"diagResponses\":");
    out += (unsigned long)g_diag_responses;
    out += F(",\"diagTimeouts\":");
    out += (unsigned long)g_diag_timeouts;
    out += F(",\"diagNrc\":");
    out += (unsigned long)g_diag_nrc;
    out += F(",\"diagRequestId\":");
    out += (unsigned long)g_diag_request_id;
    out += F(",\"diagResponder\":");
    out += (unsigned long)g_diag_responder;
    out += F(",\"diagCurrentPid\":");
    out += (unsigned)g_diag_current_pid;
    out += F(",\"diagResult\":\"");
    out += g_diag_result;
    out += F("\",\"diagLastTx\":\"");
    out += g_diag_last_tx;
    out += F("\",\"diagLastRx\":\"");
    out += g_diag_last_rx;
    out += F("\",\"diagValue\":\"");
    out += g_diag_value;
    out += F("\"");
    out += F(",\"total\":");
    out += (unsigned long)g_total_frames;
    out += F(",\"uniqueStd\":");
    out += (unsigned)g_unique_std;
    out += F(",\"ringCount\":");
    out += (unsigned)g_ring_count;
    out += F(",\"ringCapacity\":");
    out += (unsigned)RING_CAPACITY;
    out += F(",\"overwritten\":");
    out += (unsigned long)g_history_overwritten;
    out += F(",\"ssid\":\"");
    out += g_ap_ssid;
    out += F("\",\"url\":\"http://");
    out += g_ap_ip;
    out += F("/\",\"lastRxAgeMs\":");
    if (g_total_frames == 0)
    {
        out += F("null");
    }
    else
    {
        out += (unsigned long)(millis() - g_last_rx_ms);
    }
    out += F(",\"uptimeMs\":");
    out += (unsigned long)millis();
    out += F("}");
    sendJson(out);
}

static void handleFrames()
{
    String out;
    out.reserve(220 + (uint32_t)g_ring_count * 110);
    out += F("{\"ok\":true,\"frames\":[");
    for (uint16_t i = 0; i < g_ring_count; ++i)
    {
        uint16_t index = (uint16_t)((g_ring_head + RING_CAPACITY - g_ring_count + i) % RING_CAPACITY);
        const CapturedFrame &f = g_ring[index];
        if (i)
        {
            out += ',';
        }
        out += F("{\"seq\":");
        out += (unsigned long)f.seq;
        out += F(",\"ms\":");
        out += (unsigned long)f.ms;
        out += F(",\"id\":");
        out += (unsigned long)f.id;
        out += F(",\"ext\":");
        out += (f.flags & FRAME_EXTENDED) ? 1 : 0;
        out += F(",\"rtr\":");
        out += (f.flags & FRAME_RTR) ? 1 : 0;
        out += F(",\"len\":");
        out += (unsigned)f.len;
        out += F(",\"data\":\"");
        if (!(f.flags & FRAME_RTR))
        {
            for (uint8_t j = 0; j < f.len; ++j)
            {
                appendHexByte(out, f.data[j]);
            }
        }
        out += F("\"}");
    }
    out += F("]}");
    sendJson(out);
}

static void handleClear()
{
    g_ring_head = 0;
    g_ring_count = 0;
    g_next_seq = 1;
    g_total_frames = 0;
    g_history_overwritten = 0;
    g_unique_std = 0;
    memset(g_std_seen, 0, sizeof(g_std_seen));
    g_last_rx_ms = 0;
    server.send(200, "application/json", "{\"ok\":true}");
}

static void handleFavicon()
{
    server.send(204, "text/plain", "");
}

static void handleDiagStart()
{
    bool ok = startDiagnostics();
    server.send(200, "application/json", ok ? "{\"ok\":true}" : "{\"ok\":false}");
}

static void handleDiagStop()
{
    if (g_diag_active)
    {
        stopDiagnostics("用户手动停止，已回到只监听");
    }
    server.send(200, "application/json", "{\"ok\":true}");
}

void setup()
{
    Serial.begin(115200);
    pinMode(CAN_TX, INPUT_PULLUP); // unused CAN2: keep its transceiver TXD recessive
    pinMode(CAN_RX, INPUT);
    delay(1200);
    Serial.println();
    Serial.println("=== T-2Can-FD V1.0 : VW PQ35 CAN sniffer + opt-in OBD probe ===");
    Serial.println("Board: T-2Can-FD V1.0 | 2011 VW Cross Golf (PQ35) target");
    Serial.println("CAN1: MCP2518FD | Classic CAN 2.0B | 500 kbps | boot: LISTEN ONLY");
    Serial.println("OBD probe: OFF until explicitly started; Mode 01 read-only only; auto-stop 30s");
    Serial.println("CAN2: NOT initialized");

    initWifiAp();
    server.on("/", HTTP_GET, handleRoot);
    server.on("/api/status", HTTP_GET, handleStatus);
    server.on("/api/frames", HTTP_GET, handleFrames);
    server.on("/api/clear", HTTP_POST, handleClear);
    server.on("/api/diag/start", HTTP_POST, handleDiagStart);
    server.on("/api/diag/stop", HTTP_POST, handleDiagStop);
    server.on("/favicon.ico", HTTP_GET, handleFavicon);
    server.begin();
    Serial.printf("[HTTP] http://%s/\n", g_ap_ip);

    initCanAListenOnly();
}

void loop()
{
    server.handleClient();
    pollCanA();
    serviceDiagnostics();
    delay(1);
}
