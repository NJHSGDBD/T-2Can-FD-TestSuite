/*
 * T-2Can-FD V1.0 - comfort-CAN raw capture for 2011 VW Cross Golf (Golf Plus / PQ35)
 *
 * CAN1 / CAN A (external MCP2518FD) = Classic CAN 2.0B, 100 kbit/s (comfort CAN),
 * CAN_LISTEN_ONLY_MODE. No transmit, no ACK, no error frames, no injection.
 *
 * Phase-1 "capture first, decode later":
 *   - Timestamped RAW frames (seq, ms, id, ext, rtr, len, data) into a PSRAM ring.
 *   - Start / stop / event-marker from the phone web page.
 *   - Full-session CSV download over the board Wi-Fi AP (no PC needed).
 *   - Live RPM anchor (0x280 Motor_1) as a sanity check only; main output is RAW.
 *
 * NOTE: PSRAM is volatile. Download the CSV before powering the board off.
 */

#include <Arduino.h>
#include <SPI.h>
#include <WiFi.h>
#include <WebServer.h>
#include <esp_mac.h>
#include <esp_heap_caps.h>
#include <string.h>

#include "mcp2518fd_can.h"
#include "pin_config.h"

#ifndef T_2Can_Fd
#error "This sketch requires the T-2Can-FD pin configuration (T_2Can_Fd)."
#endif

static const char *AP_PASSWORD = "12345678";
static const uint8_t AP_CHANNEL = 13; // clean channel (office ch1 congested)
static const uint8_t AP_MAX_CLIENTS = 3;
static const uint16_t RX_BUDGET_PER_LOOP = 64;
static const uint16_t PREVIEW_FRAMES = 100;
static const uint8_t MARKER_MAX = 64;

enum FrameFlag : uint8_t { FRAME_EXTENDED = 0x01, FRAME_RTR = 0x02 };

struct CapturedFrame
{
    uint32_t seq;
    uint32_t ms;
    uint32_t id;
    uint8_t len;
    uint8_t flags;
    uint8_t data[8];
};
struct Marker
{
    uint32_t ms;
    char label[28];
};

static mcp2518fd Can_A(MCP2518_CS);
static WebServer server(80);

static CapturedFrame *g_ring = nullptr;
static uint32_t g_ring_cap = 0;
static uint32_t g_ring_head = 0;
static uint32_t g_ring_count = 0;
static uint32_t g_next_seq = 1;
static uint32_t g_total_frames = 0;
static uint32_t g_overwritten = 0;
static uint8_t g_std_seen[2048 / 8] = {};
static uint16_t g_unique_std = 0;

static Marker g_markers[MARKER_MAX];
static uint8_t g_marker_count = 0;

static bool g_capturing = false;
static bool g_can_ready = false;
static uint8_t g_can_mode = 0xFF;
static uint32_t g_last_rx_ms = 0;
static uint32_t g_rpm_x4 = 0; // Motor_1 0x280 raw; rpm = g_rpm_x4 / 4
static uint32_t g_rpm_ms = 0;
static char g_ap_ssid[32] = "T2CAN-CAP";
static char g_ap_ip[16] = "192.168.4.1";

