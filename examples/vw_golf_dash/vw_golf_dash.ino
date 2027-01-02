/*
 * T-2Can-FD V1.0 - VW PQ35 (2011 Cross Golf) dashboard link + full capture
 *
 * CAN1 / MCP2518FD: Classic CAN 2.0B, 500 kbit/s, CAN_LISTEN_ONLY_MODE.
 * Nothing in this sketch transmits a CAN frame or ACKs the bus.
 *
 * Three outputs, all fed from the same CAN A receive loop:
 *
 *  1. BLE   "T2CAN-VW" ffe0 / ffe1, one 8-byte notify packet every 50 ms
 *           (same layout as the old dash_ble.h: speed x100, rpm /0.25,
 *            flags: bit0 left, bit1 right, bit2 hazard, bit3 valid, byte5 seq).
 *           Turn signals now come from 0x531 Blink_Status (bit8/bit9), the
 *           source verified on this car on 2027-01-02.  The old 0x390 / 0x320
 *           blinker bits never move on this car.
 *
 *  2. WiFi STA to the phone hotspot ("Xiaomi 14" / "njhsgdbd" by default).
 *     Every second the board broadcasts a UDP beacon on port 33333:
 *         T2CAN-VW;ip=<ip>;port=3333;fw=2\n
 *     so the Android app can find it without a fixed IP.
 *
 *  3. TCP port 3333 - full raw frame stream.
 *     App connects, immediately sends 4 bytes little-endian `sinceSeq`:
 *         0        -> stream starts at the next received frame
 *         other    -> replay ring from sinceSeq+1 if still in the ring,
 *                     then follow live (lets the app fill a reconnect gap)
 *     The board answers with batches:
 *         header 8 bytes: 'V','C', version=1, type=1, count (u16 LE), reserved
 *         then count x 24-byte CapturedFrame records:
 *             u32 seq, u32 time_ms, u32 id, u8 len, u8 flags, u8 data[8], pad[2]
 *             (flags: bit0 extended, bit1 RTR; little endian)
 *         count = 0 is a heartbeat (sent once a second when the bus is quiet).
 *
 * The PSRAM ring (200 000 frames by default, falls back to smaller sizes)
 * is always being written.  At the captured rate of ~835 frames/s it holds
 * roughly four minutes - enough to backfill a short reconnect gap.
 */

#include <Arduino.h>
#include <SPI.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#include <esp_heap_caps.h>
#include <string.h>

#include "mcp2518fd_can.h"
#include "pin_config.h"

#ifndef T_2Can_Fd
#error "This sketch requires the T-2Can-FD pin configuration (T_2Can_Fd)."
#endif

static const char *WIFI_SSID = "Xiaomi 14";
static const char *WIFI_PASS = "njhsgdbd";

static const uint16_t UDP_BEACON_PORT = 33333;
static const uint16_t TCP_STREAM_PORT = 3333;
static const uint32_t BLE_PERIOD_MS = 50;
static const uint16_t RX_BUDGET_PER_LOOP = 64;
static const uint32_t STREAM_BATCH_MAX = 48;
static const uint32_t STREAM_BATCH_WAIT_MS = 30;

// ------------------------------------------------------------------ CAN ring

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
static_assert(sizeof(CapturedFrame) == 24, "stream record must stay 24 bytes");

static mcp2518fd Can_A(MCP2518_CS);

static CapturedFrame *g_ring = nullptr;
static uint32_t g_ring_cap = 0;
static uint32_t g_ring_head = 0;   // next write index
static uint32_t g_ring_count = 0;  // valid records in ring
static uint32_t g_next_seq = 1;    // seq of the next received frame
static uint32_t g_total_frames = 0;

static bool g_can_ready = false;
static uint8_t g_can_mode = 0xFF;
static uint32_t g_last_rx_ms = 0;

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

