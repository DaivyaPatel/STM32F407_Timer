#include "tim3_capture.h"
#include "tim3_model.h"
#include "tim3_model_port.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition) do {                                                  \
    if (!(condition)) {                                                        \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition);          \
        exit(EXIT_FAILURE);                                                    \
    }                                                                          \
} while (0)

static void start(void)
{
    tim3_model_reset();
    CHECK(tim3_capture_init(84000000U));
}

static void edge(uint64_t tick, tim3_model_edge_t polarity)
{
    CHECK(tim3_model_edge(tick, TIM3_MODEL_TI1, polarity));
}

static void service(void)
{
    CHECK(tim3_model_irq_pending());
    tim3_capture_irq();
    CHECK(!tim3_model_irq_pending());
}

static void rise(uint64_t tick)
{
    edge(tick, TIM3_MODEL_RISING);
    service();
}

static void fall(uint64_t tick)
{
    edge(tick, TIM3_MODEL_FALLING);
    service();
}

static void expect_empty(void)
{
    tim3_measurement_t sample = {.period_ticks = 123U};
    CHECK(!tim3_capture_read(&sample));
    CHECK(sample.period_ticks == 123U);
}

static void expect_sample(uint16_t period, uint16_t high, double hz, double duty)
{
    tim3_measurement_t sample = {0};
    CHECK(tim3_capture_read(&sample));
    CHECK(sample.period_ticks == period);
    CHECK(sample.high_ticks == high);
    CHECK(fabs(sample.frequency_hz - hz) < 0.000001);
    CHECK(fabs(sample.duty_percent - duty) < 0.000001);
    printf("period=%u ticks, high=%u ticks, frequency=%.6g Hz, duty=%.6g%%\n",
           (unsigned)sample.period_ticks, (unsigned)sample.high_ticks,
           sample.frequency_hz, sample.duty_percent);
}

static void test_clean(void)
{
    start();
    CHECK(TIM3->PSC == 83U); /* 84 MHz / (83 + 1) = 1 MHz. */
    expect_empty();
    rise(100U);
    expect_empty();
    fall(400U);
    expect_empty();
    edge(1100U, TIM3_MODEL_RISING);
    CHECK(tim3_model_irq_pending() && TIM3->CCR1 == 1100U);
    expect_empty();
    service();
    expect_sample(1000U, 300U, 1000.0, 30.0);
}

static void test_wrap(void)
{
    start();
    rise(65400U);
    CHECK(TIM3->CCR1 == 65400U);
    CHECK(tim3_model_advance_to(65535U));
    CHECK(TIM3->CNT == 65535U);
    CHECK(tim3_model_advance_to(65536U));
    CHECK(TIM3->CNT == 0U);
    CHECK((TIM3->SR & TIM_SR_UIF) != 0U);
    CHECK((TIM3->DIER & TIM_DIER_UIE) == 0U);
    CHECK(!tim3_model_irq_pending());
    edge(65700U, TIM3_MODEL_FALLING);
    CHECK(TIM3->CCR2 == 164U && TIM3->SR == (TIM_SR_UIF | TIM_SR_CC2IF));
    service();
    CHECK(TIM3->SR == TIM_SR_UIF);
    expect_empty();
    edge(66400U, TIM3_MODEL_RISING);
    CHECK(TIM3->CCR1 == 864U && TIM3->SR == (TIM_SR_UIF | TIM_SR_CC1IF));
    service();
    CHECK(TIM3->SR == TIM_SR_UIF);
    expect_sample(1000U, 300U, 1000.0, 30.0);
}

static void test_mid_pulse(void)
{
    start();
    edge(200U, TIM3_MODEL_FALLING);
    CHECK(TIM3->SR == TIM_SR_CC2IF && TIM3->CCR2 == 200U);
    service();
    CHECK(tim3_model_capture_reads().ccr2 == 1U);
    expect_empty();
    rise(900U);
    CHECK(TIM3->CCR1 == 900U);
    expect_empty();
    fall(1200U);
    CHECK(TIM3->CCR2 == 1200U);
    expect_empty();
    edge(1900U, TIM3_MODEL_RISING);
    CHECK(TIM3->CCR1 == 1900U);
    expect_empty();
    service();
    expect_sample(1000U, 300U, 1000.0, 30.0);
}

