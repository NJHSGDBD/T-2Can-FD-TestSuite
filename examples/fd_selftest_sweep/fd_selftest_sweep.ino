/*
 * T-2Can-FD CAN B bitrate-threshold characterization.
 *
 * Follow-up to fd_selftest_b: that test passed at 25k and failed at
 * 125k/250k/500k. This sweep brackets the transition with fine steps
 * (10k..500k), repeats it in descending order to rule out ordering
 * effects, and tries two 500k timing variants (triple sampling and a
 * later sample point) to probe sampling margin.
 *
 * CAN A is completely untouched. Method is identical to fd_selftest_b:
 * TWAI_MODE_NO_ACK + self reception, 10 frames per rate, no external node.
 */

#include <Arduino.h>
#include "driver/twai.h"
#include "pin_config.h"

struct RatePoint
{
    const char *label;
    twai_timing_config_t timing;
};

// All timings assume APB = 80 MHz. Values mirror the official SDK macros
// (hal/twai_types.h); intermediate rates keep the same 20-tq bit structure
// (tseg_1=15, tseg_2=4, sjw=3 -> 80% sample point) as 125k/250k/500k.
static const RatePoint RATES[] = {
    {"10k",      {.brp = 400, .tseg_1 = 15, .tseg_2 = 4, .sjw = 3, .triple_sampling = false}},
    {"20k",      {.brp = 200, .tseg_1 = 15, .tseg_2 = 4, .sjw = 3, .triple_sampling = false}},
    {"25k",      {.brp = 128, .tseg_1 = 16, .tseg_2 = 8, .sjw = 3, .triple_sampling = false}},
    {"25k-tq20", {.brp = 160, .tseg_1 = 15, .tseg_2 = 4, .sjw = 3, .triple_sampling = false}},
    {"32k",      {.brp = 125, .tseg_1 = 15, .tseg_2 = 4, .sjw = 3, .triple_sampling = false}},
    {"40k",      {.brp = 100, .tseg_1 = 15, .tseg_2 = 4, .sjw = 3, .triple_sampling = false}},
    {"50k",      {.brp = 80,  .tseg_1 = 15, .tseg_2 = 4, .sjw = 3, .triple_sampling = false}},
    {"62.5k",    {.brp = 64,  .tseg_1 = 15, .tseg_2 = 4, .sjw = 3, .triple_sampling = false}},
    {"80k",      {.brp = 50,  .tseg_1 = 15, .tseg_2 = 4, .sjw = 3, .triple_sampling = false}},
    {"100k",     {.brp = 40,  .tseg_1 = 15, .tseg_2 = 4, .sjw = 3, .triple_sampling = false}},
    {"125k",     {.brp = 32,  .tseg_1 = 15, .tseg_2 = 4, .sjw = 3, .triple_sampling = false}},
    {"250k",     {.brp = 16,  .tseg_1 = 15, .tseg_2 = 4, .sjw = 3, .triple_sampling = false}},
    {"500k",     {.brp = 8,   .tseg_1 = 15, .tseg_2 = 4, .sjw = 3, .triple_sampling = false}},
};
static const int RATE_COUNT = (int)(sizeof(RATES) / sizeof(RATES[0]));

// 500k diagnostics: triple sampling, and the latest legal sample point
// (brp=10, tq=16, tseg_1=13 -> 14/16 = 87.5%) to give slow recessive
// edges more recovery time before sampling.
static const RatePoint VARIANTS[] = {
    {"500k-triple", {.brp = 8,  .tseg_1 = 15, .tseg_2 = 4, .sjw = 3, .triple_sampling = true}},
    {"500k-lateSP", {.brp = 10, .tseg_1 = 13, .tseg_2 = 2, .sjw = 2, .triple_sampling = false}},
};
static const int VARIANT_COUNT = (int)(sizeof(VARIANTS) / sizeof(VARIANTS[0]));

static const char *state_name(twai_state_t s)
{
    switch (s)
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
        return "?";
    }
}

