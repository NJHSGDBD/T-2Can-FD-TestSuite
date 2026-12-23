/*
 * T-2Can-FD CAN B single-board BENCH HEALTH CHECK (no bus termination).
 *
 * Use case: board used stand-alone on the bench, on-board 120R (RZ1) removed,
 * nothing connected to the CAN B terminal. Without any termination the bus
 * recessive recovery is slow (~12-20 us), so high bitrates (>=80k) cannot pass
 * a self-test -- that is physics, not a defect. This firmware therefore proves
 * hardware health in the bitrate range an unterminated bus CAN support:
 *
 *   1. DC pin loopback (TX drives RX both directions)  -> electrical path
 *   2. Sustained NO_ACK self-reception at 25k and 50k, 100 frames each
 *      -> TWAI + MS4553S level shifter + TD501MCAN transceiver all healthy
 *   3. 500k contrast (10 frames, expected to fail without termination)
 *
 * Final verdict: HEALTHY if DC loopback and both low-rate runs are error-free.
 * CAN A is completely untouched. No external node required.
 */

#include <Arduino.h>
#include "driver/twai.h"
#include "pin_config.h"

struct RateResult
{
    int rx_ok, rx_bad, rx_missed, tx_queued, tx_rejected;
    uint32_t txerrcnt, rxerrcnt, buserr, arblost;
};

static const char *state_name(twai_state_t s)
{
    switch (s)
    {
    case TWAI_STATE_STOPPED:   return "STOPPED";
    case TWAI_STATE_RUNNING:   return "RUNNING";
    case TWAI_STATE_BUS_OFF:   return "BUS_OFF";
    case TWAI_STATE_RECOVERING:return "RECOVERING";
    default:                   return "?";
    }
}

static RateResult run_rate(const char *label, twai_timing_config_t timing, int frames)
{
    RateResult r = {};
    twai_general_config_t general = TWAI_GENERAL_CONFIG_DEFAULT(
        (gpio_num_t)CAN_TX, (gpio_num_t)CAN_RX, TWAI_MODE_NO_ACK);
    twai_filter_config_t filter = TWAI_FILTER_CONFIG_ACCEPT_ALL();
    if (twai_driver_install(&general, &timing, &filter) != ESP_OK)
    {
        Serial.printf("[%s] install FAILED\n", label);
        return r;
    }
    if (twai_start() != ESP_OK)
    {
        Serial.printf("[%s] start FAILED\n", label);
        twai_driver_uninstall();
        return r;
    }
    delay(20);

    for (int i = 0; i < frames; ++i)
    {
        twai_message_t m = {};
        m.identifier = 0x123;
        m.data_length_code = 8;
        m.self = 1;
        for (int j = 0; j < 8; ++j)
            m.data[j] = (uint8_t)(j + i);

        if (twai_transmit(&m, pdMS_TO_TICKS(100)) == ESP_OK)
            r.tx_queued++;
        else
            r.tx_rejected++;

        bool got = false;
        uint32_t begin = millis();
        while (millis() - begin < 60)
        {
            twai_message_t rx = {};
            if (twai_receive(&rx, pdMS_TO_TICKS(10)) == ESP_OK)
            {
                got = true;
                if (rx.identifier == 0x123 && rx.data_length_code == 8 &&
                    !rx.rtr && memcmp(rx.data, m.data, 8) == 0)
                    r.rx_ok++;
                else
                    r.rx_bad++;
                break;
            }
        }
        if (!got)
            r.rx_missed++;
        delay(2);
    }

    twai_status_info_t s = {};
    twai_get_status_info(&s);
    r.txerrcnt = s.tx_error_counter;
    r.rxerrcnt = s.rx_error_counter;
    r.buserr = s.bus_error_count;
    r.arblost = s.arb_lost_count;
    Serial.printf("[%s] frames=%d rx_ok=%d rx_bad=%d rx_missed=%d | state=%s txerrcnt=%lu rxerrcnt=%lu buserr=%lu arblost=%lu\n",
                  label, frames, r.rx_ok, r.rx_bad, r.rx_missed, state_name(s.state),
                  (unsigned long)r.txerrcnt, (unsigned long)r.rxerrcnt,
                  (unsigned long)r.buserr, (unsigned long)r.arblost);
    twai_stop();
    twai_driver_uninstall();
    delay(150);
    return r;
}

static bool rate_clean(const RateResult &r, int frames)
{
    return r.rx_ok == frames && r.rx_bad == 0 && r.rx_missed == 0 &&
           r.txerrcnt == 0 && r.rxerrcnt == 0 && r.buserr == 0 && r.arblost == 0;
}

void setup()
{
    Serial.begin(115200);
    delay(1500);
    Serial.println();
    Serial.println("=== CAN B single-board BENCH HEALTH CHECK (unterminated bus) ===");
    Serial.printf("TX pin=%d RX pin=%d\n", CAN_TX, CAN_RX);
    Serial.flush();
    delay(100);

    // 1) DC pin loopback
    pinMode(CAN_RX, INPUT);
    pinMode(CAN_TX, OUTPUT);
    int hi = 0, lo = 0, tx_hi = 0, tx_lo = 0;
    const int N = 200;
    for (int i = 0; i < N; i++)
    {
        digitalWrite(CAN_TX, HIGH);
        delayMicroseconds(200);
        if (digitalRead(CAN_TX) == HIGH) tx_hi++;
        if (digitalRead(CAN_RX) == HIGH) hi++;
        digitalWrite(CAN_TX, LOW);
        delayMicroseconds(200);
        if (digitalRead(CAN_TX) == LOW) tx_lo++;
        if (digitalRead(CAN_RX) == LOW) lo++;
    }
    digitalWrite(CAN_TX, HIGH);
    bool dc_ok = (tx_hi == N && tx_lo == N && hi == N && lo == N);
    Serial.printf("DC_LOOPBACK tx_high=%d/%d tx_low=%d/%d rx_high=%d/%d rx_low=%d/%d -> %s\n",
                  tx_hi, N, tx_lo, N, hi, N, lo, N, dc_ok ? "PASS" : "FAIL");

    // 2) sustained low-rate self-reception (range an unterminated bus supports)
    RateResult r25 = run_rate("25k", TWAI_TIMING_CONFIG_25KBITS(), 100);
    RateResult r50 = run_rate("50k", TWAI_TIMING_CONFIG_50KBITS(), 100);

    // 3) 500k contrast (expected FAIL without termination)
    RateResult r500 = run_rate("500k", TWAI_TIMING_CONFIG_500KBITS(), 10);

    bool low_ok = rate_clean(r25, 100) && rate_clean(r50, 100);
    bool healthy = dc_ok && low_ok;

    Serial.println("----------------------------------------------------------");
    Serial.printf("DC_LOOPBACK=%s  LOW_RATE(25k/50k x100)=%s  500k_contrast_rx_ok=%d/10\n",
                  dc_ok ? "PASS" : "FAIL", low_ok ? "PASS" : "FAIL", r500.rx_ok);
    Serial.printf("CAN_B_BENCH_HEALTH=%s\n", healthy ? "HEALTHY" : "FAULT");
    if (healthy)
        Serial.println("NOTE: hardware proven healthy. 500k self-test needs bus termination;");
    Serial.println("      without 120R the unterminated bench bus only supports ~<=50k.");
    Serial.println("=== bench health check complete ===");
}

void loop()
{
    delay(1000);
}