static bool allocRing()
{
    const uint32_t tries[] = {200000, 120000, 60000, 20000};
    for (uint32_t cap : tries)
    {
        g_ring = (CapturedFrame *)heap_caps_malloc((size_t)cap * sizeof(CapturedFrame), MALLOC_CAP_SPIRAM);
        if (g_ring)
        {
            g_ring_cap = cap;
            break;
        }
    }
    Serial.printf("[CAP] PSRAM ring capacity=%lu frames (%u bytes/frame)\n",
                  (unsigned long)g_ring_cap, (unsigned)sizeof(CapturedFrame));
    return g_ring != nullptr;
}

// --------------------------------------------------------- dashboard decode

static uint16_t g_speed_raw = 0;  // 0.01 km/h per count
static uint16_t g_rpm_raw = 0;    // 0.25 rpm per count
static bool g_turn_left = false;
static bool g_turn_right = false;
static bool g_seen_speed = false;
static bool g_seen_rpm = false;
static uint32_t g_last_speed_ms = 0;
static uint32_t g_last_rpm_ms = 0;

static void decodeForDashboard(uint32_t id, const uint8_t *data, uint8_t len, uint32_t now)
{
    if (id == 0x320 && len >= 5)
    {
        // Kombi_1 Geschwindigkeit__Kombi_1_ : bit 25, 15 bit Intel, x0.01 km/h
        uint32_t v = (uint32_t)data[3] | ((uint32_t)data[4] << 8);
        g_speed_raw = (uint16_t)((((uint32_t)data[3] >> 1) | ((uint32_t)data[4] << 7)) & 0x7FFF);
        (void)v;
        g_seen_speed = true;
        g_last_speed_ms = now;
    }
    else if (id == 0x280 && len >= 4)
    {
        // Motor_1 Motordrehzahl : bit 16, 16 bit Intel, x0.25 rpm
        g_rpm_raw = (uint16_t)((uint32_t)data[2] | ((uint32_t)data[3] << 8));
        g_seen_rpm = true;
        g_last_rpm_ms = now;
    }
    else if (id == 0x531 && len >= 2)
    {
        // Blink_Status: byte1 bit0 = left on-phase, bit1 = right on-phase
        g_turn_left = (data[1] & 0x01) != 0;
        g_turn_right = (data[1] & 0x02) != 0;
    }
}

static void recordFrame(uint32_t id, uint8_t len, bool extended, bool rtr, const uint8_t *data)
{
    if (!g_ring || g_ring_cap == 0)
    {
        return;
    }
    const uint32_t now = millis();
    CapturedFrame &f = g_ring[g_ring_head];
    memset(&f, 0, sizeof(f));
    f.seq = g_next_seq++;
    f.ms = now;
    f.id = id;
    f.len = len > 8 ? 8 : len;
    f.flags = (extended ? FRAME_EXTENDED : 0) | (rtr ? FRAME_RTR : 0);
    if (!rtr && f.len)
    {
        memcpy(f.data, data, f.len);
    }

    ++g_total_frames;
    g_last_rx_ms = now;

    if (!extended)
    {
        decodeForDashboard(id, f.data, f.len, now);
    }

    g_ring_head = (g_ring_head + 1) % g_ring_cap;
    if (g_ring_count < g_ring_cap)
    {
        ++g_ring_count;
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
        const uint32_t id = (uint32_t)Can_A.getCanId();
        recordFrame(id, len > 8 ? 8 : len, Can_A.isExtendedFrame(), Can_A.isRemoteRequest(), raw);
    }
}

