#include "tim3_capture.h"
#include "tim3_port.h"

void tim3_port_reset(void)
{
    /* Keep TIM3 interrupt service disabled while resetting and configuring the timer. */
    NVIC_DisableIRQ(TIM3_IRQn);
    RCC->APB1ENR |= RCC_APB1ENR_TIM3EN;
    /* Read back the clock-enable register before continuing (ES0182, section 2.2.13). */
    (void)RCC->APB1ENR;
    RCC->APB1RSTR |= RCC_APB1RSTR_TIM3RST;
    RCC->APB1RSTR &= ~RCC_APB1RSTR_TIM3RST;
}

void tim3_port_enable_irq(void)
{
    /* Discard any controller pending state left over from before timer reset. */
    NVIC_ClearPendingIRQ(TIM3_IRQn);
    NVIC_EnableIRQ(TIM3_IRQn);
}

void TIM3_IRQHandler(void)
{
    tim3_capture_irq();
}
