/*
 * T-2Can-FD CAN B-only diagnostic: run Espressif's TWAI NO_ACK + self
 * reception test at several bitrates, without touching CAN A.
 */

#include <Arduino.h>
#include "driver/twai.h"
#include "pin_config.h"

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

static void run_one_rate(const char *label, twai_timing_config_t timing)
{
    twai_general_config_t general = TWAI_GENERAL_CONFIG_DEFAULT(
        (gpio_num_t)CAN_TX, (gpio_num_t)CAN_RX, TWAI_MODE_NO_ACK);
    twai_filter_config_t filter = TWAI_FILTER_CONFIG_ACCEPT_ALL();
    esp_err_t err = twai_driver_install(&general, &timing, &filter);
    if (err != ESP_OK)
    {
        Serial.printf("[rate %s] install failed: %d\n", label, (int)err);
        return;
    }
    err = twai_start();
    if (err != ESP_OK)
    {
        Serial.printf("[rate %s] start failed: %d; uninstall=%d\n", label, (int)err,
                      (int)twai_driver_uninstall());
        return;
    }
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
    Serial.printf("[rate %s] queued=%d rejected=%d rx_ok=%d rx_bad=%d rx_missed=%d | state=%s txerrcnt=%lu rxerrcnt=%lu buserr=%lu arblost=%lu\n",
                  label, tx_queued, tx_rejected, rx_ok, rx_bad, rx_missed,
                  state_name(s.state), (unsigned long)s.tx_error_counter,
                  (unsigned long)s.rx_error_counter,
                  (unsigned long)s.bus_error_count,
                  (unsigned long)s.arb_lost_count);

    esp_err_t stop_result = twai_stop();
    esp_err_t uninstall_result = twai_driver_uninstall();
    Serial.printf("[rate %s] stop=%d uninstall=%d\n", label, (int)stop_result, (int)uninstall_result);
    delay(200);
}

void setup()
{
    Serial.begin(115200);
    delay(1500);
    Serial.println();
    Serial.println("=== CAN B-only TWAI self-test, CAN A completely untouched ===");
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

    Serial.println("--- TWAI NO_ACK + self reception sweep ---");
    run_one_rate("25k", TWAI_TIMING_CONFIG_25KBITS());
    run_one_rate("125k", TWAI_TIMING_CONFIG_125KBITS());
    run_one_rate("250k", TWAI_TIMING_CONFIG_250KBITS());
    run_one_rate("500k", TWAI_TIMING_CONFIG_500KBITS());
    Serial.println("=== rate sweep complete ===");
}

void loop()
{
    delay(1000);
}
