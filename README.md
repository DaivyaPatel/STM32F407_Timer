# STM32F407 TIM3 PWM Input Capture

An Embedded C driver for measuring PWM frequency and duty cycle with STM32F407 TIM3. The target code uses CMSIS device definitions and direct register access. A native timer model accepts timestamped signal edges and exercises the same measurement logic on Windows without a board.

## How it works

TIM3 runs continuously as a 16-bit up-counter at 1 MHz. The driver leaves `SMCR` at its reset value and starts the counter with `CR1.CEN`, so the internal clock drives the counter. With `ARR=0xFFFF`, `CNT` advances from 0 to 65,535 and then rolls back to 0. [RM0090 counter modes](https://www.st.com/resource/en/reference_manual/dm00031020-stm32f405-415-stm32f407-417-stm32f427-437-and-stm32f429-439-advanced-arm-based-32-bit-mcus-stmicroelectronics.pdf#page=595) · [RM0090 slave-mode selection](https://www.st.com/resource/zh/reference_manual/DM00031020.pdf#page=634)

A single input on TI1 reaches two capture paths. The driver writes `CC1S=01` for CH1's direct TI1 path and `CC2S=10` for CH2's indirect TI1 path while both channels are disabled. In `CCER`, `CC1NP:CC1P=00` selects rising edges for `CCR1` and `CC2NP:CC2P=01` selects falling edges for `CCR2`. The driver publishes a sample after an opening rise, an intervening fall, and a closing rise. The closing rise also starts the next cycle. [RM0090 input selection](https://www.st.com/resource/en/reference_manual/rm0090-stm32f407-advanced-armbased-32bit-mcus-stmicroelectronics.pdf#page=641) · [RM0090 capture polarity](https://www.st.com/resource/zh/reference_manual/DM00031020.pdf#page=644)

Both `ICxPSC` fields are zero for one capture per matching edge. Both `ICxF` fields are zero to disable programmable digital filtering. The capture prescalers control which edges are captured, while the timer's `PSC` sets the counter tick rate. The native model exercises the divide-by-one, unfiltered configuration. [RM0090 capture prescaler and filter](https://www.st.com/resource/en/reference_manual/rm0090-stm32f407-advanced-armbased-32bit-mcus-stmicroelectronics.pdf#page=641)

At 1 MHz, one tick is 1 µs. The reference waveform is 1 kHz at 30% duty cycle, which corresponds to 1,000 period ticks and 300 high ticks. Modular subtraction handles counter rollover when the true period is strictly below 65,536 ticks. The application supplies the effective TIM3 kernel clock in hertz.

The interrupt handler reads the pending channel's `CCRx` to collect the timestamp and acknowledge `CCxIF`. The driver enables `DIER.CC1IE` and `DIER.CC2IE` and leaves `DIER.UIE=0`, so rollover sets `UIF` without requesting a timer interrupt. Each capture must be serviced before the next edge on the same channel overwrites it. That condition sets `CCxOF`, which has its own write-zero acknowledgment. [STM32F407 reference manual, input capture](https://www.st.com/resource/zh/reference_manual/DM00031020.pdf#page=610) · [Timer status register](https://www.st.com/resource/en/reference_manual/dm00031020-stm32f405-415-stm32f407-417-stm32f427-437-and-stm32f429-439-advanced-arm-based-32-bit-mcus-stmicroelectronics.pdf#page=636)

When both capture flags are pending, the ISR reads `CNT` once and computes each edge's age as `(uint16_t)(CNT - CCRx)`. The larger age identifies the earlier edge if both captures are less than 65,536 ticks old and neither latch has been overwritten. For example, a fall at counter 65,300 and a rise at 464 have ages 710 and 10 when serviced at 474. The fall is processed first. Equal ages discard the partial cycle and acquisition resumes at the next rising edge.

Each ISR invocation uses its initial status snapshot. If the other channel captures an edge between that snapshot and the selected capture-register read, its flag stays pending for the next invocation. The target acknowledges capture through the peripheral's CCR read side effect. The native model emulates that side effect in RAM and exercises this timing in the `late_capture` test.

### Recovery after a capture register is overwritten

After consuming the selected CCRs, the ISR reads SR again. Either `CC1OF` or `CC2OF` means an unread capture was overwritten. The ISR discards the entire batch and partial cycle. It acknowledges the observed overcapture bits with one direct SR write. TIM3's writable flag mask is `0x1E5F` (bits 0–4, 6, and 9–12). The write puts zeros in the observed overcapture positions, ones in the other flag positions, and zeros in reserved positions. [RM0090 §18.4.5, TIM2–TIM5 status register](https://www.keil.com/dd/docs/datashts/st/stm32f4xx/dm00031020.pdf#page=618)

Repeated overwrites can share one sticky bit, including an overwrite coincident with acknowledgment. Software cannot count those losses from SR. After acknowledgment the ISR records which latches are already pending. On the next service it reads and discards those timestamps since they may belong to the damaged interval. A subsequent clean rise can open a new cycle. The `overcapture` test exercises this recovery and checks that unrelated flags survive acknowledgment.

A successful `tim3_capture_read()` returns the last complete cycle. Its `overcapture_since_sample` field is true if an overwrite was observed since that cycle was published. It clears on the next valid publication. Before the first complete cycle, reads return false even if an overwrite has occurred.

Call `tim3_capture_rejected_batches()` from foreground to read the cumulative count of ISR batches discarded for overcapture. One batch adds one even when both channels report an overwrite. A sticky flag can cover several lost edges. The counter saturates at `UINT32_MAX` and resets on successful initialization. Polling works before the first valid sample. The getter saves the incoming interrupt mask, copies the count, and restores the mask.

Each ISR invocation reads at most two capture latches. The rejection path reads SR three times and writes it once. It returns with any newly pending capture available for later service, so an active input cannot extend the current invocation through a retry loop. The native fault tests inject edges after the first SR read, between the CCR1 and CCR2 reads, and immediately before the SR acknowledgment write. These are software-visible register access boundaries. On-board IRQ latency still requires measurement.

### How edges form one PWM cycle

| Acquisition state and retained timestamps | Rising edge | Falling edge |
| --- | --- | --- |
| Waiting for an opening rise, no timestamps | Save the opening rise and wait for a fall. | Ignore the edge and keep waiting. |
| Waiting for a fall, opening rise saved | Replace the opening rise and keep waiting for a fall. | Save the fall and wait for the closing rise. |
| Waiting for a closing rise, opening rise and fall saved | Compute both deltas from the opening rise. Publish if `0 < high < period`. Use this rise to open the next cycle even if the candidate fails. | Discard the partial cycle and wait for a new opening rise. |

Reads return the last complete sample while a new cycle is being acquired or a candidate is rejected. For example, with rises at 100, 1,100, and 2,100 and falls at 400 and 1,850, the first high time is 300 ticks and the second is 750 ticks. The fall at 1,850 leaves the 30% result available until the rise at 2,100 publishes 75%.

The `duty_change` test replays those same edges with the interrupt delayed until tick 1,850. Both capture registers then hold unread edges. The ISR processes the rise at 1,100 first, publishing the 30% cycle and opening the next one. It pairs the fall at 1,850 with that opening rise. Servicing the closing rise at 2,100 then publishes 75%, matching the immediate-service run.

If acquisition starts while TI1 is already high, the first observed fall has no opening timestamp. In the `mid_pulse` test, CH2 captures that fall at tick 200 and the ISR consumes it. The first measurable cycle opens at 900, falls at 1,200, and closes at 1,900. Only after the ISR services the closing rise can the reader obtain the period of 1,000 ticks and high time of 300 ticks.

### Recovery after missed edges

Run `ctest --test-dir build-native-release -R missed_ -V` to replay two interrupted waveforms around counter rollover. Both start with a published 30% sample. After a missed fall, the closing rise at tick 66,400 publishes 75%. After a missed rise, the closing rise at tick 67,000 publishes 25%. Both tests poll before servicing the closing capture to check that the previous sample is still available.

Two consecutive rises make the second rise the new opening timestamp. Two consecutive falls discard the partial cycle and leave the driver waiting for the next rise. If opposite edges arrive in one interrupt batch with equal timestamps, their order is ambiguous. The driver discards both and waits for a later rise. In each case the last complete sample stays readable until a fall and closing rise complete a cycle from the new opening rise. The rejected-batch counter counts only overwrites reported by TIM3's overcapture flags.

Some losses leave a valid-looking sequence. Suppose a 1 kHz input rises at ticks 100, 1,100 and 2,100 and falls at 400 and 1,400. If the rise at 1,100 and fall at 1,400 never reach the capture inputs, the observed edges are rise 100, fall 400, rise 2,100. A genuine 500 Hz signal at 15% duty produces the same observations. The driver therefore reports 2,000 period ticks and 300 high ticks. An application measuring a generator set to 1 kHz can flag that period using the generator's specified tolerance. The general-purpose driver accepts variable-frequency inputs within its supported period range.

### Why the period must fit within one counter wrap

In the `wrap` test, TI1 rises at absolute tick 65,400 (`CCR1 = 65400`), falls at 65,700 (`CCR2 = 164`), and rises again at 66,400 (`CCR1 = 864`). From the opening rise it takes 65,536 − 65,400 = 136 ticks to reach zero. The high time is therefore 136 + 164 = **300 ticks**, and the period is 136 + 864 = **1,000 ticks**. At 1 MHz this gives 1,000 Hz and 30% duty. The overflow flag stays set while the ISR acknowledges each capture by reading its CCR.

The driver subtracts two counter values in unsigned 32-bit arithmetic and converts the difference to 16 bits. This gives the elapsed interval modulo 65,536. Positive intervals of 1 through 65,535 ticks are unambiguous under the one-wrap limit. A PWM measurement needs at least one high tick and one low tick, so its supported period is **2 through 65,535 ticks**.

Consider edges at absolute ticks 100, 400, and 1,100. Extending the low phase by one wrap moves the closing rise to 66,636. Both waveforms produce the same three capture values (100, 400, 1,100), although their true periods are 1,000 and 66,536 ticks. The driver reports 1,000 period ticks for either input. Only the host stimulus knows the absolute edge times. Applications must enforce the period limit when interpreting a measurement.

## STM32F407 clock and input pin

The application sets up the system clock, APB1 divider, and GPIO pin mux before initializing capture. The driver sets `RCC_APB1ENR.TIM3EN` and reads back `RCC_APB1ENR` before continuing with timer initialization. The read-back accounts for the clock-enable delay documented by ST. The driver uses the supplied kernel clock to program the prescaler. [RM0090 APB1 clock gate](https://www.st.com/resource/en/reference_manual/rm0090-stm32f407-advanced-armbased-32bit-mcus-stmicroelectronics.pdf#page=247) · [ES0182 §2.2.13](https://www.st.com/resource/en/errata_sheet/dm00037591-stm32f405407xx-and-stm32f415417xx-device-limitations-stmicroelectronics.pdf#page=12)

1. Determine the TIM3 kernel clock from the configured APB1 divider. TIM3 uses `PCLK1` when APB1 is undivided and `2 × PCLK1` when APB1 is divided. For example, with `HCLK = 168 MHz` and APB1 divided by four, `PCLK1 = 42 MHz` and TIM3 receives 84 MHz. [RM0090 APB timer clock rule](https://www.st.com/resource/en/reference_manual/rm0090-stm32f407-advanced-armbased-32bit-mcus-stmicroelectronics.pdf#page=219)
2. Enable the selected GPIO port clock and configure the input pin for its TIM3 alternate function. On boards where PA6 is available, use AF2 to route the PWM signal to `TIM3_CH1` (TI1). Both capture channels use that one input. Check the board schematic for the physical connection to PA6. [STM32F405/407 alternate-function table](https://www.st.com/resource/en/datasheet/stm32f407vg.pdf#page=64)
3. Pass the kernel clock in hertz to `tim3_capture_init()`. In the 84 MHz example, pass `84000000U`. The driver sets `PSC=83` for a 1 MHz counter. Keep the TIM3 kernel clock stable while capturing so the tick-to-time conversion stays valid.

## Read a measurement

Include [`tim3_capture.h`](include/tim3_capture.h) in the application. After configuring the clock tree and input pin, call `tim3_capture_init(timer_clock_hz)` from foreground code. Supply the effective TIM3 kernel clock in hertz. A `true` return means capture is configured at 1 MHz.

On the STM32F407, the driver disables `TIM3_IRQn` at the NVIC before asserting and releasing `RCC_APB1RSTR.TIM3RST`. This resets the entire TIM3 peripheral while its interrupt handler is disabled. Reserve all TIM3 channels and `TIM3_IRQHandler` for this driver. [RM0090 APB1 peripheral reset](https://www.st.com/resource/en/reference_manual/rm0090-stm32f407-advanced-armbased-32bit-mcus-stmicroelectronics.pdf#page=239)

After configuring `DIER`, the driver clears any stale `TIM3_IRQn` pending state in the NVIC and then enables the interrupt line. `CCxIE` controls whether a pending `CCxIF` requests an interrupt. The capture register still latches the edge when its interrupt is masked. [CMSIS-Core NVIC functions](https://arm-software.github.io/CMSIS_5/5.9.0/Core/html/group__NVIC__gr.html) · [RM0090 input capture](https://www.st.com/resource/zh/reference_manual/DM00031020.pdf#page=610)

The driver sets `CC1E` and `CC2E` as its last initialization step, after resetting acquisition state, configuring the interrupt path, and starting the counter. This makes the first captured edge available to a ready handler with a running time base.

Call initialization and polling serially from one foreground context, such as the main loop. Pass a `tim3_measurement_t` output to `tim3_capture_read(&sample)`. It returns `false` and leaves the output untouched until the first valid rise–fall–rise cycle completes. A `true` return means it copied the latest complete sample, which may be the same sample as on the previous read.

Each successful `tim3_capture_init()` discards any partial cycle and clears the previous sample's availability before rearming capture. Acquisition starts by waiting for a new rising edge. Reads report unavailable until a full cycle has been captured after rearming.

The supplied TIM3 clock must be a positive integer multiple of 1 MHz. For example, 1,000,000 Hz is valid with `PSC=0`, but 1,000,001 Hz cannot produce an exact 1 MHz counter rate. If `tim3_capture_init()` rejects the clock, it leaves the existing timer and interrupt configuration intact. Capture continues from any cycle already in progress, and the last complete sample remains readable.

The 16-bit prescaler stores `divider − 1`, so it supports divisors from 1 through 65,536. The driver checks that the divisor fits before programming `PSC`. With the fixed 1 MHz counter rate and a `uint32_t` clock argument, the largest exact divisor expressible through the API is 4,294. The application supplies the actual board's TIM3 clock. [RM0090 timer time base](https://www.st.com/resource/en/reference_manual/dm00031020-stm32f405-407-415-417-437-455-469-application-note-stmicroelectronics.pdf#page=594)

| TIM3 kernel clock | `PSC` | `ARR` | Counter clock |
| ---: | ---: | ---: | ---: |
| 84 MHz | 83 | `0xFFFF` | 1 MHz |
| 16 MHz | 15 | `0xFFFF` | 1 MHz |

Because `PSC` is buffered, initialization writes `EGR.UG` to load the new divider and reset `CNT` to zero before enabling the counter or either capture channel. The model checks that ordering. Its timestamps are already in counter ticks. [RM0090 event generation register](https://www.st.com/resource/en/reference_manual/rm0090-stm32f407-advanced-armbased-32bit-mcus-stmicroelectronics.pdf#page=638)

Peripheral reset clears old status flags. The driver keeps `CR1.URS` set so the software-generated update loads the prescaler while `UIF` stays clear. Counter rollover can still set `UIF`. [RM0090 update request behavior](https://www.st.com/resource/zh/reference_manual/DM00031020.pdf#page=596)

ST's STM32F407 GCC startup vector names `TIM3_IRQHandler` and supplies a weak alias to `Default_Handler`. The driver's target adapter defines the strong `TIM3_IRQHandler` and forwards to `tim3_capture_irq()`. When linking a firmware image, check that its map resolves this symbol to `tim3_stm32f407.c`. [ST startup vector and weak handlers](https://github.com/STMicroelectronics/cmsis-device-f4/blob/master/Source/Templates/gcc/startup_stm32f407xx.s)

The ISR publishes two 16-bit tick counts and a validity flag when a rising edge closes a valid cycle. It clears the sample's overcapture indicator at publication. Successful foreground initialization clears both flags while TIM3 interrupt service is disabled. The ISR uses integer arithmetic and performs no allocation or logging.

On Cortex-M4, `tim3_capture_read()` saves `PRIMASK`, masks interrupts, copies the two counts and flag, and restores the saved mask. A caller that entered with interrupts masked keeps them masked. Frequency and duty are calculated from the local copy after restoration, so a newer interrupt can publish both counts without changing the result of the read already in progress.

The native fixtures drive the reader and ISR serially. The `snapshot` test services a pending closing edge at the simulated unmask operation. The interrupted read returns the earlier cycle in full and the next poll returns the newer cycle. The same fixture checks that a nested read respects an already-masked caller.

| Output | Calculation | Example with 1,000 period ticks and 300 high ticks |
| --- | --- | --- |
| `frequency_hz` | `1,000,000 / period_ticks` | `1,000 Hz` |
| `duty_percent` | `100 × high_ticks / period_ticks` | `30.0%` |

### Freshness timeout

Use `tim3_capture_init_timed(timer_clock_hz, now_us, timeout_us)` to enable freshness monitoring. Supply an application clock that advances in 1 µs units even when PWM stops. Its unsigned 64-bit timestamp may cross zero. Unsigned subtraction measures elapsed time for intervals shorter than its full wrap horizon (about 584,542 years). The callback must provide a coherent, bounded read in both the TIM3 ISR and foreground with interrupts masked. On Cortex-M4 a plain load of a shared 64-bit counter can tear. A hardware timebase with a coherent read procedure is one option. The callback must keep advancing independently of TIM3 edges and use the same microsecond rate as the capture counter.

Choose a positive timeout above the longest expected cycle, allowing margin for clock alignment and IRQ latency. For a nominal 1 kHz source, a 3,000 µs timeout allows three nominal periods since publication. Before the first valid cycle, `tim3_capture_read()` returns false. After publication it returns the last complete sample with `stale == false` while age is below the timeout. At equality and beyond it returns the historical sample with `stale == true`. Only publishing a complete cycle restarts the age at the closing capture's ISR service time. The original `tim3_capture_init()` selects untimed operation and reads report `stale == false`.

Partial acquisition has its own deadline from the opening edge, including at startup. For a delayed interrupt, the driver estimates each edge's monotonic time by subtracting its 16-bit capture age from the service timestamp. Each latch must be serviced within one TIM3 wrap. Sequential clock and CNT reads introduce timing uncertainty on hardware. A fall or closing rise whose age from the opening reaches the timeout or 65,536 µs expires that partial cycle. A returning rise opens a new cycle and a returning fall waits for an opening rise. This check runs on the capture path even if the application never polls during silence.

Polling evaluates publication age and copies the same sample with interrupts masked. If an eligible closing capture is pending at the threshold, a read before its ISR sees the old stale sample. A read after publication sees the new fresh one. Polling leaves acquisition state under ISR control.

## Build the native test executable

The host model accepts an absolute 64-bit tick, a timer input (TI1 or TI2), and an edge polarity. Each logical tick represents one post-prescaler count interval. The clock tests check the programmed PSC independently. While counting is enabled, the model advances CNT by elapsed ticks modulo `ARR + 1`. A backward timestamp is rejected before any register changes. Two edges may share a tick.

For each edge, the model decodes the channel's input selection, enable, and polarity before copying CNT into its CCR and setting its capture flag. A second capture on an unread channel replaces its timestamp and sets the overcapture flag. Reading that CCR clears its capture flag and preserves the overcapture flag. Fixtures check the enabled interrupt sources and modeled NVIC gate, then explicitly call the shared ISR. Delaying that call lets several edges arrive before service. The driver derives period and high time from the captured register values.

Run from the repository root in PowerShell with CMake, MinGW-w64 GCC, and `mingw32-make` on `PATH`. For a fresh configure, use an unused build directory. The native configuration builds the shared driver, host model, and test executable without CMSIS headers.

```powershell
cmake -S . -B build-native-release -G 'MinGW Makefiles' -DCMAKE_BUILD_TYPE=Release -DTIM3_BUILD_STM32F407=OFF
cmake --build build-native-release
ctest --test-dir build-native-release -N
ctest --test-dir build-native-release --output-on-failure
ctest --test-dir build-native-release -R '^wrap$' -V
```

A Windows Release build with CMake 4.2.3, MinGW-w64 GCC 15.1.0, and GNU Make 4.4.1 passed all 23 scenarios. The verbose wrap run printed `period=1000 ticks, high=300 ticks, frequency=1000 Hz, duty=30%`. Fixture checks stay active in Release and report the source file, line, and failing condition.

Native execution models timer behavior. GPIO alternate-function setup, the actual timer clock, and interrupt timing are board-level checks.

To follow the wrap test through the code, start at the TI1 fall at tick 65,700. In `tim3_model_edge()`, the indirect CH2 mapping and falling polarity select that edge. The model latches 164 in `CCR2` and sets `CC2IF`. The fixture calls `tim3_capture_irq()`, which reads `CCR2` to acknowledge the capture. `on_falling()` saves 164 alongside the opening rise of 65,400 and waits for the closing rise. When CH1 captures 864, `on_rising()` publishes 1,000 period ticks and 300 high ticks. The foreground call to `tim3_capture_read()` copies the pair and converts it to 1,000 Hz and 30%. [Wrap fixture](tests/test_capture.c) · [Timer model](host/tim3_model.c) · [Capture driver](src/tim3_capture.c)

Run `ctest --test-dir build-native-release -R '^clean$' -V` to trace the baseline result. TI1 rises at tick 100, falls at 400, and rises again at 1,100. A foreground read still reports unavailable while that final capture awaits interrupt service. Once the ISR runs, the period is 1,100 − 100 = 1,000 ticks and the high time is 400 − 100 = 300 ticks, giving 1,000 Hz at 30% duty.

The `clock` case also exercises reinitialization during an active cycle. It checks that capture continues after a rejected clock and starts a new cycle after successful reinitialization. Run it with `ctest --test-dir build-native-release -R clock --output-on-failure`.
