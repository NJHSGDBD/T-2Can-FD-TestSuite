/*
 * T-2Can-FD V1.0 - passive CAN1 monitor for 2011 VW Cross Golf (PQ35)
 *
 * CAN1 / MCP2518FD is configured as Classic CAN 2.0B, 500 kbit/s,
 * CAN_LISTEN_ONLY_MODE.  There is intentionally no transmit call in this
 * sketch: the board does not ACK, does not send error frames, and does not
 * inject any frames into the vehicle bus.
 *
 * A small Wi-Fi AP serves a phone-friendly live frame list.  USB-C CDC serial
 * is also available at 115200 for startup/diagnostic logs.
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
static const uint8_t AP_CHANNEL = 1;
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
#frames{font-family:Consolas,monospace;font-size:12.5px;line-height:1.55;height:55vh;overflow:auto;background:#070b0f;border:1px solid #2d3e4b;border-radius:8px;padding:8px 9px;white-space:nowrap}
.fr{padding:3px 0;border-bottom:1px solid #16222c}.seq{color:#768c9d}.t{color:#9bb6c8}.id{color:#7bd4ff;font-weight:700}.dlc{color:#9eaab4}.dat{color:#e7edaa}.meta{color:#e5945a}
.empty{color:#8296a6;padding:18px 4px}
</style></head><body>
<header><h1>VW PQ35 动力 CAN 监听</h1><div class="muted">T-2Can-FD V1.0 · CAN1 (MCP2518FD) · 500 kbps · Classic CAN</div><div class="pill">LISTEN ONLY · 不发 ACK / 不发帧</div></header>
<main class="wrap">
<div class="card"><div class="rowline"><span>控制器状态</span><b id="canstate">检查中…</b></div><div class="rowline"><span>已收帧数</span><b class="big" id="total">0</b></div><div class="rowline"><span>不同标准 ID</span><b id="uniq">0</b></div><div class="rowline"><span>最近一帧</span><b id="last">尚未收到</b></div><div class="rowline"><span>历史缓存</span><b id="ring">0 / 300</b></div><div class="muted" id="hint" style="margin-top:8px">接车后若帧数一直为 0：确认接的是 CAN1、CANH/CANL 未反接、车辆已上电，且取的是 500 kbps 动力 CAN。</div></div>
<div><button id="pause">暂停刷新</button><button id="clear">清空计数</button><button id="csv">保存当前列表 CSV</button></div>
<div class="muted" style="margin:8px 0">显示最近 300 帧；暂停后可以滚动屏幕。网页只读，不能也不会发送任何 CAN 帧。</div>
<div id="frames"><div class="empty">等待 CAN1 报文…</div></div>
<p class="muted">这是 2011 VW Cross Golf (PQ35) 台架/诊断用监听固件。本固件未实现任何车辆控制功能。请勿在驾驶时操作。</p>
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
  $('canstate').textContent=s.canReady?'LISTEN_ONLY · 正常':'初始化失败 / 模式='+s.mode;
  $('canstate').className=s.canReady?'':'bad';
  $('total').textContent=s.total;
  $('uniq').textContent=s.uniqueStd;
  $('ring').textContent=s.ringCount+' / '+s.ringCapacity;
  if(s.lastRxAgeMs===null){$('last').textContent='尚未收到';$('last').className='warn';}
  else{$('last').textContent=(s.lastRxAgeMs/1000).toFixed(1)+' 秒前';$('last').className=(s.lastRxAgeMs>2000?'warn':'');}
  $('hint').textContent=s.canReady?('AP '+s.ssid+' · '+s.url):'CAN1 初始化失败。请查看 USB 串口 115200 的启动日志。';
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
    out.reserve(420);
    out += F("{\"canReady\":");
    out += g_can_ready ? F("true") : F("false");
    out += F(",\"mode\":");
    out += (unsigned)g_can_mode;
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

void setup()
{
    Serial.begin(115200);
    pinMode(CAN_TX, INPUT_PULLUP); // unused CAN2: keep its transceiver TXD recessive
    pinMode(CAN_RX, INPUT);
    delay(1200);
    Serial.println();
    Serial.println("=== T-2Can-FD V1.0 : VW PQ35 powertrain CAN sniffer ===");
    Serial.println("Board: T-2Can-FD V1.0 | 2011 VW Cross Golf (PQ35) target");
    Serial.println("CAN1: MCP2518FD | Classic CAN 2.0B | 500 kbps | LISTEN ONLY");
    Serial.println("CAN2: NOT initialized");

    initWifiAp();
    server.on("/", HTTP_GET, handleRoot);
    server.on("/api/status", HTTP_GET, handleStatus);
    server.on("/api/frames", HTTP_GET, handleFrames);
    server.on("/api/clear", HTTP_POST, handleClear);
    server.on("/favicon.ico", HTTP_GET, handleFavicon);
    server.begin();
    Serial.printf("[HTTP] http://%s/\n", g_ap_ip);

    initCanAListenOnly();
}

void loop()
{
    server.handleClient();
    pollCanA();
    delay(1);
}
