/*
 * T-2Can-FD single-board loopback self-test
 *
 * CAN A (MCP2518FD): internal loopback, 64-byte CAN FD frame at 500 kbps
 *                    arbitration / 2 Mbps data phase, 40 MHz crystal.
 * CAN B (ESP32-S3 TWAI): optional transceiver loopback plus the official
 *                        NO_ACK + self-reception test at 500 kbps.
 *
 * No external CAN node, bus wiring or termination is required. CAN A internal
 * loopback exercises the MCP2518FD controller and SPI path only; it does not
 * drive the CAN A transceiver or pins. The CAN B test does exercise TX/RX pins.
 */

#include <Arduino.h>
#include <SPI.h>
#include <string.h>

#include "driver/twai.h"
#include "mcp2518fd_can.h"
#include "pin_config.h"

#ifndef T_2Can_Fd
#error "This sketch requires the T-2Can-FD pin configuration (T_2Can_Fd)."
#endif

static const uint32_t FD_ID = 0x123;
static const size_t FD_LEN = 64;
static const uint32_t TWAI_ID = 0x321;
static const uint32_t ROUND_INTERVAL_MS = 2000;

static mcp2518fd Can_A(MCP2518_CS);
static uint8_t fd_tx[FD_LEN];
static uint8_t fd_rx[FD_LEN];
static bool g_can_a_ready = false;
static bool g_twai_ready = false;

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

static const char *twai_state_name(twai_state_t state)
{
    switch (state)
    {
    case TWAI_STATE_STOPPED:
        return "STOPPED";
    case TWAI_STATE_RUNNING:
        return "RUNNING";
    case TWAI_STATE_BUS_OFF:
        return "BUS_OFF";
    case TWAI_STATE_RECOVERING:
        return "RECOVERING";
    default:
        return "UNKNOWN";
    }
}

static bool initCanALoopback()
{
    Can_A.setMode(CAN_INTERNAL_LOOPBACK_MODE);
    SPI.begin(MCP2518_SCLK, MCP2518_MISO, MCP2518_MOSI, MCP2518_CS);

    uint8_t begin_rc = Can_A.begin(CAN_500K_2M, MCP2518FD_40MHz);
    Can_A.__flgFDF = 1;

    // __setMode() only writes REQOP; give the controller time to report OPMOD.
    uint8_t mode = 0xFF;
    uint32_t start = millis();
    while (millis() - start < 200)
    {
        mode = Can_A.getMode();
        if (mode == CAN_INTERNAL_LOOPBACK_MODE)
        {
            break;
        }
        delay(2);
    }

    uint32_t control = readRegister(cREGADDR_CiCON);
    uint32_t nominal = readRegister(cREGADDR_CiNBTCFG);
    uint32_t data = readRegister(cREGADDR_CiDBTCFG);
    uint32_t device_id = readRegister(cREGADDR_DEVID);
    bool registers_ok = control != 0 && control != 0xFFFFFFFFUL &&
                        nominal != 0 && nominal != 0xFFFFFFFFUL &&
                        data != 0 && data != 0xFFFFFFFFUL;
    bool ok = begin_rc == CAN_OK && registers_ok && mode == CAN_INTERNAL_LOOPBACK_MODE;

    Serial.printf("[CAN A] init %s | rc=%u mode=%u expected=%u clock=40MHz arb=500k data=2M\n",
                  ok ? "OK" : "FAIL", (unsigned)begin_rc, (unsigned)mode,
                  (unsigned)CAN_INTERNAL_LOOPBACK_MODE);
    Serial.printf("[CAN A] CiCON=0x%08lX CiNBTCFG=0x%08lX CiDBTCFG=0x%08lX DEVID=0x%08lX (info only)\n",
                  (unsigned long)control, (unsigned long)nominal,
                  (unsigned long)data, (unsigned long)device_id);
    return ok;
}

static void runCanALoopbackRound(uint32_t round)
{
    if (!g_can_a_ready)
    {
        return;
    }

    for (size_t i = 0; i < FD_LEN; ++i)
    {
        fd_tx[i] = (uint8_t)(0x41 + i * 3 + round);
    }

    // The Longan sendMsgBuf() return value is always CAN_OK. PASS/FAIL below
    // is based only on the independently received frame and its payload.
    uint8_t tx_rc = Can_A.sendMsgBuf(FD_ID, 0, CANFD::len2dlc(FD_LEN), fd_tx);

    bool received = false;
    uint8_t rx_len = 0;
    unsigned long rx_id = 0;
    uint32_t start = millis();
    while (millis() - start < 500)
    {
        if (Can_A.checkReceive() == CAN_MSGAVAIL)
        {
            memset(fd_rx, 0, sizeof(fd_rx));
            Can_A.readMsgBuf(&rx_len, fd_rx);
            rx_id = Can_A.getCanId();
            received = true;
            break;
        }
        delay(1);
    }

    bool data_ok = received && rx_len == FD_LEN &&
                   rx_id == FD_ID && memcmp(fd_tx, fd_rx, FD_LEN) == 0;
    Serial.printf("[CAN A] round=%lu internal FD loopback %s | tx_rc=%u rx=%d id=0x%lX len=%u data_match=%d\n",
                  (unsigned long)round, data_ok ? "PASS" : "FAIL", (unsigned)tx_rc,
                  received ? 1 : 0, rx_id, (unsigned)rx_len, data_ok ? 1 : 0);
    if (!data_ok)
    {
        uint8_t err_flags = 0;
        Can_A.checkError(&err_flags);
        uint32_t trec = readRegister(cREGADDR_CiTREC);
        Serial.printf("[CAN A] loopback diagnostic: error_flags=0x%02X CiTREC=0x%08lX\n",
                      (unsigned)err_flags, (unsigned long)trec);
    }
}