static void test_duty_change(void)
{
    start();
    rise(100U);
    fall(400U);
    rise(1100U);
    expect_sample(1000U, 300U, 1000.0, 30.0);
    fall(1850U);
    expect_sample(1000U, 300U, 1000.0, 30.0);
    rise(2100U);
    expect_sample(1000U, 750U, 1000.0, 75.0);

    /* Replay the same edges, deferring service across the cycle boundary. */
    start();
    rise(100U);
    fall(400U);
    edge(1100U, TIM3_MODEL_RISING);
    edge(1850U, TIM3_MODEL_FALLING);
    CHECK(TIM3->SR == (TIM_SR_CC1IF | TIM_SR_CC2IF));
    expect_empty();
    service();
    expect_sample(1000U, 300U, 1000.0, 30.0);
    edge(2100U, TIM3_MODEL_RISING);
    expect_sample(1000U, 300U, 1000.0, 30.0);
    service();
    expect_sample(1000U, 750U, 1000.0, 75.0);
}

static void test_pending(void)
{
    start();
    edge(65400U, TIM3_MODEL_RISING);
    edge(65700U, TIM3_MODEL_FALLING);
    service();
    CHECK(tim3_model_capture_reads().ccr1 == 1U);
    CHECK(tim3_model_capture_reads().ccr2 == 1U);
    expect_empty();

    edge(66400U, TIM3_MODEL_RISING);
    edge(67150U, TIM3_MODEL_FALLING);
    service();
    expect_sample(1000U, 300U, 1000.0, 30.0);

    rise(67400U);
    expect_sample(1000U, 750U, 1000.0, 75.0);

    start();
    rise(100U);
    CHECK(tim3_model_capture_reads().ccr1 == 1U);
    CHECK(tim3_model_capture_reads().ccr2 == 0U);
    edge(400U, TIM3_MODEL_FALLING);
    edge(1100U, TIM3_MODEL_RISING);
    service();
    expect_sample(1000U, 300U, 1000.0, 30.0);
    fall(1400U);
    CHECK(tim3_model_capture_reads().ccr1 == 2U);
    CHECK(tim3_model_capture_reads().ccr2 == 2U);

    /* Fall before wrap, closing rise after wrap, IRQ later than both. */
    start();
    rise(65000U);
    edge(65300U, TIM3_MODEL_FALLING);
    edge(66000U, TIM3_MODEL_RISING);
    CHECK(tim3_model_advance_to(66010U));
    service();
    expect_sample(1000U, 300U, 1000.0, 30.0);

    /* A tied batch cannot close the partial cycle or seed a new one. */
    fall(66200U);
    edge(67000U, TIM3_MODEL_RISING);
    edge(67000U, TIM3_MODEL_FALLING);
    service();
    expect_sample(1000U, 300U, 1000.0, 30.0);
    fall(67200U);
    rise(68000U);
    expect_sample(1000U, 300U, 1000.0, 30.0);
    fall(68750U);
    rise(69000U);
    expect_sample(1000U, 750U, 1000.0, 75.0);
}

static void inject_late_fall(void)
{
    edge(400U, TIM3_MODEL_FALLING);
}

static void inject_late_rise(void)
{
    edge(1100U, TIM3_MODEL_RISING);
}

static void test_late_capture(void)
{
    start();
    edge(100U, TIM3_MODEL_RISING);
    tim3_model_after_next_status_read(inject_late_fall);
    tim3_capture_irq();
    CHECK(TIM3->SR == TIM_SR_CC2IF && TIM3->CCR2 == 400U);
    CHECK(tim3_model_capture_reads().ccr2 == 0U);
    expect_empty();

    CHECK(tim3_model_irq_pending());
    tim3_model_after_next_status_read(inject_late_rise);
    tim3_capture_irq();
    CHECK(TIM3->SR == TIM_SR_CC1IF && TIM3->CCR1 == 1100U);
    CHECK(tim3_model_capture_reads().ccr1 == 1U);
    expect_empty();

    service();
    expect_sample(1000U, 300U, 1000.0, 30.0);
}

static void overwrite_closing_rise(void)
{
    edge(2350U, TIM3_MODEL_RISING);
}

static void late_recovery_rise(void)
{
    edge(68500U, TIM3_MODEL_RISING);
}

static void expect_overcapture(bool expected)
{
    tim3_measurement_t sample;
    CHECK(tim3_capture_read(&sample));
    CHECK(sample.overcapture_since_sample == expected);
}

