# STM32F407 TIM3 PWM Input Capture

An Embedded C driver for measuring PWM frequency and duty cycle with STM32F407 TIM3. The target code uses CMSIS device definitions and direct register access. A native timer model accepts timestamped signal edges and exercises the same measurement logic on Windows without a board.

## How it works

TIM3 runs continuously as a 16-bit up-counter at 1 MHz. A single input on TI1 reaches two capture paths. CH1 latches a rising edge in `CCR1`, and CH2 latches a falling edge in `CCR2`. The driver publishes a sample after an opening rise, an intervening fall, and a closing rise. The closing rise also starts the next cycle.

At 1 MHz, one tick is 1 µs. The reference waveform is 1 kHz at 30% duty cycle, which corresponds to 1,000 period ticks and 300 high ticks. Modular subtraction handles counter rollover when the true period is strictly below 65,536 ticks. The application supplies the effective TIM3 kernel clock in hertz.

The interrupt handler reads the pending channel's `CCRx` to collect the timestamp and acknowledge `CCxIF`. Timer rollover can set `UIF`, but update interrupts are disabled. Each capture must be serviced before the next edge on the same channel overwrites it. That condition sets `CCxOF`, which has its own write-zero acknowledgment. [STM32F407 reference manual, input capture](https://www.st.com/resource/zh/reference_manual/DM00031020.pdf#page=610) · [Timer status register](https://www.st.com/resource/en/reference_manual/dm00031020-stm32f405-415-stm32f407-417-stm32f427-437-and-stm32f429-439-advanced-arm-based-32-bit-mcus-stmicroelectronics.pdf#page=636)

## Build the native test executable

Run from the repository root in PowerShell with CMake and MinGW-w64 on `PATH`.

```powershell
cmake -S . -B build-native -G 'MinGW Makefiles' -DCMAKE_BUILD_TYPE=Debug
cmake --build build-native
ctest --test-dir build-native --output-on-failure
ctest --test-dir build-native -R '^wrap$' -V
```

The native suite includes clean PWM, counter rollover, startup mid-pulse, changing duty, delayed interrupt service, input routing, and clock validation. Native execution models timer behavior. GPIO alternate-function setup, the actual timer clock, and interrupt timing are board-level checks.
