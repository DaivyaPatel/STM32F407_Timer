#include "tim3_model.h"
#include "tim3_port.h"

tim3_model_registers_t tim3_model_registers;
static uint64_t model_time;
static bool irq_enabled;
static uint32_t primask;
static void (*after_unmask)(void);
static void (*after_status_read)(void);
static void (*after_ccr1_read)(void);
static void (*before_status_write)(void);

static void run_once(void (**slot)(void))
{
    void (*action)(void) = *slot;
    *slot = 0;
    if (action) {
        action();
    }
}
static tim3_model_read_counts_t capture_reads;
static bool prescaler_loaded_while_disabled;

void tim3_model_reset(void)
{
    model_time = 0U;
    primask = 0U;
    after_unmask = 0;
    tim3_port_reset();
}

void tim3_port_reset(void)
{
    tim3_model_registers = (tim3_model_registers_t){.ARR = UINT16_MAX};
    irq_enabled = false;
    after_status_read = 0;
    after_ccr1_read = 0;
    before_status_write = 0;
    capture_reads = (tim3_model_read_counts_t){0};
    prescaler_loaded_while_disabled = false;
}

void tim3_model_after_next_unmask(void (*action)(void))
{
    after_unmask = action;
}

uint32_t tim3_port_mask_interrupts(void)
{
    const uint32_t previous = primask;
    primask = 1U;
    return previous;
}

void tim3_port_restore_interrupts(uint32_t previous)
{
    const uint32_t masked = primask;
    primask = previous;
    if (masked && !primask && after_unmask) {
        void (*action)(void) = after_unmask;
        after_unmask = 0;
        action();
    }
}

void tim3_port_enable_irq(void)
{
    irq_enabled = true;
}

void tim3_port_load_prescaler(void)
{
    prescaler_loaded_while_disabled = (TIM3->CR1 & TIM_CR1_CEN) == 0U &&
                                      (TIM3->CCER & (TIM_CCER_CC1E | TIM_CCER_CC2E)) == 0U;
    /* Model time is already divided into counter ticks. UG reinitializes CNT. */
    TIM3->CNT = 0U;
    if ((TIM3->CR1 & TIM_CR1_URS) == 0U) {
        TIM3->SR |= TIM_SR_UIF;
    }
}

bool tim3_model_prescaler_loaded_while_disabled(void)
{
    return prescaler_loaded_while_disabled;
}

void tim3_port_write_ccmr1(uint32_t value)
{
    uint32_t locked = 0U;
    if ((TIM3->CCER & TIM_CCER_CC1E) != 0U) {
        locked |= TIM_CCMR1_CC1S;
    }
    if ((TIM3->CCER & TIM_CCER_CC2E) != 0U) {
        locked |= TIM_CCMR1_CC2S;
    }
    TIM3->CCMR1 = (TIM3->CCMR1 & locked) | (value & ~locked);
}

void tim3_model_after_next_status_read(void (*action)(void))
{
    after_status_read = action;
}

uint32_t tim3_port_read_status(void)
{
    const uint32_t status = TIM3->SR;
    run_once(&after_status_read);
    return status;
}

void tim3_model_before_next_status_write(void (*action)(void))
{
    before_status_write = action;
}

void tim3_model_after_next_ccr1_read(void (*action)(void))
{
    after_ccr1_read = action;
}

void tim3_port_write_status(uint32_t value)
{
    run_once(&before_status_write);
    /* RAM emulation of rc_w0: ones preserve flags, zeros acknowledge them. */
    TIM3->SR &= value;
}

tim3_model_read_counts_t tim3_model_capture_reads(void)
{
    return capture_reads;
}

uint16_t tim3_port_read_ccr1(void)
{
    /* The RAM model implements the hardware's read-to-clear side effect. */
    ++capture_reads.ccr1;
    TIM3->SR &= ~TIM_SR_CC1IF;
    const uint16_t captured = (uint16_t)TIM3->CCR1;
    run_once(&after_ccr1_read);
    return captured;
}

uint16_t tim3_port_read_ccr2(void)
{
    ++capture_reads.ccr2;
    TIM3->SR &= ~TIM_SR_CC2IF;
    return (uint16_t)TIM3->CCR2;
}

bool tim3_model_advance_to(uint64_t tick)
{
    if (tick < model_time) {
        return false;
    }

    if ((TIM3->CR1 & TIM_CR1_CEN) != 0U) {
        const uint64_t delta = tick - model_time;
        const uint64_t modulus = (uint64_t)TIM3->ARR + 1U;
        if (delta >= modulus - TIM3->CNT) {
            TIM3->SR |= TIM_SR_UIF;
        }
        TIM3->CNT = (uint32_t)((TIM3->CNT + delta % modulus) % modulus);
    }
    model_time = tick;
    return true;
}

static bool channel_accepts(uint32_t selection, uint32_t channel_bits,
                            tim3_model_input_t direct, tim3_model_input_t indirect,
                            tim3_model_input_t input, tim3_model_edge_t edge)
{
    const bool mapped = (selection == 1U && input == direct) ||
                        (selection == 2U && input == indirect);
    const bool enabled = (channel_bits & TIM_CCER_CC1E) != 0U;
    const uint32_t polarity = channel_bits & (TIM_CCER_CC1NP | TIM_CCER_CC1P);
    const uint32_t expected = edge == TIM3_MODEL_FALLING ? TIM_CCER_CC1P : 0U;
    return mapped && enabled && polarity == expected;
}

static void latch(uint32_t *ccr, uint32_t capture_flag, uint32_t overcapture_flag)
{
    if ((TIM3->SR & capture_flag) != 0U) {
        TIM3->SR |= overcapture_flag;
    }
    *ccr = TIM3->CNT;
    TIM3->SR |= capture_flag;
}

bool tim3_model_edge(uint64_t tick, tim3_model_input_t input, tim3_model_edge_t edge)
{
    if (!tim3_model_advance_to(tick)) {
        return false;
    }

    /* Each channel's CCxS is relative to that channel's direct input. */
    if (channel_accepts(TIM3->CCMR1 & 3U, TIM3->CCER,
                        TIM3_MODEL_TI1, TIM3_MODEL_TI2, input, edge)) {
        latch(&TIM3->CCR1, TIM_SR_CC1IF, TIM_SR_CC1OF);
    }
    if (channel_accepts((TIM3->CCMR1 >> 8U) & 3U, TIM3->CCER >> 4U,
                        TIM3_MODEL_TI2, TIM3_MODEL_TI1, input, edge)) {
        latch(&TIM3->CCR2, TIM_SR_CC2IF, TIM_SR_CC2OF);
    }
    return true;
}

bool tim3_model_irq_pending(void)
{
    /* UIF, CC1IF, and CC2IF share positions with their interrupt enables. */
    const uint32_t irq_flags = TIM_SR_UIF | TIM_SR_CC1IF | TIM_SR_CC2IF;
    return irq_enabled && (TIM3->SR & TIM3->DIER & irq_flags) != 0U;
}