static void test_overcapture(void)
{
    start();
    rise(100U);
    fall(400U);
    rise(1100U);
    expect_overcapture(false);
    fall(1850U);
    edge(2100U, TIM3_MODEL_RISING);
    tim3_model_after_next_status_read(overwrite_closing_rise);
    service();
    CHECK(TIM3->CCR1 == 2350U && TIM3->SR == 0U);
    expect_sample(1000U, 300U, 1000.0, 30.0);
    expect_overcapture(true);
    fall(2500U);
    rise(66000U);
    expect_overcapture(true);
    fall(66750U);
    rise(67000U);
    expect_sample(1000U, 750U, 1000.0, 75.0);
    expect_overcapture(false);

    edge(67300U, TIM3_MODEL_FALLING);
    edge(68300U, TIM3_MODEL_FALLING);
    CHECK(TIM3->CCR2 == 2764U);
    CHECK(TIM3->SR == (TIM_SR_CC2IF | TIM_SR_CC2OF | TIM_SR_UIF));
    tim3_model_after_next_status_read(late_recovery_rise);
    tim3_capture_irq();
    CHECK(TIM3->SR == (TIM_SR_CC1IF | TIM_SR_UIF));
    service(); /* Drain the rise which was already pending during recovery. */
    CHECK(TIM3->SR == TIM_SR_UIF);
    fall(68700U);
    rise(69500U);
    expect_sample(1000U, 750U, 1000.0, 75.0);
    expect_overcapture(true);
    fall(69750U);
    rise(70500U);
    expect_sample(1000U, 250U, 1000.0, 25.0);
    expect_overcapture(false);
}

static void overwrite_unread_fall(void)
{
    CHECK(TIM3->SR == TIM_SR_CC2IF);
    edge(2500U, TIM3_MODEL_FALLING);
    CHECK(TIM3->CCR2 == 2500U && TIM3->SR == (TIM_SR_CC2IF | TIM_SR_CC2OF));
}

static void overwrite_rise_before_ack(void)
{
    CHECK(TIM3->SR == TIM_SR_CC2OF);
    edge(3000U, TIM3_MODEL_RISING);
    edge(3100U, TIM3_MODEL_RISING);
    CHECK(TIM3->CCR1 == 3100U);
    CHECK(TIM3->SR == (TIM_SR_CC1IF | TIM_SR_CC1OF | TIM_SR_CC2OF));
}

static void test_overcapture_windows(void)
{
    start();
    rise(100U);
    fall(400U);
    rise(1100U);
    fall(1850U);
    edge(2100U, TIM3_MODEL_RISING);
    edge(2400U, TIM3_MODEL_FALLING);
    tim3_model_after_next_ccr1_read(overwrite_unread_fall);
    tim3_model_before_next_status_write(overwrite_rise_before_ack);
    tim3_capture_irq();
    CHECK(TIM3->SR == (TIM_SR_CC1IF | TIM_SR_CC1OF));
    CHECK(tim3_capture_rejected_batches() == 1U);
    expect_sample(1000U, 300U, 1000.0, 30.0);
    expect_overcapture(true);
    service();
    CHECK(TIM3->SR == 0U && tim3_capture_rejected_batches() == 2U);
    rise(4000U);
    fall(4250U);
    rise(5000U);
    expect_sample(1000U, 250U, 1000.0, 25.0);
    CHECK(tim3_capture_rejected_batches() == 2U);
}

static void test_dual_overcapture(void)
{
    start();
    edge(65400U, TIM3_MODEL_RISING);
    edge(65500U, TIM3_MODEL_FALLING);
    edge(65700U, TIM3_MODEL_RISING);
    edge(65800U, TIM3_MODEL_FALLING);
    CHECK(TIM3->CCR1 == 164U && TIM3->CCR2 == 264U);
    CHECK(TIM3->SR == (TIM_SR_UIF | TIM_SR_CC1IF | TIM_SR_CC2IF |
                       TIM_SR_CC1OF | TIM_SR_CC2OF));
    const uint32_t previous = tim3_port_mask_interrupts();
    tim3_model_after_next_unmask(service);
    CHECK(tim3_capture_rejected_batches() == 0U);
    CHECK(tim3_model_irq_pending());
    tim3_port_restore_interrupts(previous);
    CHECK(tim3_capture_rejected_batches() == 1U && TIM3->SR == TIM_SR_UIF);
    expect_empty();

    edge(66000U, TIM3_MODEL_RISING);
    edge(66100U, TIM3_MODEL_RISING);
    tim3_model_after_next_unmask(service);
    CHECK(tim3_capture_rejected_batches() == 1U); /* ISR ran after the copy. */
    CHECK(tim3_capture_rejected_batches() == 2U);
    CHECK(!tim3_capture_init(0U) && tim3_capture_rejected_batches() == 2U);
    CHECK(tim3_capture_init(84000000U) && tim3_capture_rejected_batches() == 0U);
}