static void run_one_rate(const RatePoint &rp)
{
    const twai_timing_config_t &timing = rp.timing;
    const uint32_t actual_bps =
        80000000UL / ((uint32_t)timing.brp * (1U + timing.tseg_1 + timing.tseg_2));

    twai_general_config_t general = TWAI_GENERAL_CONFIG_DEFAULT(
        (gpio_num_t)CAN_TX, (gpio_num_t)CAN_RX, TWAI_MODE_NO_ACK);
    twai_filter_config_t filter = TWAI_FILTER_CONFIG_ACCEPT_ALL();
    esp_err_t err = twai_driver_install(&general, &timing, &filter);
    if (err != ESP_OK)
    {
        Serial.printf("[rate %s] install failed: %d\n", rp.label, (int)err);
        return;
    }
    err = twai_start();
    if (err != ESP_OK)
    {
        Serial.printf("[rate %s] start failed: %d; uninstall=%d\n", rp.label, (int)err,
                      (int)twai_driver_uninstall());
        return;
    }
    Serial.printf("[rate %s] installed brp=%u tseg1=%u tseg2=%u sjw=%u triple=%u actual_bps=%lu\n",
                  rp.label, (unsigned)timing.brp, (unsigned)timing.tseg_1,
                  (unsigned)timing.tseg_2, (unsigned)timing.sjw,
                  timing.triple_sampling ? 1u : 0u, (unsigned long)actual_bps);
    delay(20);

    int tx_queued = 0, tx_rejected = 0, rx_ok = 0, rx_bad = 0, rx_missed = 0;
    for (int i = 0; i < 10; ++i)
    {
        twai_message_t m = {};
        m.identifier = 0x123;
        m.data_length_code = 8;
        m.self = 1;
        for (int j = 0; j < 8; ++j)
            m.data[j] = (uint8_t)(j + i);

        esp_err_t tx_result = twai_transmit(&m, pdMS_TO_TICKS(100));
        if (tx_result == ESP_OK)
            ++tx_queued;
        else
            ++tx_rejected;

        bool got = false;
        uint32_t begin = millis();
        while (millis() - begin < 60)
        {
            twai_message_t r = {};
            if (twai_receive(&r, pdMS_TO_TICKS(10)) == ESP_OK)
            {
                got = true;
                if (r.identifier == 0x123 && r.data_length_code == 8 &&
                    !r.rtr && memcmp(r.data, m.data, 8) == 0)
                    ++rx_ok;
                else
                    ++rx_bad;
                break;
            }
        }
        if (!got)
            ++rx_missed;
        delay(4);
    }

    twai_status_info_t s = {};
    twai_get_status_info(&s);
    Serial.printf("[rate %s] queued=%d rejected=%d rx_ok=%d rx_bad=%d rx_missed=%d | state=%s txerrcnt=%lu rxerrcnt=%lu buserr=%lu arblost=%lu txq=%lu\n",
                  rp.label, tx_queued, tx_rejected, rx_ok, rx_bad, rx_missed,
                  state_name(s.state), (unsigned long)s.tx_error_counter,
                  (unsigned long)s.rx_error_counter,
                  (unsigned long)s.bus_error_count,
                  (unsigned long)s.arb_lost_count,
                  (unsigned long)s.msgs_to_tx);

    esp_err_t stop_result = twai_stop();
    esp_err_t uninstall_result = twai_driver_uninstall();
    Serial.printf("[rate %s] stop=%d uninstall=%d\n", rp.label, (int)stop_result, (int)uninstall_result);
    delay(200);
}

void setup()
{
    Serial.begin(115200);
    delay(1500);
    Serial.println();
    Serial.println("=== CAN B bitrate-threshold sweep (NO_ACK + self reception, CAN A untouched) ===");
    Serial.printf("TX pin=%d RX pin=%d\n", CAN_TX, CAN_RX);
    Serial.flush();
    delay(100);

    pinMode(CAN_RX, INPUT);
    pinMode(CAN_TX, OUTPUT);
    int hi = 0, lo = 0, tx_hi = 0, tx_lo = 0;
    const int N = 200;
    for (int i = 0; i < N; i++)
    {
        digitalWrite(CAN_TX, HIGH);
        delayMicroseconds(200);
        if (digitalRead(CAN_TX) == HIGH)
            tx_hi++;
        if (digitalRead(CAN_RX) == HIGH)
            hi++;
        digitalWrite(CAN_TX, LOW);
        delayMicroseconds(200);
        if (digitalRead(CAN_TX) == LOW)
            tx_lo++;
        if (digitalRead(CAN_RX) == LOW)
            lo++;
    }
    digitalWrite(CAN_TX, HIGH);
    Serial.printf("GPIO_TX_READBACK high=%d/%d low=%d/%d\n", tx_hi, N, tx_lo, N);
    Serial.printf("GPIO_RECESSIVE   rx_high=%d/%d\n", hi, N);
    Serial.printf("GPIO_DOMINANT    rx_low=%d/%d\n", lo, N);

    Serial.println("--- ascending sweep ---");
    for (int i = 0; i < RATE_COUNT; ++i)
        run_one_rate(RATES[i]);

    Serial.println("--- descending sweep (ordering control) ---");
    for (int i = RATE_COUNT - 1; i >= 0; --i)
        run_one_rate(RATES[i]);

    Serial.println("--- 500k timing variants ---");
    for (int i = 0; i < VARIANT_COUNT; ++i)
        run_one_rate(VARIANTS[i]);

    Serial.println("=== threshold sweep complete ===");
}

void loop()
{
    delay(1000);
}