static bool initCanAListenOnly()
{
    Can_A.setMode(CAN_LISTEN_ONLY_MODE);
    SPI.begin(MCP2518_SCLK, MCP2518_MISO, MCP2518_MOSI, MCP2518_CS);
    uint8_t begin_rc = Can_A.begin(CAN20_500KBPS, MCP2518FD_40MHz);
    Can_A.__flgFDF = 0;  // classic CAN only; never used for transmit here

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

    const uint32_t control = readRegister(cREGADDR_CiCON);
    const uint32_t nominal = readRegister(cREGADDR_CiNBTCFG);
    const bool registers_ok = control != 0 && control != 0xFFFFFFFFUL &&
                              nominal != 0 && nominal != 0xFFFFFFFFUL;
    g_can_ready = begin_rc == CAN_OK && mode == CAN_LISTEN_ONLY_MODE && registers_ok;

    Serial.printf("[CAN1] MCP2518FD init %s | rc=%u mode=%u expected=%u clock=40MHz classic=500k\n",
                  g_can_ready ? "OK" : "FAIL", (unsigned)begin_rc, (unsigned)mode,
                  (unsigned)CAN_LISTEN_ONLY_MODE);
    Serial.printf("[CAN1] CiCON=0x%08lX CiNBTCFG=0x%08lX (listen-only: no ACK, no TX)\n",
                  (unsigned long)control, (unsigned long)nominal);
    return g_can_ready;
}

// ----------------------------------------------------------------------- BLE

static const char *DASH_BLE_NAME = "T2CAN-VW";
static const char *DASH_SERVICE_UUID = "0000ffe0-0000-1000-8000-00805f9b34fb";
static const char *DASH_DATA_UUID = "0000ffe1-0000-1000-8000-00805f9b34fb";

static volatile bool g_ble_connected = false;
static BLECharacteristic *g_ble_data = nullptr;
static uint8_t g_ble_seq = 0;

class DashBleServerCallbacks : public BLEServerCallbacks
{
public:
    void onConnect(BLEServer *server) override
    {
        (void)server;
        g_ble_connected = true;
        Serial.println("#BLE connected");
    }
    void onDisconnect(BLEServer *server) override
    {
        (void)server;
        g_ble_connected = false;
        Serial.println("#BLE disconnected");
        BLEDevice::startAdvertising();
    }
};

