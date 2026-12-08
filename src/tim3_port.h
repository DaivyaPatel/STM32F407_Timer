#ifndef TIM3_PORT_H
#define TIM3_PORT_H

#include <stdint.h>

#ifdef TIM3_HOST_MODEL
#include "tim3_model_port.h"
#else
#include "stm32f407xx.h"

static inline uint32_t tim3_port_read_status(void)
{
    return TIM3->SR;
}

static inline void tim3_port_write_status(uint32_t value)
{
    TIM3->SR = value;
}

static inline void tim3_port_load_prescaler(void)
{
    /* Transfer the buffered PSC value before starting the counter or capture. */
    TIM3->EGR = TIM_EGR_UG;
}

static inline void tim3_port_write_ccmr1(uint32_t value)
{
    TIM3->CCMR1 = value;
}

static inline uint16_t tim3_port_read_ccr1(void)
{
    return (uint16_t)TIM3->CCR1;
}

static inline uint16_t tim3_port_read_ccr2(void)
{
    return (uint16_t)TIM3->CCR2;
}

static inline uint32_t tim3_port_mask_interrupts(void)
{
    uint32_t previous = __get_PRIMASK();
    __disable_irq();
    return previous;
}

static inline void tim3_port_restore_interrupts(uint32_t previous)
{
    __set_PRIMASK(previous);
}
#endif

void tim3_port_reset(void);
void tim3_port_enable_irq(void);

#endif