static bool testCanBElectricalLoopback()
{
    pinMode(CAN_RX, INPUT);
    pinMode(CAN_TX, OUTPUT);
    int tx_hi = 0, tx_lo = 0, rx_hi = 0, rx_lo = 0;
    const int count = 200;
    for (int i = 0; i < count; ++i)
    {
        digitalWrite(CAN_TX, HIGH);
        delayMicroseconds(200);
        if (digitalRead(CAN_TX) == HIGH)
            ++tx_hi;
        if (digitalRead(CAN_RX) == HIGH)
            ++rx_hi;
        digitalWrite(CAN_TX, LOW);
        delayMicroseconds(200);
        if (digitalRead(CAN_TX) == LOW)
            ++tx_lo;
        if (digitalRead(CAN_RX) == LOW)
            ++rx_lo;
    }
    digitalWrite(CAN_TX, HIGH);
    bool ok = tx_hi == count && tx_lo == count && rx_hi == count && rx_lo == count;
    Serial.printf("[CAN B] transceiver pin loopback %s | TX high=%d/%d low=%d/%d | RX high=%d/%d low=%d/%d\n",
                  ok ? "PASS" : "FAIL", tx_hi, count, tx_lo, count, rx_hi, count, rx_lo, count);
    return ok;
}

static bool initCanBTwaiNoAck()
{
    twai_general_config_t general = TWAI_GENERAL_CONFIG_DEFAULT(
        (gpio_num_t)CAN_TX, (gpio_num_t)CAN_RX, TWAI_MODE_NO_ACK);
    twai_timing_config_t timing = TWAI_TIMING_CONFIG_500KBITS();
    twai_filter_config_t filter = TWAI_FILTER_CONFIG_ACCEPT_ALL();

    esp_err_t installed = twai_driver_install(&general, &timing, &filter);
    esp_err_t started = installed == ESP_OK ? twai_start() : ESP_FAIL;
    bool ok = installed == ESP_OK && started == ESP_OK;
    Serial.printf("[CAN B] TWAI NO_ACK+self-reception init %s | install=%d start=%d bitrate=500k\n",
                  ok ? "OK" : "FAIL", (int)installed, (int)started);
    return ok;
}

static void runCanBTwaiRound(uint32_t round)
{
    if (!g_twai_ready)
    {
        return;
    }

    twai_message_t message = {};
    message.identifier = TWAI_ID;
    message.data_length_code = 8;
    message.self = 1;
    for (uint8_t i = 0; i < message.data_length_code; ++i)
    {
        message.data[i] = (uint8_t)(0x80 + i + round);
    }

    esp_err_t queued = twai_transmit(&message, pdMS_TO_TICKS(100));
    twai_message_t received = {};
    bool got = false;
    uint32_t start = millis();
    while (millis() - start < 300)
    {
        if (twai_receive(&received, pdMS_TO_TICKS(20)) == ESP_OK)
        {
            got = true;
            break;
        }
    }

    bool data_ok = got && received.identifier == TWAI_ID &&
                   received.data_length_code == 8 && !received.rtr &&
                   memcmp(received.data, message.data, 8) == 0;
    twai_status_info_t status = {};
    twai_get_status_info(&status);
    Serial.printf("[CAN B] round=%lu TWAI NO_ACK+selfRx %s | txq=%d rx=%d id=0x%lX len=%u data_match=%d self_flag=%d state=%s txerrcnt=%lu rxerrcnt=%lu buserr=%lu\n",
                  (unsigned long)round, data_ok ? "PASS" : "FAIL", (int)queued,
                  got ? 1 : 0, (unsigned long)received.identifier,
                  (unsigned)received.data_length_code, data_ok ? 1 : 0,
                  (int)received.self, twai_state_name(status.state),
                  (unsigned long)status.tx_error_counter,
                  (unsigned long)status.rx_error_counter,
                  (unsigned long)status.bus_error_count);
}

void setup()
{
    Serial.begin(115200);
    delay(1500);
    Serial.println();
    Serial.println("=== T-2Can-FD pure software loopback self-test ===");
    Serial.println("No external CAN peer, no bus jumpers, no termination needed.");
    Serial.println("CAN A: MCP2518FD internal loopback (controller/SPI/FIFO path only)");
    Serial.println("CAN B: TWAI NO_ACK + self-reception (uses on-board transceiver TX/RX path)");
    Serial.println("Build: fd_selftest_20261223");
    Serial.println("----------------------------------------------------------");

    g_can_a_ready = initCanALoopback();
    testCanBElectricalLoopback();
    g_twai_ready = initCanBTwaiNoAck();

    Serial.println("----------------------------------------------------------");
    Serial.println("Repeating tests every 2 seconds...");
}

void loop()
{
    static uint32_t round = 0;
    static uint32_t last = 0;
    uint32_t now = millis();
    if (round != 0 && now - last < ROUND_INTERVAL_MS)
    {
        delay(10);
        return;
    }
    last = now;
    ++round;
    runCanALoopbackRound(round);
    runCanBTwaiRound(round);
}
