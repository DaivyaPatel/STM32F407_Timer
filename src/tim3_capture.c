#include "tim3_capture.h"
#include "tim3_port.h"

#include <stddef.h>

#define COUNTER_HZ UINT32_C(1000000)
/* RM0090 section 18.4.5, TIM2-TIM5 SR. Reserved bits have reset value zero. */
#define TIM3_SR_WRITABLE (TIM_SR_UIF | TIM_SR_CC1IF | TIM_SR_CC2IF | TIM_SR_CC3IF | \
                          TIM_SR_CC4IF | TIM_SR_TIF | TIM_SR_CC1OF | TIM_SR_CC2OF | \
                          TIM_SR_CC3OF | TIM_SR_CC4OF)

typedef enum {
    WAIT_RISE,
    WAIT_FALL,
    WAIT_CLOSING_RISE
} capture_state_t;

typedef struct {
    uint16_t period;
    uint16_t high;
    bool valid;
    bool overcapture_since_sample;
} sample_ticks_t;

static capture_state_t state;
static uint32_t discard_pending;
static volatile uint32_t rejected_batches;
static uint16_t opening_rise;
static uint16_t falling_edge;
static volatile sample_ticks_t latest;
static uint64_t (*clock_us)(void);
static uint32_t timeout_us;
static uint64_t opening_us;
static volatile uint64_t publication_us;

static uint16_t elapsed(uint16_t later, uint16_t earlier)
{
    return (uint16_t)((uint32_t)later - (uint32_t)earlier);
}

static bool initialize(uint32_t timer_clock_hz, uint64_t (*clock)(void), uint32_t timeout)
{
    if (timer_clock_hz < COUNTER_HZ || timer_clock_hz % COUNTER_HZ != 0U) {
        return false;
    }

    /* PSC holds divider - 1 in a 16-bit field. */
    const uint32_t divider = timer_clock_hz / COUNTER_HZ;
    if (divider > (uint32_t)UINT16_MAX + 1U) {
        return false;
    }
    const uint16_t prescaler = (uint16_t)(divider - 1U);

    tim3_port_reset();
    clock_us = clock;
    timeout_us = timeout;
    state = WAIT_RISE;
    discard_pending = 0U;
    rejected_batches = 0U;
    latest.valid = false;
    latest.overcapture_since_sample = false;

    /* Load the prescaler with UG while limiting UIF to counter overflow. */
    TIM3->CR1 = TIM_CR1_URS;
    TIM3->PSC = prescaler;
    TIM3->ARR = UINT16_MAX;
    tim3_port_load_prescaler();

    /* Reset leaves CC1E and CC2E clear so both input selections are writable. */
    /* Both input prescaler and filter fields stay at divide-by-one and no filter. */
    tim3_port_write_ccmr1(TIM_CCMR1_CC1S_0 | TIM_CCMR1_CC2S_1);
    TIM3->DIER = TIM_DIER_CC1IE | TIM_DIER_CC2IE;
    tim3_port_enable_irq();
    TIM3->CR1 = TIM_CR1_URS | TIM_CR1_CEN;
    /* Arm both capture paths after the acquisition state, IRQ, and counter are ready. */
    TIM3->CCER = TIM_CCER_CC1E | TIM_CCER_CC2E | TIM_CCER_CC2P;
    return true;
}

bool tim3_capture_init(uint32_t timer_clock_hz)
{
    return initialize(timer_clock_hz, NULL, 0U);
}

bool tim3_capture_init_timed(uint32_t timer_clock_hz, uint64_t (*now_us)(void),
                             uint32_t timeout)
{
    return now_us != NULL && timeout != 0U && initialize(timer_clock_hz, now_us, timeout);
}

static bool partial_expired(uint64_t edge_us)
{
    const uint64_t age = edge_us - opening_us;
    return clock_us && (age >= timeout_us || age > UINT16_MAX);
}

