#ifndef TIM3_MODEL_PORT_H
#define TIM3_MODEL_PORT_H

#include <stdint.h>

/* Host-only subset of the RM0090 register fields used by the shared driver. */
#define TIM_CR1_CEN       (UINT32_C(1) << 0)
#define TIM_CR1_URS       (UINT32_C(1) << 2)
#define TIM_DIER_UIE      (UINT32_C(1) << 0)
#define TIM_DIER_CC1IE    (UINT32_C(1) << 1)
#define TIM_DIER_CC2IE    (UINT32_C(1) << 2)
#define TIM_SR_UIF        (UINT32_C(1) << 0)
#define TIM_SR_CC1IF      (UINT32_C(1) << 1)
#define TIM_SR_CC2IF      (UINT32_C(1) << 2)
#define TIM_SR_CC3IF      (UINT32_C(1) << 3)
#define TIM_SR_CC4IF      (UINT32_C(1) << 4)
#define TIM_SR_TIF        (UINT32_C(1) << 6)
#define TIM_SR_CC1OF      (UINT32_C(1) << 9)
#define TIM_SR_CC2OF      (UINT32_C(1) << 10)
#define TIM_SR_CC3OF      (UINT32_C(1) << 11)
#define TIM_SR_CC4OF      (UINT32_C(1) << 12)
#define TIM_CCMR1_CC1S_0  (UINT32_C(1) << 0)
#define TIM_CCMR1_CC1S_1  (UINT32_C(1) << 1)
#define TIM_CCMR1_CC1S    (UINT32_C(3) << 0)
#define TIM_CCMR1_IC1PSC  (UINT32_C(3) << 2)
#define TIM_CCMR1_IC1F    (UINT32_C(15) << 4)
#define TIM_CCMR1_CC2S_0  (UINT32_C(1) << 8)
#define TIM_CCMR1_CC2S_1  (UINT32_C(1) << 9)
#define TIM_CCMR1_CC2S    (UINT32_C(3) << 8)
#define TIM_CCMR1_IC2PSC  (UINT32_C(3) << 10)
#define TIM_CCMR1_IC2F    (UINT32_C(15) << 12)
#define TIM_CCER_CC1E     (UINT32_C(1) << 0)
#define TIM_CCER_CC1P     (UINT32_C(1) << 1)
#define TIM_CCER_CC1NP    (UINT32_C(1) << 3)
#define TIM_CCER_CC2E     (UINT32_C(1) << 4)
#define TIM_CCER_CC2P     (UINT32_C(1) << 5)
#define TIM_CCER_CC2NP    (UINT32_C(1) << 7)

typedef struct {
    uint32_t CR1, DIER, SR, CCMR1, CCER, CNT, PSC, ARR, CCR1, CCR2;
} tim3_model_registers_t;

extern tim3_model_registers_t tim3_model_registers;
#define TIM3 (&tim3_model_registers)

void tim3_port_load_prescaler(void);
uint32_t tim3_port_read_status(void);
void tim3_port_write_status(uint32_t value);
void tim3_port_write_ccmr1(uint32_t value);
uint16_t tim3_port_read_ccr1(void);
uint16_t tim3_port_read_ccr2(void);

/* Host callers advance time and service IRQs serially. */
uint32_t tim3_port_mask_interrupts(void);
void tim3_port_restore_interrupts(uint32_t previous);

#endif
