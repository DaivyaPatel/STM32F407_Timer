#ifndef TIM3_CAPTURE_H
#define TIM3_CAPTURE_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint16_t period_ticks;
    uint16_t high_ticks;
    double frequency_hz;
    double duty_percent;
} tim3_measurement_t;

/* Call from foreground. Claims TIM3 exclusively. The caller sets the TI1 pin
 * mux and supplies the live TIM3 kernel clock. A rejected clock changes nothing.
 * A successful init resets the timer and clears the previous measurement. */
bool tim3_capture_init(uint32_t timer_clock_hz);

/* Foreground snapshot. Returns false before a completed cycle or for NULL.
 * The latest sample remains available until replaced or successfully reinitialized. */
bool tim3_capture_read(tim3_measurement_t *out);

/* TIM3 interrupt service. The host uses this entry point when its IRQ is pending. */
void tim3_capture_irq(void);

#endif