static void on_rising(uint16_t tick, uint64_t edge_us, uint64_t service_us)
{
    if (state == WAIT_CLOSING_RISE && !partial_expired(edge_us)) {
        uint16_t period = elapsed(tick, opening_rise);
        uint16_t high = elapsed(falling_edge, opening_rise);
        if (high > 0U && high < period) {
            latest.period = period;
            latest.high = high;
            latest.valid = true;
            latest.overcapture_since_sample = false;
            publication_us = service_us;
        }
    }

    opening_rise = tick;
    opening_us = edge_us;
    state = WAIT_FALL;
}

static void on_falling(uint16_t tick, uint64_t edge_us)
{
    if (state == WAIT_FALL && !partial_expired(edge_us)) {
        falling_edge = tick;
        state = WAIT_CLOSING_RISE;
    } else {
        state = WAIT_RISE;
    }
}

void tim3_capture_irq(void)
{
    const uint32_t pending = tim3_port_read_status();
    const uint16_t rise = (pending & TIM_SR_CC1IF) ? tim3_port_read_ccr1() : 0U;
    const uint16_t fall = (pending & TIM_SR_CC2IF) ? tim3_port_read_ccr2() : 0U;
    const uint32_t overcapture = tim3_port_read_status() & (TIM_SR_CC1OF | TIM_SR_CC2OF);
    if (overcapture != 0U) {
        if (rejected_batches < UINT32_MAX) {
            ++rejected_batches;
        }
        state = WAIT_RISE;
        latest.overcapture_since_sample = true;
        tim3_port_write_status(TIM3_SR_WRITABLE & ~overcapture);
        /* A pending timestamp can predate the acknowledgment. Leave its IF
         * intact and drain that latch on the next invocation. */
        discard_pending = tim3_port_read_status() & (TIM_SR_CC1IF | TIM_SR_CC2IF);
        return;
    }

    const uint32_t usable = pending & ~discard_pending;
    discard_pending &= ~pending;
    const bool has_rise = (usable & TIM_SR_CC1IF) != 0U;
    const bool has_fall = (usable & TIM_SR_CC2IF) != 0U;
    if (!has_rise && !has_fall) {
        return;
    }
    const uint64_t service_us = clock_us ? clock_us() : 0U;
    const uint16_t now = (uint16_t)TIM3->CNT;
    const uint16_t rise_age = elapsed(now, rise);
    const uint16_t fall_age = elapsed(now, fall);
    const uint64_t rise_us = service_us - rise_age;

    if (has_rise && has_fall) {
        /* Both edges must be less than one wrap old. The older one has the
         * greater modular age, even when the two captures straddle zero. */

        if (rise_age > fall_age) {
            on_rising(rise, rise_us, service_us);
            on_falling(fall, service_us - fall_age);
        } else if (fall_age > rise_age) {
            on_falling(fall, service_us - fall_age);
            on_rising(rise, rise_us, service_us);
        } else {
            state = WAIT_RISE;
        }
    } else if (has_rise) {
        on_rising(rise, rise_us, service_us);
    } else if (has_fall) {
        on_falling(fall, service_us - fall_age);
    }
}

uint32_t tim3_capture_rejected_batches(void)
{
    const uint32_t previous = tim3_port_mask_interrupts();
    const uint32_t count = rejected_batches;
    tim3_port_restore_interrupts(previous);
    return count;
}

bool tim3_capture_read(tim3_measurement_t *out)
{
    if (out == NULL) {
        return false;
    }

    const uint32_t previous = tim3_port_mask_interrupts();
    const sample_ticks_t snapshot = latest;
    const bool stale = snapshot.valid && clock_us && clock_us() - publication_us >= timeout_us;
    tim3_port_restore_interrupts(previous);
    if (!snapshot.valid) {
        return false;
    }

    out->period_ticks = snapshot.period;
    out->high_ticks = snapshot.high;
    out->frequency_hz = (double)COUNTER_HZ / snapshot.period;
    out->duty_percent = 100.0 * snapshot.high / snapshot.period;
    out->overcapture_since_sample = snapshot.overcapture_since_sample;
    out->stale = stale;
    return true;
}