static void test_empty_irq(void)
{
    start();
    tim3_capture_irq();
    expect_empty();
    CHECK(tim3_model_capture_reads().ccr1 == 0U);
    CHECK(tim3_model_capture_reads().ccr2 == 0U);

    rise(65400U);
    fall(65700U);
    CHECK(TIM3->SR == TIM_SR_UIF);
    CHECK(!tim3_model_irq_pending());
    tim3_capture_irq();
    expect_empty();
    CHECK(TIM3->SR == TIM_SR_UIF);
    CHECK(tim3_model_capture_reads().ccr1 == 1U);
    CHECK(tim3_model_capture_reads().ccr2 == 1U);

    rise(66400U);
    expect_sample(1000U, 300U, 1000.0, 30.0);
    tim3_capture_irq();
    CHECK(tim3_model_capture_reads().ccr1 == 2U);
    CHECK(tim3_model_capture_reads().ccr2 == 1U);
    expect_sample(1000U, 300U, 1000.0, 30.0);
}

static void test_routing(void)
{
    start();
    CHECK((TIM3->CCMR1 & TIM_CCMR1_CC1S) == TIM_CCMR1_CC1S_0);
    CHECK((TIM3->CCMR1 & TIM_CCMR1_CC2S) == TIM_CCMR1_CC2S_1);
    CHECK((TIM3->CCMR1 & (TIM_CCMR1_IC1PSC | TIM_CCMR1_IC2PSC)) == 0U);
    CHECK((TIM3->CCMR1 & (TIM_CCMR1_IC1F | TIM_CCMR1_IC2F)) == 0U);
    CHECK((TIM3->CCER & (TIM_CCER_CC1NP | TIM_CCER_CC1P)) == 0U);
    CHECK((TIM3->CCER & (TIM_CCER_CC2NP | TIM_CCER_CC2P)) == TIM_CCER_CC2P);
    CHECK(TIM3->DIER == (TIM_DIER_CC1IE | TIM_DIER_CC2IE));

    const uint32_t capture_enables = TIM_CCER_CC1E | TIM_CCER_CC2E;
    CHECK((TIM3->CCER & capture_enables) == capture_enables);
    CHECK((TIM3->CR1 & TIM_CR1_CEN) != 0U);
    expect_empty();
    TIM3->CCER &= ~capture_enables;
    edge(1U, TIM3_MODEL_RISING);
    edge(2U, TIM3_MODEL_FALLING);
    CHECK(!tim3_model_irq_pending() && TIM3->CCR1 == 0U && TIM3->CCR2 == 0U);
    TIM3->CCER |= capture_enables;

    CHECK(tim3_model_edge(10U, TIM3_MODEL_TI2, TIM3_MODEL_RISING));
    CHECK(tim3_model_edge(20U, TIM3_MODEL_TI2, TIM3_MODEL_FALLING));
    CHECK(!tim3_model_irq_pending());
    CHECK(TIM3->CCR1 == 0U && TIM3->CCR2 == 0U);

    TIM3->DIER &= ~TIM_DIER_CC1IE;
    edge(30U, TIM3_MODEL_RISING);
    CHECK((TIM3->SR & (TIM_SR_CC1IF | TIM_SR_CC2IF)) == TIM_SR_CC1IF);
    CHECK(TIM3->CCR1 == 30U && TIM3->CCR2 == 0U);
    CHECK(!tim3_model_irq_pending());
    TIM3->DIER |= TIM_DIER_CC1IE;
    service();
    TIM3->DIER &= ~TIM_DIER_CC2IE;
    edge(50U, TIM3_MODEL_FALLING);
    CHECK((TIM3->SR & (TIM_SR_CC1IF | TIM_SR_CC2IF)) == TIM_SR_CC2IF);
    CHECK(TIM3->CCR1 == 30U && TIM3->CCR2 == 50U);
    CHECK(!tim3_model_irq_pending());
    TIM3->DIER |= TIM_DIER_CC2IE;
    service();
    CHECK(!tim3_model_advance_to(49U));
    expect_empty();

    tim3_port_write_ccmr1(0U);
    CHECK(TIM3->CCMR1 == 0x0201U);
    TIM3->CCER &= ~TIM_CCER_CC1E;
    tim3_port_write_ccmr1(0U);
    CHECK(TIM3->CCMR1 == 0x0200U);
    TIM3->CCER &= ~TIM_CCER_CC2E;
    tim3_port_write_ccmr1(0U);
    CHECK(TIM3->CCMR1 == 0U);

    /* As a routing control, select CH2's direct TI2 path. */
    tim3_port_write_ccmr1(TIM_CCMR1_CC2S_0);
    TIM3->CCER |= TIM_CCER_CC2E;
    edge(60U, TIM3_MODEL_FALLING);
    CHECK(!tim3_model_irq_pending() && TIM3->CCR2 == 50U);
    CHECK(tim3_model_edge(70U, TIM3_MODEL_TI2, TIM3_MODEL_FALLING));
    CHECK(tim3_model_irq_pending() && TIM3->CCR2 == 70U);
}

