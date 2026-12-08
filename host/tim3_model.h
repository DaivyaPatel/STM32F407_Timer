#ifndef TIM3_MODEL_H
#define TIM3_MODEL_H

#include <stdbool.h>
#include <stdint.h>

typedef enum { TIM3_MODEL_TI1 = 1, TIM3_MODEL_TI2 = 2 } tim3_model_input_t;
typedef enum { TIM3_MODEL_RISING, TIM3_MODEL_FALLING } tim3_model_edge_t;

typedef struct {
    uint32_t ccr1;
    uint32_t ccr2;
} tim3_model_read_counts_t;

tim3_model_read_counts_t tim3_model_capture_reads(void);
/* Run once, immediately after the ISR samples SR and before it consumes CCRs. */
void tim3_model_after_next_status_read(void (*action)(void));
void tim3_model_after_next_ccr1_read(void (*action)(void));
void tim3_model_before_next_status_write(void (*action)(void));
/* Run a fixture action once when the simulated CPU next unmasks interrupts. */
void tim3_model_after_next_unmask(void (*action)(void));

/* Absolute model time is in counter ticks. Backward timestamps are rejected. */
void tim3_model_reset(void);
bool tim3_model_advance_to(uint64_t tick);
bool tim3_model_edge(uint64_t tick, tim3_model_input_t input, tim3_model_edge_t edge);
bool tim3_model_irq_pending(void);
bool tim3_model_prescaler_loaded_while_disabled(void);

#endif