static uint32_t readRegister(uint16_t address)
{
    SPI.beginTransaction(SPISettings(4000000, MSBFIRST, SPI_MODE0));
    digitalWrite(MCP2518_CS, LOW);
    SPI.transfer((cINSTRUCTION_READ << 4) | ((address >> 8) & 0x0F));
    SPI.transfer(address & 0xFF);
    uint32_t value = 0;
    for (uint8_t i = 0; i < 4; ++i) value |= (uint32_t)SPI.transfer(0x00) << (8 * i);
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

static bool allocRing()
{
    const uint32_t tries[] = {200000, 120000, 60000, 20000};
    for (uint32_t cap : tries)
    {
        g_ring = (CapturedFrame *)heap_caps_malloc((size_t)cap * sizeof(CapturedFrame), MALLOC_CAP_SPIRAM);
        if (g_ring) { g_ring_cap = cap; break; }
    }
    Serial.printf("[CAP] PSRAM ring capacity=%lu frames (%u bytes/frame)\n",
                  (unsigned long)g_ring_cap, (unsigned)sizeof(CapturedFrame));
    return g_ring != nullptr;
}

static void pushFrame(uint32_t id, uint8_t len, bool extended, bool rtr, const uint8_t *data)
{
    if (!g_ring || !g_capturing) return;
    CapturedFrame &f = g_ring[g_ring_head];
    f.seq = g_next_seq++;
    f.ms = millis();
    f.id = id;
    f.len = len > 8 ? 8 : len;
    f.flags = (extended ? FRAME_EXTENDED : 0) | (rtr ? FRAME_RTR : 0);
    memset(f.data, 0, sizeof(f.data));
    if (!rtr) memcpy(f.data, data, f.len);
    ++g_total_frames;
    if (!extended && id < 2048 && !rtr)
    {
        uint16_t idx = (uint16_t)id;
        uint8_t mask = (uint8_t)(1U << (idx & 7));
        if (!(g_std_seen[idx >> 3] & mask)) { g_std_seen[idx >> 3] |= mask; ++g_unique_std; }
    }
    g_ring_head = (g_ring_head + 1) % g_ring_cap;
    if (g_ring_count < g_ring_cap) ++g_ring_count; else ++g_overwritten;
}

static void pollCanA()
{
    if (!g_can_ready) return;
    uint16_t budget = RX_BUDGET_PER_LOOP;
    while (budget-- > 0 && Can_A.checkReceive() == CAN_MSGAVAIL)
    {
        uint8_t raw[64] = {};
        uint8_t len = 0;
        Can_A.readMsgBuf(&len, raw);
        uint32_t id = (uint32_t)Can_A.getCanId();
        bool extended = Can_A.isExtendedFrame();
        bool rtr = Can_A.isRemoteRequest();
        g_last_rx_ms = millis();
        if (!extended && !rtr && id == 0x280 && len >= 4)
        {
            g_rpm_x4 = (uint32_t)raw[2] | ((uint32_t)raw[3] << 8);
            g_rpm_ms = g_last_rx_ms;
        }
        pushFrame(id, len, extended, rtr, raw);
    }
}

static bool initCanAListenOnly100k()
{
    Can_A.setMode(CAN_LISTEN_ONLY_MODE);
    SPI.begin(MCP2518_SCLK, MCP2518_MISO, MCP2518_MOSI, MCP2518_CS);
    uint8_t begin_rc = Can_A.begin(CAN20_100KBPS, MCP2518FD_40MHz);
    Can_A.__flgFDF = 0;
    uint8_t mode = 0xFF;
    uint32_t start = millis();
    while (millis() - start < 300)
    {
        mode = Can_A.getMode();
        if (mode == CAN_LISTEN_ONLY_MODE) break;
        delay(2);
    }
    g_can_mode = mode;
    uint32_t control = readRegister(cREGADDR_CiCON);
    uint32_t nominal = readRegister(cREGADDR_CiNBTCFG);
    bool regs_ok = control != 0 && control != 0xFFFFFFFFUL && nominal != 0 && nominal != 0xFFFFFFFFUL;
    g_can_ready = begin_rc == CAN_OK && mode == CAN_LISTEN_ONLY_MODE && regs_ok;
    Serial.printf("[CAN1] MCP2518FD init %s | rc=%u mode=%u expected=%u clock=40MHz classic=100k (comfort)\n",
                  g_can_ready ? "OK" : "FAIL", (unsigned)begin_rc, (unsigned)mode, (unsigned)CAN_LISTEN_ONLY_MODE);
    Serial.printf("[CAN1] CiCON=0x%08lX CiNBTCFG=0x%08lX (listen-only: no ACK, no TX)\n",
                  (unsigned long)control, (unsigned long)nominal);
    return g_can_ready;
}

static void appendHexByte(String &out, uint8_t v)
{
    static const char hex[] = "0123456789ABCDEF";
    out += hex[(v >> 4) & 0x0F];
    out += hex[v & 0x0F];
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
<title>舒适 CAN 抓帧</title>
<style>
:root{color-scheme:dark}body{margin:0;background:#0f151b;color:#e8eef2;font:14px system-ui,Arial,sans-serif}
header{padding:16px 16px 10px;background:#17212b;border-bottom:1px solid #293b4c}
h1{margin:0;font-size:21px}small,.muted{color:#94a8b8}.rowline{display:flex;justify-content:space-between;gap:10px;padding:7px 0;border-bottom:1px solid #26343f}
.wrap{padding:12px}.card{background:#18242f;border:1px solid #2b3d4d;border-radius:10px;padding:12px;margin-bottom:12px}
.pill{display:inline-block;padding:3px 8px;border-radius:999px;background:#163a33;color:#61dfae;font-size:12px;margin-top:7px}
.big{font-size:24px;color:#65e3b4;font-weight:650}.warn{color:#ffb36b}.bad{color:#ff8585}
button{border:1px solid #405b70;background:#24394a;color:#e8eef2;border-radius:7px;padding:10px 13px;font-size:14px;margin:4px 4px 4px 0}
button:active{background:#36566e}button.on{background:#163a33;border-color:#2c6b57;color:#61dfae}
input{background:#0b1218;border:1px solid #405b70;color:#e8eef2;border-radius:7px;padding:9px;font-size:14px;width:46%}
#frames{font-family:Consolas,monospace;font-size:12.5px;line-height:1.55;height:38vh;overflow:auto;background:#070b0f;border:1px solid #2d3e4b;border-radius:8px;padding:8px 9px;white-space:nowrap}
.fr{padding:3px 0;border-bottom:1px solid #16222c}.seq{color:#768c9d}.t{color:#9bb6c8}.id{color:#7bd4ff;font-weight:700}.dlc{color:#9eaab4}.dat{color:#e7edaa}.mk{color:#e5945a;font-weight:700}
.empty{color:#8296a6;padding:18px 4px}
</style></head><body>
<header><h1>舒适 CAN 全量抓帧</h1><div class="muted">T-2Can-FD · CAN1/A (MCP2518FD) · 100 kbps · Classic CAN</div><div class="pill">LISTEN ONLY · 不发 ACK / 不发帧</div></header>
<main class="wrap">
<div class="card">
<div class="rowline"><span>控制器状态</span><b id="canstate">检查中…</b></div>
<div class="rowline"><span>抓帧状态</span><b id="capstate">未开始</b></div>
<div class="rowline"><span>已抓帧数</span><b class="big" id="total">0</b></div>
<div class="rowline"><span>缓冲占用</span><b id="ring">0 / 0</b></div>
<div class="rowline"><span>不同标准 ID</span><b id="uniq">0</b></div>
<div class="rowline"><span>转速锚点 0x280</span><b id="rpm">—</b></div>
<div class="rowline"><span>标记数</span><b id="marks">0</b></div>
<div class="muted" id="hint" style="margin-top:8px"></div>
</div>
<div><button id="start">开始抓帧</button><button id="stop">停止抓帧</button><button id="csv">下载全量 CSV</button></div>
<div style="margin:8px 0;display:flex;flex-wrap:wrap;gap:6px" id="markbtns"></div>
<div class="muted" style="margin:8px 0">先点开始，再做动作，同时点对应按钮打标记；结束点停止并下载 CSV。<b class="warn">PSRAM 断电即失，务必先下载再断电。</b>网页只读，不会发送任何 CAN 帧。</div>
<div id="frames"><div class="empty">等待 CAN1 报文…</div></div>
<p class="muted">2011 Cross Golf (Golf Plus/PQ35) 舒适 CAN 抓帧固件。无车辆控制功能。请勿驾驶时操作。</p>
</main>
<script>
let lastSeq=-1,lastFrames=[];
const $=id=>document.getElementById(id);
const fmtId=f=>(f.ext?'扩展 ':'标准 ')+'0x'+Number(f.id).toString(16).toUpperCase().padStart(f.ext?8:3,'0');
const render=()=>{const b=$('frames');if(!lastFrames.length){b.innerHTML='<div class="empty">等待 CAN1 报文…</div>';return;}
 b.innerHTML=lastFrames.map(f=>f.mark?('<div class="fr"><span class="mk">◆ '+f.ms/1000+'s 标记: '+f.label+'</span></div>'):('<div class="fr"><span class="seq">#'+f.seq+'</span> <span class="t">'+(f.ms/1000).toFixed(3)+'s</span> <span class="id">'+fmtId(f)+'</span> <span class="dlc">['+f.len+']</span> <span class="dat">'+(f.rtr?'RTR':(f.data||'—'))+'</span></div>')).join('');
 b.scrollTop=b.scrollHeight;};
const update=s=>{
 $('canstate').textContent=s.canReady?'LISTEN_ONLY · 正常':'初始化失败 / 模式='+s.mode;
 $('canstate').className=s.canReady?'':'bad';
 $('capstate').textContent=s.capturing?'抓帧中':'已停止';
 $('capstate').className=s.capturing?'big':'warn';
 $('start').className=s.capturing?'on':'';
 $('total').textContent=s.total;
 $('ring').textContent=s.ringCount+' / '+s.ringCapacity+(s.overwritten?(' (覆盖'+s.overwritten+')'):'');
 $('uniq').textContent=s.uniqueStd;
 $('rpm').textContent=(s.rpm===null?'—':s.rpm+' rpm');
 $('marks').textContent=s.markers;
 $('hint').textContent=s.canReady?('AP '+s.ssid+' · '+s.url):'CAN1 初始化失败，看 USB 串口 115200 日志。';
};
const refresh=async()=>{try{
 const rs=await Promise.all([fetch('/api/status',{cache:'no-store'}),fetch('/api/frames',{cache:'no-store'})]);
 const s=await rs[0].json(),d=await rs[1].json();update(s);
 const tail=d.frames.length?d.frames[d.frames.length-1].seq:-1;
 if(tail!==lastSeq||d.frames.length!==lastFrames.length){lastSeq=tail;lastFrames=d.frames;render();}
}catch(e){$('canstate').textContent='连接断开，重试中…';$('canstate').className='bad';}};
$('start').onclick=async()=>{await fetch('/api/capture/start',{method:'POST'});refresh();};
$('stop').onclick=async()=>{await fetch('/api/capture/stop',{method:'POST'});refresh();};
const LABELS=['左转向','右转向','双闪','左前门','右前门','左后门','右后门','后备箱','AC开','AC关','大灯','远光','雾灯','刹车','解锁','上锁'];
const mk$=document.getElementById('markbtns');
LABELS.forEach(l=>{const b=document.createElement('button');b.textContent=l;b.style.cssText='padding:8px 10px;font-size:13px';
 b.onclick=async()=>{b.disabled=true;await fetch('/api/mark?label='+encodeURIComponent(l),{method:'POST'});b.disabled=false;refresh();};mk$.appendChild(b);});
$('csv').onclick=()=>{location.href='/capture.csv';};
refresh();setInterval(refresh,700);
</script></body></html>)HTML"));
}

static void handleStatus()
{
    String out; out.reserve(420);
    out += F("{\"canReady\":"); out += g_can_ready ? F("true") : F("false");
    out += F(",\"mode\":"); out += (unsigned)g_can_mode;
    out += F(",\"capturing\":"); out += g_capturing ? F("true") : F("false");
    out += F(",\"total\":"); out += (unsigned long)g_total_frames;
    out += F(",\"uniqueStd\":"); out += (unsigned)g_unique_std;
    out += F(",\"ringCount\":"); out += (unsigned long)g_ring_count;
    out += F(",\"ringCapacity\":"); out += (unsigned long)g_ring_cap;
    out += F(",\"overwritten\":"); out += (unsigned long)g_overwritten;
    out += F(",\"markers\":"); out += (unsigned)g_marker_count;
    out += F(",\"rpm\":");
    if (g_rpm_ms == 0 || (millis() - g_rpm_ms) > 2000) out += F("null");
    else out += (unsigned long)(g_rpm_x4 / 4);
    out += F(",\"ssid\":\""); out += g_ap_ssid;
    out += F("\",\"url\":\"http://"); out += g_ap_ip;
    out += F("/\"}");
    sendJson(out);
}

static void handleFrames()
{
    String out; out.reserve(220 + PREVIEW_FRAMES * 110);
    out += F("{\"ok\":true,\"frames\":[");
    uint32_t n = g_ring_count < PREVIEW_FRAMES ? g_ring_count : PREVIEW_FRAMES;
    bool first = true;
    for (uint32_t i = 0; i < n; ++i)
    {
        uint32_t index = (g_ring_head + g_ring_cap - n + i) % g_ring_cap;
        const CapturedFrame &f = g_ring[index];
        if (!first) out += ','; first = false;
        out += F("{\"seq\":"); out += (unsigned long)f.seq;
        out += F(",\"ms\":"); out += (unsigned long)f.ms;
        out += F(",\"id\":"); out += (unsigned long)f.id;
        out += F(",\"ext\":"); out += (f.flags & FRAME_EXTENDED) ? 1 : 0;
        out += F(",\"rtr\":"); out += (f.flags & FRAME_RTR) ? 1 : 0;
        out += F(",\"len\":"); out += (unsigned)f.len;
        out += F(",\"data\":\"");
        if (!(f.flags & FRAME_RTR)) for (uint8_t j = 0; j < f.len; ++j) appendHexByte(out, f.data[j]);
        out += F("\"}");
    }
    // append recent markers as preview rows
    for (uint8_t m = 0; m < g_marker_count; ++m)
    {
        if (g_markers[m].ms < (g_ring_count ? g_ring[(g_ring_head + g_ring_cap - n) % g_ring_cap].ms : 0)) continue;
        if (!first) out += ','; first = false;
        out += F("{\"mark\":1,\"ms\":"); out += (unsigned long)g_markers[m].ms;
        out += F(",\"label\":\""); out += g_markers[m].label; out += F("\"}");
    }
    out += F("]}");
    sendJson(out);
}

static void handleCaptureStart()
{
    g_capturing = true;
    server.send(200, "application/json", "{\"ok\":true,\"capturing\":true}");
}
static void handleCaptureStop()
{
    g_capturing = false;
    server.send(200, "application/json", "{\"ok\":true,\"capturing\":false}");
}
static void handleMark()
{
    String label = server.arg("label");
    label.replace(",", " "); label.replace("\"", " "); label.replace("\r", " "); label.replace("\n", " ");
    if (label.length() == 0) label = "mark";
    if (g_marker_count < MARKER_MAX)
    {
        Marker &mk = g_markers[g_marker_count++];
        mk.ms = millis();
        strncpy(mk.label, label.c_str(), sizeof(mk.label) - 1);
        mk.label[sizeof(mk.label) - 1] = 0;
    }
    server.send(200, "application/json", "{\"ok\":true}");
}
static void handleClear()
{
    g_ring_head = 0; g_ring_count = 0; g_next_seq = 1; g_total_frames = 0;
    g_overwritten = 0; g_unique_std = 0; g_marker_count = 0;
    memset(g_std_seen, 0, sizeof(g_std_seen));
    server.send(200, "application/json", "{\"ok\":true}");
}

static void csvFrameRow(String &out, const CapturedFrame &f)
{
    out += (unsigned long)f.seq; out += ',';
    out += (unsigned long)f.ms; out += ',';
    out += (unsigned long)f.id; out += ',';
    out += (f.flags & FRAME_EXTENDED) ? 1 : 0; out += ',';
    out += (f.flags & FRAME_RTR) ? 1 : 0; out += ',';
    out += (unsigned)f.len; out += ',';
    if (!(f.flags & FRAME_RTR)) for (uint8_t j = 0; j < f.len; ++j) appendHexByte(out, f.data[j]);
    out += ",\r\n";
}
static void csvMarkerRow(String &out, const Marker &m)
{
    out += ','; out += (unsigned long)m.ms; out += ",,,,,,\""; out += m.label; out += "\"\r\n";
}

static void handleCaptureCsv()
{
    server.sendHeader("Cache-Control", "no-store");
    server.sendHeader("Content-Disposition", "attachment; filename=comfort_can_capture.csv");
    server.setContentLength(CONTENT_LENGTH_UNKNOWN);
    server.send(200, "text/csv; charset=utf-8", "");
    String chunk; chunk.reserve(2048);
    chunk += F("seq,time_ms,id,ext,rtr,len,data,note\r\n");
    uint32_t fi = 0; uint8_t mi = 0;
    uint32_t start = (g_ring_head + g_ring_cap - g_ring_count) % g_ring_cap;
    while (fi < g_ring_count || mi < g_marker_count)
    {
        bool haveF = fi < g_ring_count;
        bool haveM = mi < g_marker_count;
        uint32_t fms = haveF ? g_ring[(start + fi) % g_ring_cap].ms : 0xFFFFFFFFUL;
        uint32_t mms = haveM ? g_markers[mi].ms : 0xFFFFFFFFUL;
        if (haveM && (!haveF || mms <= fms)) { csvMarkerRow(chunk, g_markers[mi++]); }
        else { csvFrameRow(chunk, g_ring[(start + fi) % g_ring_cap]); ++fi; }
        if (chunk.length() > 1500) { server.sendContent(chunk); chunk = ""; }
    }
    if (chunk.length()) server.sendContent(chunk);
    server.sendContent("");
}

static void handleFavicon() { server.send(204, "text/plain", ""); }

void setup()
{
    Serial.begin(115200);
    pinMode(CAN_TX, INPUT_PULLUP); // unused CAN2: keep transceiver TXD recessive
    pinMode(CAN_RX, INPUT);
    delay(1200);
    Serial.println();
    Serial.println("=== T-2Can-FD V1.0 : comfort-CAN raw capture (Golf Plus / PQ35) ===");
    Serial.println("CAN1/A: MCP2518FD | Classic CAN 2.0B | 100 kbps | LISTEN ONLY");
    Serial.println("CAN2/B: NOT initialized");
    allocRing();
    initWifiAp();
    server.on("/", HTTP_GET, handleRoot);
    server.on("/api/status", HTTP_GET, handleStatus);
    server.on("/api/frames", HTTP_GET, handleFrames);
    server.on("/api/capture/start", HTTP_POST, handleCaptureStart);
    server.on("/api/capture/stop", HTTP_POST, handleCaptureStop);
    server.on("/api/mark", HTTP_POST, handleMark);
    server.on("/api/clear", HTTP_POST, handleClear);
    server.on("/capture.csv", HTTP_GET, handleCaptureCsv);
    server.on("/favicon.ico", HTTP_GET, handleFavicon);
    server.begin();
    Serial.printf("[HTTP] http://%s/\n", g_ap_ip);
    initCanAListenOnly100k();
    Serial.println("[CAP] ready. Phone: start -> stimuli+marks -> stop -> download CSV (before power off).");
}

void loop()
{
    server.handleClient();
    pollCanA();
    delay(1);
}