static bool dashBleBegin()
{
    BLEDevice::init(DASH_BLE_NAME);
    BLEServer *server = BLEDevice::createServer();
    server->setCallbacks(new DashBleServerCallbacks());
    BLEService *service = server->createService(DASH_SERVICE_UUID);
    g_ble_data = service->createCharacteristic(
        DASH_DATA_UUID,
        BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
    g_ble_data->addDescriptor(new BLE2902());
    service->start();

    BLEAdvertising *adv = BLEDevice::getAdvertising();
    adv->addServiceUUID(DASH_SERVICE_UUID);
    adv->setScanResponse(true);
    adv->setMinPreferred(0x06);
    adv->setMaxPreferred(0x12);
    BLEDevice::startAdvertising();
    Serial.printf("#BLE advertising as %s, 20 Hz notify\n", DASH_BLE_NAME);
    return true;
}

static void dashBleNotify(const uint8_t *data, size_t len)
{
    if (!g_ble_connected || g_ble_data == nullptr)
    {
        return;
    }
    g_ble_data->setValue(const_cast<uint8_t *>(data), len);
    g_ble_data->notify();
}

static void bleTick()
{
    static uint32_t last = 0;
    const uint32_t now = millis();
    if (now - last < BLE_PERIOD_MS)
    {
        return;
    }
    last = now;

    const bool valid = g_seen_speed && g_seen_rpm &&
                       (uint32_t)(now - g_last_speed_ms) < 2000u &&
                       (uint32_t)(now - g_last_rpm_ms) < 2000u;

    uint8_t flags = 0;
    if (g_turn_left) flags |= 0x01;
    if (g_turn_right) flags |= 0x02;
    // bit2 = hazard: not identified in this car's capture yet, stays 0
    if (valid) flags |= 0x08;

    uint8_t pkt[8];
    pkt[0] = (uint8_t)(g_speed_raw & 0xFF);
    pkt[1] = (uint8_t)(g_speed_raw >> 8);
    pkt[2] = (uint8_t)(g_rpm_raw & 0xFF);
    pkt[3] = (uint8_t)(g_rpm_raw >> 8);
    pkt[4] = flags;
    pkt[5] = g_ble_seq++;
    pkt[6] = 0;
    pkt[7] = 0;
    dashBleNotify(pkt, sizeof(pkt));
}

// --------------------------------------------------------- WiFi STA + beacon

static WiFiUDP g_udp;
static WiFiServer g_tcp(TCP_STREAM_PORT);
static bool g_net_started = false;
static uint32_t g_last_wifi_attempt = 0;
static uint32_t g_last_beacon_ms = 0;

static void wifiService()
{
    if (WiFi.status() == WL_CONNECTED)
    {
        if (!g_net_started)
        {
            g_net_started = true;
            g_tcp.begin();
            g_udp.begin(UDP_BEACON_PORT);
            Serial.printf("[WiFi] STA connected | ip=%s | tcp=%u udp=%u\n",
                          WiFi.localIP().toString().c_str(),
                          (unsigned)TCP_STREAM_PORT, (unsigned)UDP_BEACON_PORT);
        }
        return;
    }

    if (g_net_started)
    {
        g_net_started = false;
        Serial.println("[WiFi] STA lost - retrying");
    }

    const uint32_t now = millis();
    if (now - g_last_wifi_attempt > 5000u)
    {
        g_last_wifi_attempt = now;
        Serial.printf("[WiFi] STA connecting to '%s' ...\n", WIFI_SSID);
        WiFi.begin(WIFI_SSID, WIFI_PASS);
    }
}

static void beaconTick()
{
    if (WiFi.status() != WL_CONNECTED)
    {
        return;
    }
    const uint32_t now = millis();
    if (now - g_last_beacon_ms < 1000u)
    {
        return;
    }
    g_last_beacon_ms = now;

    char msg[96];
    snprintf(msg, sizeof(msg), "T2CAN-VW;ip=%s;port=%u;fw=2\n",
             WiFi.localIP().toString().c_str(), (unsigned)TCP_STREAM_PORT);

    g_udp.beginPacket(IPAddress(255, 255, 255, 255), UDP_BEACON_PORT);
    g_udp.write((const uint8_t *)msg, strlen(msg));
    g_udp.endPacket();

    // Also unicast to the gateway (the phone itself when it is the hotspot).
    const IPAddress gw = WiFi.gatewayIP();
    if (gw != IPAddress(0, 0, 0, 0))
    {
        g_udp.beginPacket(gw, UDP_BEACON_PORT);
        g_udp.write((const uint8_t *)msg, strlen(msg));
        g_udp.endPacket();
    }
}

// ------------------------------------------------------------- TCP frame stream

// client state machine: 0 idle, 1 waiting for the 4-byte sinceSeq, 2 streaming
static WiFiClient g_client;
static uint8_t g_client_state = 0;
static uint8_t g_req[4] = {};
static uint8_t g_req_len = 0;
static uint32_t g_connect_ms = 0;
static uint32_t g_tx_next_seq = 1;
static uint32_t g_last_tx_ms = 0;
static uint8_t g_txbuf[8 + STREAM_BATCH_MAX * sizeof(CapturedFrame)];

static void closeClient()
{
    if (g_client)
    {
        g_client.stop();
    }
    g_client_state = 0;
    g_req_len = 0;
}

static void sendBatch(uint32_t count)
{
    if (!g_client || !g_client.connected())
    {
        return;
    }
    uint8_t *tx = g_txbuf;
    tx[0] = 'V';
    tx[1] = 'C';
    tx[2] = 1;  // protocol version
    tx[3] = 1;  // type: frame batch
    tx[4] = (uint8_t)(count & 0xFF);
    tx[5] = (uint8_t)((count >> 8) & 0xFF);
    tx[6] = 0;
    tx[7] = 0;
    if (count)
    {
        const uint32_t oldest = g_next_seq - g_ring_count;
        uint32_t idx = (g_ring_head + g_ring_cap - g_ring_count + (g_tx_next_seq - oldest)) % g_ring_cap;
        memcpy(tx + 8, &g_ring[idx], sizeof(CapturedFrame));
        for (uint32_t k = 1; k < count; ++k)
        {
            idx = (idx + 1) % g_ring_cap;
            memcpy(tx + 8 + k * sizeof(CapturedFrame), &g_ring[idx], sizeof(CapturedFrame));
        }
    }
    g_client.write(tx, 8 + count * sizeof(CapturedFrame));
}

static void tcpService()
{
    if (WiFi.status() != WL_CONNECTED)
    {
        return;
    }

    if (g_client_state == 0)
    {
        WiFiClient c = g_tcp.accept();
        if (c)
        {
            g_client = c;
            g_client_state = 1;
            g_req_len = 0;
            g_connect_ms = millis();
            Serial.println("[TCP] client connected, waiting sinceSeq");
        }
        return;
    }

    if (!g_client.connected())
    {
        Serial.println("[TCP] client disconnected");
        closeClient();
        return;
    }

    if (g_client_state == 1)
    {
        while (g_req_len < 4 && g_client.available() > 0)
        {
            g_req[g_req_len++] = (uint8_t)g_client.read();
        }
        if (g_req_len < 4)
        {
            if (millis() - g_connect_ms > 3000u)
            {
                Serial.println("[TCP] no sinceSeq request - dropping client");
                closeClient();
            }
            return;
        }
        const uint32_t since = (uint32_t)g_req[0] | ((uint32_t)g_req[1] << 8) |
                               ((uint32_t)g_req[2] << 16) | ((uint32_t)g_req[3] << 24);
        uint32_t start = g_next_seq;
        if (since != 0)
        {
            start = since + 1;
            const uint32_t oldest = g_next_seq - g_ring_count;
            if (start < oldest)
            {
                start = oldest;  // too old: start with what we still have (app sees a seq jump)
            }
        }
        g_tx_next_seq = start;
        g_client_state = 2;
        g_last_tx_ms = millis();
        Serial.printf("[TCP] since=%lu -> stream from seq=%lu (oldest=%lu next=%lu)\n",
                      (unsigned long)since, (unsigned long)g_tx_next_seq,
                      (unsigned long)(g_next_seq - g_ring_count), (unsigned long)g_next_seq);
        return;
    }

    // streaming: discard anything the app sends (we only read the request)
    while (g_client.available() > 0)
    {
        (void)g_client.read();
    }

    uint32_t pending = (g_next_seq > g_tx_next_seq) ? (g_next_seq - g_tx_next_seq) : 0;
    const uint32_t now = millis();

    if (pending == 0)
    {
        if (now - g_last_tx_ms >= 1000u)
        {
            sendBatch(0);  // heartbeat, lets the app know the link is alive
            g_last_tx_ms = now;
        }
        return;
    }

    // accumulate a little so we send batches, not one frame per packet
    if (pending < STREAM_BATCH_MAX && now - g_last_tx_ms < STREAM_BATCH_WAIT_MS)
    {
        return;
    }

    // If the reader fell behind more than the whole ring, skip to what we still have.
    const uint32_t oldest = g_next_seq - g_ring_count;
    if (g_tx_next_seq < oldest)
    {
        g_tx_next_seq = oldest;
        pending = g_next_seq - g_tx_next_seq;
    }
    const uint32_t n = pending > STREAM_BATCH_MAX ? STREAM_BATCH_MAX : pending;
    sendBatch(n);
    g_tx_next_seq += n;
    g_last_tx_ms = now;
}

// -------------------------------------------------------------------- setup

void setup()
{
    Serial.begin(115200);
    delay(1200);
    Serial.println();
    Serial.println("=== T-2Can-FD V1.0 : VW PQ35 dashboard + full capture ===");
    Serial.println("CAN1: MCP2518FD | Classic CAN 2.0B | 500 kbps | LISTEN ONLY");

    allocRing();

    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    // BLE before WiFi: if WiFi modem sleep is disabled (setSleep(false)) and then
    // the BT controller is enabled, coex_core_enable aborts (esp-idf #9595).
    // So: no setSleep(false) here, and bring up BLE first.
    dashBleBegin();
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    initCanAListenOnly();
}

void loop()
{
    pollCanA();
    wifiService();
    if (WiFi.status() == WL_CONNECTED)
    {
        beaconTick();
        tcpService();
    }
    bleTick();
    delay(1);
}