static void test_model_time(void)
{
    start();
    TIM3->CR1 &= ~TIM_CR1_CEN;
    CHECK(tim3_model_advance_to(20U));
    CHECK(TIM3->CNT == 0U && TIM3->SR == 0U);

    TIM3->ARR = 9U;
    TIM3->CR1 |= TIM_CR1_CEN;
    edge(29U, TIM3_MODEL_RISING);
    CHECK(TIM3->CNT == 9U && TIM3->SR == TIM_SR_CC1IF);
    CHECK(!tim3_model_edge(28U, TIM3_MODEL_TI1, TIM3_MODEL_FALLING));
    CHECK(TIM3->CNT == 9U && TIM3->CCR1 == 9U && TIM3->CCR2 == 0U);
    CHECK(TIM3->SR == TIM_SR_CC1IF && tim3_model_irq_pending());
    edge(29U, TIM3_MODEL_FALLING);
    CHECK(TIM3->CCR2 == 9U && TIM3->SR == (TIM_SR_CC1IF | TIM_SR_CC2IF));
    service();
    expect_empty();

    CHECK(tim3_model_advance_to(30U));
    CHECK(TIM3->CNT == 0U && TIM3->SR == TIM_SR_UIF);
    /* A single jump of 2^32 + 1 ticks, modulo the ten-tick counter. */
    edge(UINT64_C(4294967327), TIM3_MODEL_RISING);
    CHECK(TIM3->CNT == 7U && TIM3->CCR1 == 7U);
    CHECK(TIM3->SR == (TIM_SR_UIF | TIM_SR_CC1IF));
}

static void test_model_latches(void)
{
    /* Start with the NVIC gate closed and both capture IRQ sources enabled.
     * Route TI2 indirectly to CH1 (rising) and directly to CH2 (falling). */
    tim3_model_reset();
    TIM3->CR1 = TIM_CR1_CEN;
    tim3_port_write_ccmr1(TIM_CCMR1_CC1S_1 | TIM_CCMR1_CC2S_0);
    TIM3->CCER = TIM_CCER_CC1E | TIM_CCER_CC2E | TIM_CCER_CC2P;
    TIM3->DIER = TIM_DIER_CC1IE | TIM_DIER_CC2IE;
    edge(4U, TIM3_MODEL_RISING);
    edge(5U, TIM3_MODEL_FALLING);
    CHECK(TIM3->CCR1 == 0U && TIM3->CCR2 == 0U && TIM3->SR == 0U);
    CHECK(tim3_model_edge(10U, TIM3_MODEL_TI2, TIM3_MODEL_RISING));
    CHECK(TIM3->CCR1 == 10U && TIM3->CCR2 == 0U && TIM3->SR == TIM_SR_CC1IF);
    CHECK(tim3_model_edge(20U, TIM3_MODEL_TI2, TIM3_MODEL_FALLING));
    CHECK(tim3_model_edge(30U, TIM3_MODEL_TI2, TIM3_MODEL_RISING));
    CHECK(TIM3->CCR1 == 30U && TIM3->CCR2 == 20U);
    CHECK(TIM3->SR == (TIM_SR_CC1OF | TIM_SR_CC1IF | TIM_SR_CC2IF));
    CHECK(!tim3_model_irq_pending());
    CHECK(tim3_port_read_ccr1() == 30U);
    CHECK(TIM3->SR == (TIM_SR_CC1OF | TIM_SR_CC2IF));
    CHECK(tim3_port_read_ccr2() == 20U);
    CHECK(TIM3->SR == TIM_SR_CC1OF);
}

