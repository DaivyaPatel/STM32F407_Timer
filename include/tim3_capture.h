#ifndef TIM3_CAPTURE_H
#define TIM3_CAPTURE_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint16_t period_ticks; /* Counter ticks from opening rise to closing rise. */
    uint16_t high_ticks;   /* Counter ticks from opening rise to falling edge. */
    double frequency_hz; /* PWM frequency in hertz (cycles per second). */
    double duty_percent; /* Percentage of the period spent high (0 to 100). */
    bool overcapture_since_sample; /* Lost capture since this cycle was published. */
    bool stale; /* Historical sample when the configured publication timeout elapsed. */
} tim3_measurement_t;

/* Call init and read serially from a single foreground context, such as the
 * main loop. Reserve interrupt-context calls for the service routine below. */

/* The application configures the system and APB1 clocks and routes its input
 * pin to TIM3 TI1 before calling from foreground. Pass the effective TIM3
 * kernel clock in hertz, before the timer prescaler. Keep that clock stable
 * while measuring. Returns true when capture is configured at 1 MHz, or false
 * if the supplied clock cannot produce an exact 1 MHz counter rate.
 * A successful init claims and resets TIM3 and takes ownership of TIM3_IRQn.
 * Reserve all TIM3 channels and TIM3_IRQHandler for this driver.
 * On every successful init, the driver discards any partial cycle and clears
 * measurement availability before arming capture. The read API reports
 * unavailable until a complete rise-fall-rise cycle is captured after arming.
 * A rejected clock returns false before the driver touches timer or interrupt
 * registers or resets acquisition state. An existing capture continues with
 * its current configuration, partial cycle, and latest complete sample. */
bool tim3_capture_init(uint32_t timer_clock_hz);

/* Same initialization, with freshness monitoring. now_us must give a coherent,
 * nonblocking 1 us monotonic reading in ISR and masked foreground contexts.
 * timeout_us must exceed the longest expected period. Zero is rejected. */
bool tim3_capture_init_timed(uint32_t timer_clock_hz, uint64_t (*now_us)(void),
                             uint32_t timeout_us);

/* Call from foreground to copy the latest complete measurement into out.
 * Returns true after copying a sample. Returns false before the first complete
 * rise-fall-rise cycle or for NULL and leaves the output untouched.
 * The latest sample remains available until replaced or successfully reinitialized. */
bool tim3_capture_read(tim3_measurement_t *out);

/* Foreground snapshot of IRQ batches discarded for overcapture. Saturates at
 * UINT32_MAX and resets on successful initialization. Available before the
 * first measurement. Each batch counts once even if both latches overflow. */
uint32_t tim3_capture_rejected_batches(void);

/* TIM3_IRQHandler calls this routine on target. It is the sole publisher of
 * complete measurements. The host calls it serially when its modeled IRQ is
 * pending. */
void tim3_capture_irq(void);

#endif
