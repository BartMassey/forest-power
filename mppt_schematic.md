# Four-Channel Solar MPPT Buck Converter Schematic

## System Overview

Four independent synchronous buck converters, each with MCU-controlled MPPT algorithm.
- Input: 3.8-7V solar panels (6V nominal)
- Output: 3.6V NiMH battery pack (3× 1.2V cells)
- Control: STM32L0 microcontroller with dual PWM per channel
- Power: ~5W per channel maximum

## Power Stage (Per Channel)

```
Solar Panel (+) [3.8-7V]
    |
    +---- R1 (1MΩ) ----+---- R2 (470kΩ) ---- GND
    |                   |
    |                   +----> ADC_Vx (Panel Voltage Sense)
    |                          [V_ADC = V_PANEL × 0.32]
    |
    C_IN (22µF/16V, 1206)
    |
    +----> Q1 Source (P-channel MOSFET: DMG2305UX-7)
           |
           Q1 Gate <---- R_GATE1 (10Ω) <---- PWM_HIGH (inverted, 3.3V)
           |                                  [LOW = Q1 ON]
           Q1 Drain
           |
           +----> SW (Switching Node, 0-6V @ 100kHz)
                  |
                  +---- L1 (22µH, 2.3A) ----+----> Battery (+) [3.6V nom, 4.5V max]
                  |                          |
                  Q2 Drain (N-channel)      C_OUT (47µF/10V, 1206)
                  |                          |
                  Q2 Gate <---- R_GATE2 (10Ω) <---- PWM_LOW (normal, 3.3V)
                  |                                  [HIGH = Q2 ON]
                  Q2 Source (AO3400A)
                  |
                 GND
                  
Battery (+) ----+
                |
           R_SENSE (0.05Ω, 1W, 2512)
                |
                +----> INA180A1 (V+, Pin 1)
                |
           Battery (+)
           
       INA180A1 (V-, Pin 2) <---- R_SENSE other end
                |
       INA180A1 (GND, Pin 3) ---- GND
                |
       INA180A1 (OUT, Pin 6) -----> ADC_Ix (Current Sense)
                |                    [Gain = 20V/V]
                |                    [I = V_ADC / (20 × 0.05Ω)]
       INA180A1 (VCC, Pin 5) <---- 3.3V
                |
       INA180A1 (REF, Pin 4) ---- R_INA (10kΩ) ---- GND
       
       C_BYPASS1 (100nF) between 3.3V and GND (near INA180)
       C_BYPASS2 (100nF) between 3.3V and GND (near MCU pins)
```

## Four-Channel Pin Assignments

### Channel 0 (Solar Panel 1)
- PWM_HIGH: TIM2_CH1 (PA0)
- PWM_LOW: TIM2_CH2 (PA1)
- ADC_Vx: ADC_IN0 (PA4)
- ADC_Ix: ADC_IN1 (PA5)

### Channel 1 (Solar Panel 2)
- PWM_HIGH: TIM2_CH3 (PA2)
- PWM_LOW: TIM2_CH4 (PA3)
- ADC_Vx: ADC_IN2 (PA6)
- ADC_Ix: ADC_IN3 (PA7)

### Channel 2 (Solar Panel 3)
- PWM_HIGH: TIM3_CH1 (PB4)
- PWM_LOW: TIM3_CH2 (PB5)
- ADC_Vx: ADC_IN4 (PB0)
- ADC_Ix: ADC_IN5 (PB1)

### Channel 3 (Solar Panel 4)
- PWM_HIGH: TIM3_CH3 (PB0) - alternate function
- PWM_LOW: TIM3_CH4 (PB1) - alternate function
- ADC_Vx: ADC_IN6 (PC0)
- ADC_Ix: ADC_IN7 (PC1)

### Additional Signals
- Battery voltage sense: ADC_IN8 (PC2)
- Status LED (optional): PC13

## Component Specifications

### MOSFETs
- **Q1 (High-side P-channel)**: DMG2305UX-7
  - Vds: -20V, Id: -4.2A
  - Rds(on): ~75mΩ @ Vgs=-3.3V
  - SOT-23 package
  - Gate driven inverted (LOW = ON)

- **Q2 (Low-side N-channel)**: AO3400A
  - Vds: 30V, Id: 5.7A
  - Rds(on): ~60mΩ @ Vgs=2.5V
  - SOT-23 package
  - Gate driven normal (HIGH = ON)

### Inductor
- **L1**: SWPA4020S220MT
  - 22µH, DCR: 75mΩ max
  - Saturation current: 2.3A
  - 4mm × 4mm × 2mm

### Current Sense Amplifier
- **INA180A1**: 20V/V gain
  - Common-mode: 26V max
  - Bandwidth: 350kHz
  - Rail-to-rail output
  - SOT-23-6 package

## Power Budget (Per Channel)

At 1A output current:
- Q1 loss: 1² × 75mΩ = 75mW (15°C rise)
- Q2 loss: 1² × 60mΩ = 60mW
- L1 loss: 1² × 75mΩ = 75mW
- R_SENSE: 1² × 50mΩ = 50mW
- Switching losses: ~15mW
- INA180 quiescent: ~0.3mW
- Total: ~275mW

Efficiency at 5W: 95.5%

## PCB Layout Guidelines

### Critical Considerations
1. **Minimize switching loop**: Q1, Q2, C_IN must be close together
2. **Star ground**: All grounds meet at one point near battery connection
3. **Gate traces short**: < 10mm from MCU to MOSFET gates
4. **Current sense placement**: INA180 away from SW node to reduce noise
5. **Voltage divider**: Close to solar input, away from switching noise

### Ground Plane Strategy
- Single solid ground plane
- Star point at battery negative terminal
- Separate analog ground trace for INA180
- Connect analog and power grounds at star point only

### Trace Widths (1oz copper)
- Solar input: 20mil minimum (1A capability)
- Switching node (SW): 30mil minimum
- Battery output: 20mil minimum
- Gate drives: 10mil
- Analog signals: 10mil

## Timing and Control

### PWM Configuration
- Frequency: 100kHz (period = 10µs)
- Dead-time: ~100-200ns between high and low side
- Duty cycle range: 10% - 90%

### MPPT Update Rate
- 20Hz (50ms period)
- Allows 5 switching cycles between updates
- Fast enough to track changing light conditions

### Deep Sleep Wake
- RTC alarm: every 30 minutes
- Quick ADC check of panel voltages
- Enable converters if power available

## Notes

1. All capacitors should be X7R or X5R ceramic for stability
2. R_SENSE power rating critical: 1W minimum for 1A operation
3. Gate resistors (10Ω) provide damping and limit gate current
4. Voltage divider (1MΩ/470kΩ) draws only 4.1µA @ 6V
5. Dead-time can be implemented in hardware (timer) or software
6. P-channel inverted logic: PWM LOW = MOSFET ON
7. Bootstrap not needed due to P-channel high-side configuration