static void test_cycle_transitions(void)
{
    start();
    rise(100U);
    rise(200U); /* Replace an opening rise that never received a fall. */
    fall(450U);
    expect_empty();
    rise(1200U);
    expect_sample(1000U, 250U, 1000.0, 25.0);

    fall(1500U);
    fall(1600U); /* An extra fall invalidates this partial cycle. */
    rise(2200U);
    expect_sample(1000U, 250U, 1000.0, 25.0);
    fall(2950U);
    rise(3200U);
    expect_sample(1000U, 750U, 1000.0, 75.0);
}

static void test_missed_fall(void)
{
    start();
    rise(63400U);
    fall(63700U);
    rise(64400U);
    expect_sample(1000U, 300U, 1000.0, 30.0);

    /* Omit the fall at 64700. Batch the replacement rise and its fall across zero. */
    edge(65400U, TIM3_MODEL_RISING);
    edge(66150U, TIM3_MODEL_FALLING);
    CHECK(TIM3->CCR1 == 65400U && TIM3->CCR2 == 614U);
    CHECK(TIM3->SR == (TIM_SR_UIF | TIM_SR_CC1IF | TIM_SR_CC2IF));
    service();
    expect_sample(1000U, 300U, 1000.0, 30.0);
    edge(66400U, TIM3_MODEL_RISING);
    expect_sample(1000U, 300U, 1000.0, 30.0);
    service();
    expect_sample(1000U, 750U, 1000.0, 75.0);
    CHECK(tim3_capture_rejected_batches() == 0U);
}

static void test_missed_rise(void)
{
    start();
    fall(61300U); /* Already high at startup. */
    expect_empty();
    rise(62000U);
    fall(62300U);
    rise(63000U);
    expect_sample(1000U, 300U, 1000.0, 30.0);

    fall(63300U);
    fall(64300U); /* Omit the rise at 64000: discard the partial cycle. */
    expect_sample(1000U, 300U, 1000.0, 30.0);
    fall(65300U); /* Another orphan while waiting for an opening rise. */
    expect_sample(1000U, 300U, 1000.0, 30.0);
    rise(66000U);
    expect_sample(1000U, 300U, 1000.0, 30.0);
    edge(66250U, TIM3_MODEL_FALLING);
    edge(67000U, TIM3_MODEL_RISING);
    CHECK(TIM3->SR == (TIM_SR_UIF | TIM_SR_CC1IF | TIM_SR_CC2IF));
    expect_sample(1000U, 300U, 1000.0, 30.0);
    service();
    expect_sample(1000U, 250U, 1000.0, 25.0);
    CHECK(tim3_capture_rejected_batches() == 0U);
}

static void test_unobserved_edge_pair(void)
{
    start();
    rise(100U);
    fall(400U);
    /* The intervening rise at 1100 and fall at 1400 never reach TI1. */
    rise(2100U);
    expect_sample(2000U, 300U, 500.0, 15.0);
    expect_overcapture(false);
    CHECK(tim3_capture_rejected_batches() == 0U);
}

static void test_invalid_cycles(void)
{
    /* Offsets relative to the last valid closing rise. Service each edge
     * separately so same-tick captures exercise the cycle validity check. */
    const struct { uint32_t fall_offset, close_offset; } cases[] = {
        {300U, 65536U}, /* period reduces to zero */
        {0U, 1000U},    /* high reduces to zero */
        {1000U, 1000U}, /* high equals period */
        {600U, 66036U}  /* high exceeds the reduced period of 500 */
    };
    for (size_t i = 0U; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        start();
        rise(100U);
        fall(400U);
        rise(1100U);
        expect_sample(1000U, 300U, 1000.0, 30.0);
        const uint32_t closing = 1100U + cases[i].close_offset;
        fall(1100U + cases[i].fall_offset);
        rise(closing);
        expect_sample(1000U, 300U, 1000.0, 30.0);
        fall(closing + 750U);
        rise(closing + 1000U);
        expect_sample(1000U, 750U, 1000.0, 75.0);
    }
}

static void test_period_alias(void)
{
    const uint32_t closing_ticks[] = {1100U, 66636U};
    for (size_t i = 0U; i < sizeof(closing_ticks) / sizeof(closing_ticks[0]); ++i) {
        start();
        rise(100U);
        CHECK(TIM3->CCR1 == 100U);
        fall(400U);
        CHECK(TIM3->CCR2 == 400U);
        rise(closing_ticks[i]);
        CHECK(TIM3->CCR1 == 1100U);
        expect_sample(1000U, 300U, 1000.0, 30.0);
    }
}

static void test_limits(void)
{
    start();
    rise(0U);
    fall(1U);
    rise(2U);
    expect_sample(2U, 1U, 500000.0, 50.0);

    start();
    rise(100U);
    fall(101U);
    rise(65635U);
    expect_sample(65535U, 1U, 1000000.0 / 65535.0, 100.0 / 65535.0);

    start();
    rise(100U);
    fall(101U);
    rise(65636U);
    CHECK(TIM3->CCR1 == 100U); /* One full wrap returns to the opening count. */
    expect_empty();

    start();
    rise(100U);
    fall(100U); /* Separate IRQs resolve edge order, but high time is zero. */
    rise(1100U);
    expect_empty();

    start();
    edge(100U, TIM3_MODEL_RISING);
    edge(100U, TIM3_MODEL_FALLING);
    service();
    rise(1100U);
    expect_empty();
}

static void test_snapshot(void)
{
    start();
    rise(100U);
    fall(400U);
    rise(1100U);
    fall(2600U);
    edge(3100U, TIM3_MODEL_RISING);

    /* A caller already holding the mask must keep it across a nested read. */
    const uint32_t previous = tim3_port_mask_interrupts();
    CHECK(previous == 0U);
    tim3_model_after_next_unmask(service);
    expect_sample(1000U, 300U, 1000.0, 30.0);
    CHECK(tim3_model_irq_pending());
    tim3_port_restore_interrupts(previous);
    CHECK(!tim3_model_irq_pending());
    expect_sample(2000U, 1500U, 500.0, 75.0);

    /* Publish a different period and high time as the reader restores PRIMASK,
     * before it converts its local snapshot into frequency and duty. */
    fall(3300U);
    edge(3600U, TIM3_MODEL_RISING);
    tim3_model_after_next_unmask(service);
    expect_sample(2000U, 1500U, 500.0, 75.0);
    CHECK(!tim3_model_irq_pending());
    expect_sample(500U, 200U, 2000.0, 40.0);
    CHECK(!tim3_capture_read(NULL));
    expect_sample(500U, 200U, 2000.0, 40.0);
}

static uint64_t app_time_us;

static uint64_t read_app_time_us(void)
{
    return app_time_us;
}

static void test_freshness(void)
{
    start();
    CHECK(tim3_capture_init_timed(84000000U, read_app_time_us, 1500U));
    app_time_us = 100U;
    rise(100U);
    app_time_us = 400U;
    fall(400U);
    expect_empty();
    app_time_us = 1100U;
    rise(1100U);
    tim3_measurement_t sample;
    CHECK(tim3_capture_read(&sample) && !sample.stale);
    CHECK(!tim3_capture_init_timed(84000000U, NULL, 1500U));
    CHECK(!tim3_capture_init_timed(84000000U, read_app_time_us, 0U));
    app_time_us = 1750U;
    fall(1750U);
    edge(2100U, TIM3_MODEL_RISING);
    app_time_us = 2599U;
    CHECK(tim3_model_advance_to(app_time_us));
    CHECK(tim3_capture_read(&sample) && !sample.stale);
    app_time_us = 2600U;
    CHECK(tim3_model_advance_to(app_time_us));
    tim3_model_after_next_unmask(service);
    CHECK(tim3_capture_read(&sample) && sample.stale && sample.high_ticks == 300U);
    CHECK(tim3_capture_read(&sample) && !sample.stale && sample.high_ticks == 650U);

    app_time_us = 24000U;
    fall(app_time_us);
    app_time_us = 135000U;
    rise(app_time_us);
    CHECK(tim3_capture_read(&sample) && sample.stale && sample.high_ticks == 650U);
    app_time_us += 250U;
    fall(app_time_us);
    app_time_us += 750U;
    rise(app_time_us);
    CHECK(tim3_capture_read(&sample) && !sample.stale && sample.high_ticks == 250U);
}

static void test_clock(void)
{
    start();
    CHECK(TIM3->PSC == 83U);
    CHECK(TIM3->ARR == UINT16_MAX && TIM3->CNT == 0U);
    CHECK(tim3_model_prescaler_loaded_while_disabled());
    CHECK(TIM3->CR1 == (TIM_CR1_URS | TIM_CR1_CEN) && TIM3->SR == 0U);
    CHECK(!tim3_capture_init(83500000U));
    CHECK(TIM3->PSC == 83U);
    CHECK(!tim3_capture_read(NULL));

    edge(10U, TIM3_MODEL_RISING);
    CHECK(!tim3_capture_init(0U));
    CHECK(tim3_model_irq_pending() && TIM3->CCR1 == 10U && TIM3->CNT == 10U);
    CHECK(!tim3_capture_init(999999U));
    CHECK(tim3_model_irq_pending() && TIM3->CCR1 == 10U && TIM3->CNT == 10U);
    CHECK(!tim3_capture_init(1000001U));
    CHECK(tim3_model_irq_pending() && TIM3->CCR1 == 10U && TIM3->CNT == 10U);
    service();
    fall(310U);
    rise(1010U);
    expect_sample(1000U, 300U, 1000.0, 30.0);

    fall(1610U);
    const tim3_model_registers_t before_rejected_init = *TIM3;
    CHECK(!tim3_capture_init(83500000U));
    CHECK(TIM3->PSC == before_rejected_init.PSC && TIM3->ARR == before_rejected_init.ARR);
    CHECK(TIM3->CNT == before_rejected_init.CNT && TIM3->CR1 == before_rejected_init.CR1);
    CHECK(TIM3->CCMR1 == before_rejected_init.CCMR1 && TIM3->CCER == before_rejected_init.CCER);
    CHECK(TIM3->DIER == before_rejected_init.DIER && TIM3->SR == before_rejected_init.SR);
    expect_sample(1000U, 300U, 1000.0, 30.0);
    rise(2010U);
    expect_sample(1000U, 600U, 1000.0, 60.0);
    tim3_measurement_t last_sample;
    CHECK(tim3_capture_read(&last_sample));
    const tim3_measurement_t before_reinit = last_sample;

    fall(2210U);
    edge(2300U, TIM3_MODEL_RISING);
    CHECK(tim3_model_irq_pending() && TIM3->CCR1 == 2300U);
    CHECK(tim3_capture_init(16000000U));
    CHECK(TIM3->PSC == 15U);
    CHECK(TIM3->ARR == UINT16_MAX && TIM3->CNT == 0U);
    CHECK(tim3_model_prescaler_loaded_while_disabled());
    CHECK(!tim3_model_irq_pending() && TIM3->CCR1 == 0U && TIM3->SR == 0U);
    CHECK(!tim3_capture_read(&last_sample));
    CHECK(last_sample.period_ticks == before_reinit.period_ticks);
    CHECK(last_sample.high_ticks == before_reinit.high_ticks);
    CHECK(last_sample.frequency_hz == before_reinit.frequency_hz);
    CHECK(last_sample.duty_percent == before_reinit.duty_percent);
    rise(3010U);
    expect_empty();
    fall(3260U);
    expect_empty();
    rise(4010U);
    expect_sample(1000U, 250U, 1000.0, 25.0);

    CHECK(tim3_capture_init(1000000U));
    CHECK(TIM3->PSC == 0U);

    /* Synthetic clock at the uint32_t API boundary. */
    CHECK(tim3_capture_init(UINT32_C(4294000000)));
    CHECK(TIM3->PSC == 4293U);
}

int main(int argc, char **argv)
{
    const struct {
        const char *name;
        void (*run)(void);
    } tests[] = {
        {"clean", test_clean}, {"wrap", test_wrap}, {"mid_pulse", test_mid_pulse},
        {"duty_change", test_duty_change}, {"pending", test_pending},
        {"routing", test_routing}, {"limits", test_limits}, {"clock", test_clock},
        {"empty_irq", test_empty_irq}, {"late_capture", test_late_capture},
        {"cycle_transitions", test_cycle_transitions}, {"invalid_cycles", test_invalid_cycles},
        {"period_alias", test_period_alias}, {"snapshot", test_snapshot},
        {"model_time", test_model_time}, {"model_latches", test_model_latches},
        {"unobserved_edge_pair", test_unobserved_edge_pair},
        {"freshness", test_freshness},
        {"missed_fall", test_missed_fall}, {"missed_rise", test_missed_rise},
        {"overcapture", test_overcapture}, {"overcapture_windows", test_overcapture_windows},
        {"dual_overcapture", test_dual_overcapture}
    };

    CHECK(argc == 2);
    for (size_t i = 0U; i < sizeof(tests) / sizeof(tests[0]); ++i) {
        if (strcmp(argv[1], tests[i].name) == 0) {
            tests[i].run();
            return EXIT_SUCCESS;
        }
    }
    fprintf(stderr, "Unknown test %s\n", argv[1]);
    return EXIT_FAILURE;
}
