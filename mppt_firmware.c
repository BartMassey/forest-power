/**
 * Four-Channel Solar MPPT Buck Converter Firmware
 * 
 * Target: STM32L072 or similar low-power MCU
 * Compiler: ARM GCC with STM32 HAL
 * 
 * Features:
 * - 4 independent MPPT channels with P&O algorithm
 * - Dual PWM per channel (complementary outputs with dead-time)
 * - Low-power deep sleep with periodic wake
 * - Battery voltage monitoring and protection
 * - NiMH battery charging management
 */

#include "stm32l0xx_hal.h"
#include <math.h>
#include <stdbool.h>

/* Configuration Constants */
#define NUM_CHANNELS 4
#define PWM_FREQUENCY 100000  // 100 kHz
#define PWM_PERIOD 319        // For 32MHz timer clock: 32MHz/100kHz - 1
#define MPPT_UPDATE_RATE_MS 50  // 20 Hz update rate
#define DEAD_TIME_TICKS 3     // ~94ns dead-time @ 32MHz clock
#define DUTY_CYCLE_MIN 0.10f
#define DUTY_CYCLE_MAX 0.90f
#define DUTY_STEP 0.01f       // 1% step size for P&O

/* ADC Configuration */
#define ADC_RESOLUTION 4095.0f  // 12-bit
#define ADC_VREF 3.3f           // Volts

/* Voltage Dividers */
#define PANEL_VOLTAGE_SCALE 3.125f  // 1MΩ/470kΩ divider = 1/0.32
#define BATTERY_VOLTAGE_SCALE 3.125f

/* Current Sensing */
#define INA180_GAIN 20.0f
#define R_SENSE 0.05f  // Ohms
#define CURRENT_SCALE (1.0f / (INA180_GAIN * R_SENSE))  // Amps per volt

/* Battery Management */
#define BATTERY_VOLTAGE_FLOAT 4.2f   // Volts - 3x 1.4V NiMH
#define BATTERY_VOLTAGE_CHARGE 4.5f  // Volts - fast charge limit
#define BATTERY_VOLTAGE_MIN 3.0f     // Volts - deep discharge cutoff
#define BATTERY_VOLTAGE_NORMAL 3.6f  // Volts - normal operation threshold

/* Power Thresholds */
#define MIN_PANEL_VOLTAGE 3.8f  // Minimum viable panel voltage
#define MIN_POWER_TO_CHARGE 0.2f  // Watts - 200mW minimum
#define POWER_NOISE_THRESHOLD 0.01f  // 1% noise threshold

/* Channel Configuration Structure */
typedef struct {
    // Hardware mapping
    TIM_HandleTypeDef *timer;
    uint32_t pwm_channel_high;  // For P-channel (inverted)
    uint32_t pwm_channel_low;   // For N-channel (normal)
    uint8_t adc_channel_voltage;
    uint8_t adc_channel_current;
    
    // MPPT state
    float duty_cycle;
    float prev_voltage;
    float prev_power;
    
    // Measurements
    float voltage;
    float current;
    float power;
    
    // Status
    bool enabled;
} mppt_channel_t;

/* Global Variables */
static mppt_channel_t channels[NUM_CHANNELS];
static ADC_HandleTypeDef hadc1;
static TIM_HandleTypeDef htim2;
static TIM_HandleTypeDef htim3;
static RTC_HandleTypeDef hrtc;

static float battery_voltage = 0.0f;
static bool system_charging = false;

/* System State */
typedef enum {
    STATE_DEEP_SLEEP,
    STATE_LOW_BATTERY,
    STATE_CHARGING,
    STATE_NORMAL
} system_state_t;

static system_state_t system_state = STATE_NORMAL;

/* Function Prototypes */
void SystemClock_Config(void);
void GPIO_Init(void);
void ADC_Init(void);
void TIM_PWM_Init(void);
void RTC_Init(void);
void MPPT_Init(void);

void MPPT_UpdateChannel(mppt_channel_t *ch);
void MPPT_SetDutyCycle(mppt_channel_t *ch, float duty);
float MPPT_ReadPanelVoltage(mppt_channel_t *ch);
float MPPT_ReadPanelCurrent(mppt_channel_t *ch);
float MPPT_ReadBatteryVoltage(void);
uint16_t ADC_ReadChannel(uint8_t channel);

void System_EnterDeepSleep(void);
void System_WakeCheck(void);
void Battery_Management(void);

/* Main Function */
int main(void) {
    // Initialize HAL
    HAL_Init();
    SystemClock_Config();
    
    // Initialize peripherals
    GPIO_Init();
    ADC_Init();
    TIM_PWM_Init();
    RTC_Init();
    MPPT_Init();
    
    // Initial battery check
    battery_voltage = MPPT_ReadBatteryVoltage();
    Battery_Management();
    
    uint32_t last_mppt_update = 0;
    
    while (1) {
        uint32_t now = HAL_GetTick();
        
        // Battery management check every loop
        battery_voltage = MPPT_ReadBatteryVoltage();
        Battery_Management();
        
        // MPPT update at configured rate
        if (now - last_mppt_update >= MPPT_UPDATE_RATE_MS) {
            if (system_state == STATE_CHARGING || system_state == STATE_NORMAL) {
                // Update all enabled channels
                for (int i = 0; i < NUM_CHANNELS; i++) {
                    if (channels[i].enabled) {
                        MPPT_UpdateChannel(&channels[i]);
                    }
                }
            }
            last_mppt_update = now;
        }
        
        // Enter sleep if appropriate
        if (system_state == STATE_DEEP_SLEEP) {
            System_EnterDeepSleep();
            // After wake, check if we should charge
            System_WakeCheck();
        }
        
        // Low power sleep between MPPT updates
        if (system_state != STATE_DEEP_SLEEP) {
            uint32_t sleep_time = MPPT_UPDATE_RATE_MS - (HAL_GetTick() - last_mppt_update);
            if (sleep_time > 0 && sleep_time < MPPT_UPDATE_RATE_MS) {
                HAL_Delay(sleep_time);
            }
        }
    }
}

/* MPPT Initialization */
void MPPT_Init(void) {
    // Channel 0 - TIM2 CH1/CH2
    channels[0].timer = &htim2;
    channels[0].pwm_channel_high = TIM_CHANNEL_1;
    channels[0].pwm_channel_low = TIM_CHANNEL_2;
    channels[0].adc_channel_voltage = 0;
    channels[0].adc_channel_current = 1;
    channels[0].duty_cycle = 0.5f;
    channels[0].enabled = true;
    
    // Channel 1 - TIM2 CH3/CH4
    channels[1].timer = &htim2;
    channels[1].pwm_channel_high = TIM_CHANNEL_3;
    channels[1].pwm_channel_low = TIM_CHANNEL_4;
    channels[1].adc_channel_voltage = 2;
    channels[1].adc_channel_current = 3;
    channels[1].duty_cycle = 0.5f;
    channels[1].enabled = true;
    
    // Channel 2 - TIM3 CH1/CH2
    channels[2].timer = &htim3;
    channels[2].pwm_channel_high = TIM_CHANNEL_1;
    channels[2].pwm_channel_low = TIM_CHANNEL_2;
    channels[2].adc_channel_voltage = 4;
    channels[2].adc_channel_current = 5;
    channels[2].duty_cycle = 0.5f;
    channels[2].enabled = true;
    
    // Channel 3 - TIM3 CH3/CH4
    channels[3].timer = &htim3;
    channels[3].pwm_channel_high = TIM_CHANNEL_3;
    channels[3].pwm_channel_low = TIM_CHANNEL_4;
    channels[3].adc_channel_voltage = 6;
    channels[3].adc_channel_current = 7;
    channels[3].duty_cycle = 0.5f;
    channels[3].enabled = true;
    
    // Start PWM on all channels
    for (int i = 0; i < NUM_CHANNELS; i++) {
        MPPT_SetDutyCycle(&channels[i], 0.5f);
        HAL_TIM_PWM_Start(channels[i].timer, channels[i].pwm_channel_high);
        HAL_TIM_PWM_Start(channels[i].timer, channels[i].pwm_channel_low);
    }
}

/* Perturb and Observe MPPT Algorithm */
void MPPT_UpdateChannel(mppt_channel_t *ch) {
    // Read current operating point
    ch->voltage = MPPT_ReadPanelVoltage(ch);
    ch->current = MPPT_ReadPanelCurrent(ch);
    ch->power = ch->voltage * ch->current;
    
    // Calculate deltas
    float dP = ch->power - ch->prev_power;
    float dV = ch->voltage - ch->prev_voltage;
    
    // Check if change is above noise threshold
    if (fabsf(dP) > POWER_NOISE_THRESHOLD * ch->prev_power) {
        // P&O algorithm
        if ((dP > 0 && dV > 0) || (dP < 0 && dV < 0)) {
            // Power and voltage changed in same direction
            // Continue in same direction (decrease duty)
            ch->duty_cycle -= DUTY_STEP;
        } else {
            // Power and voltage changed in opposite directions
            // Reverse direction (increase duty)
            ch->duty_cycle += DUTY_STEP;
        }
        
        // Apply new duty cycle
        MPPT_SetDutyCycle(ch, ch->duty_cycle);
    }
    
    // Store for next iteration
    ch->prev_voltage = ch->voltage;
    ch->prev_power = ch->power;
}

/* Set PWM Duty Cycle with Dead-Time */
void MPPT_SetDutyCycle(mppt_channel_t *ch, float duty) {
    // Clamp duty cycle
    if (duty > DUTY_CYCLE_MAX) duty = DUTY_CYCLE_MAX;
    if (duty < DUTY_CYCLE_MIN) duty = DUTY_CYCLE_MIN;
    
    ch->duty_cycle = duty;
    
    // Calculate pulse widths with dead-time
    uint16_t pulse_high = (uint16_t)(duty * PWM_PERIOD);
    uint16_t pulse_low = pulse_high - DEAD_TIME_TICKS;
    
    // Ensure dead-time doesn't cause negative pulse
    if (pulse_low < DEAD_TIME_TICKS) {
        pulse_low = DEAD_TIME_TICKS;
    }
    
    // Set PWM compare values
    // High-side (P-channel) is INVERTED: LOW = ON
    __HAL_TIM_SET_COMPARE(ch->timer, ch->pwm_channel_high, PWM_PERIOD - pulse_high);
    
    // Low-side (N-channel) is NORMAL: HIGH = ON
    __HAL_TIM_SET_COMPARE(ch->timer, ch->pwm_channel_low, pulse_low);
}

/* Read Panel Voltage */
float MPPT_ReadPanelVoltage(mppt_channel_t *ch) {
    uint16_t adc = ADC_ReadChannel(ch->adc_channel_voltage);
    float v_adc = (adc / ADC_RESOLUTION) * ADC_VREF;
    return v_adc * PANEL_VOLTAGE_SCALE;
}

/* Read Panel Current */
float MPPT_ReadPanelCurrent(mppt_channel_t *ch) {
    uint16_t adc = ADC_ReadChannel(ch->adc_channel_current);
    float v_adc = (adc / ADC_RESOLUTION) * ADC_VREF;
    return v_adc * CURRENT_SCALE;
}

/* Read Battery Voltage */
float MPPT_ReadBatteryVoltage(void) {
    uint16_t adc = ADC_ReadChannel(8);  // Battery on ADC channel 8
    float v_adc = (adc / ADC_RESOLUTION) * ADC_VREF;
    return v_adc * BATTERY_VOLTAGE_SCALE;
}

/* ADC Read Single Channel */
uint16_t ADC_ReadChannel(uint8_t channel) {
    ADC_ChannelConfTypeDef sConfig = {0};
    sConfig.Channel = channel;
    sConfig.Rank = ADC_RANK_CHANNEL_NUMBER;
    sConfig.SamplingTime = ADC_SAMPLETIME_79CYCLES_5;
    HAL_ADC_ConfigChannel(&hadc1, &sConfig);
    
    HAL_ADC_Start(&hadc1);
    HAL_ADC_PollForConversion(&hadc1, 10);
    uint16_t value = HAL_ADC_GetValue(&hadc1);
    HAL_ADC_Stop(&hadc1);
    
    return value;
}

/* Battery Management State Machine */
void Battery_Management(void) {
    if (battery_voltage > BATTERY_VOLTAGE_NORMAL) {
        // Normal operation - all channels enabled
        system_state = STATE_NORMAL;
        for (int i = 0; i < NUM_CHANNELS; i++) {
            channels[i].enabled = true;
        }
        system_charging = true;
        
    } else if (battery_voltage > BATTERY_VOLTAGE_MIN) {
        // Low battery - charging only, no loads
        system_state = STATE_CHARGING;
        for (int i = 0; i < NUM_CHANNELS; i++) {
            channels[i].enabled = true;
        }
        system_charging = true;
        // TODO: Disable sensors and LoRa here
        
    } else {
        // Critical - enter deep sleep
        system_state = STATE_DEEP_SLEEP;
        for (int i = 0; i < NUM_CHANNELS; i++) {
            channels[i].enabled = false;
            // Stop PWM
            HAL_TIM_PWM_Stop(channels[i].timer, channels[i].pwm_channel_high);
            HAL_TIM_PWM_Stop(channels[i].timer, channels[i].pwm_channel_low);
        }
        system_charging = false;
    }
}

/* Deep Sleep Entry */
void System_EnterDeepSleep(void) {
    // Configure RTC wake alarm (30 minutes)
    RTC_AlarmTypeDef sAlarm = {0};
    sAlarm.AlarmTime.Minutes = 30;
    sAlarm.Alarm = RTC_ALARM_A;
    HAL_RTC_SetAlarm_IT(&hrtc, &sAlarm, RTC_FORMAT_BIN);
    
    // Enter STOP mode
    HAL_PWR_EnterSTOPMode(PWR_LOWPOWERREGULATOR_ON, PWR_STOPENTRY_WFI);
    
    // After wake, reconfigure clocks
    SystemClock_Config();
}

/* Wake Check After Deep Sleep */
void System_WakeCheck(void) {
    // Quick check: any panel with good voltage?
    bool power_available = false;
    
    for (int i = 0; i < NUM_CHANNELS; i++) {
        float v = MPPT_ReadPanelVoltage(&channels[i]);
        if (v > MIN_PANEL_VOLTAGE) {
            power_available = true;
            break;
        }
    }
    
    // Check battery voltage
    battery_voltage = MPPT_ReadBatteryVoltage();
    
    if (power_available && battery_voltage < BATTERY_VOLTAGE_CHARGE) {
        // Sun available and battery needs charging
        system_state = STATE_CHARGING;
        
        // Re-enable PWM
        for (int i = 0; i < NUM_CHANNELS; i++) {
            channels[i].enabled = true;
            MPPT_SetDutyCycle(&channels[i], 0.5f);
            HAL_TIM_PWM_Start(channels[i].timer, channels[i].pwm_channel_high);
            HAL_TIM_PWM_Start(channels[i].timer, channels[i].pwm_channel_low);
        }
    } else if (battery_voltage > BATTERY_VOLTAGE_NORMAL) {
        // Battery recovered
        system_state = STATE_NORMAL;
    }
    // Otherwise stay in deep sleep
}

/* Timer PWM Initialization */
void TIM_PWM_Init(void) {
    TIM_OC_InitTypeDef sConfigOC = {0};
    
    // TIM2 configuration (Channels 0 and 1)
    htim2.Instance = TIM2;
    htim2.Init.Prescaler = 0;
    htim2.Init.CounterMode = TIM_COUNTERMODE_UP;
    htim2.Init.Period = PWM_PERIOD;
    htim2.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    HAL_TIM_PWM_Init(&htim2);
    
    // Configure all 4 channels for TIM2
    sConfigOC.OCMode = TIM_OCMODE_PWM1;
    sConfigOC.Pulse = PWM_PERIOD / 2;  // 50% initial duty
    sConfigOC.OCPolarity = TIM_OCPOLARITY_LOW;  // Inverted for P-channel
    sConfigOC.OCFastMode = TIM_OCFAST_DISABLE;
    HAL_TIM_PWM_ConfigChannel(&htim2, &sConfigOC, TIM_CHANNEL_1);
    
    sConfigOC.OCPolarity = TIM_OCPOLARITY_HIGH;  // Normal for N-channel
    HAL_TIM_PWM_ConfigChannel(&htim2, &sConfigOC, TIM_CHANNEL_2);
    
    sConfigOC.OCPolarity = TIM_OCPOLARITY_LOW;
    HAL_TIM_PWM_ConfigChannel(&htim2, &sConfigOC, TIM_CHANNEL_3);
    
    sConfigOC.OCPolarity = TIM_OCPOLARITY_HIGH;
    HAL_TIM_PWM_ConfigChannel(&htim2, &sConfigOC, TIM_CHANNEL_4);
    
    // TIM3 configuration (Channels 2 and 3)
    htim3.Instance = TIM3;
    htim3.Init.Prescaler = 0;
    htim3.Init.CounterMode = TIM_COUNTERMODE_UP;
    htim3.Init.Period = PWM_PERIOD;
    htim3.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    HAL_TIM_PWM_Init(&htim3);
    
    // Configure TIM3 channels similarly
    sConfigOC.OCPolarity = TIM_OCPOLARITY_LOW;
    HAL_TIM_PWM_ConfigChannel(&htim3, &sConfigOC, TIM_CHANNEL_1);
    
    sConfigOC.OCPolarity = TIM_OCPOLARITY_HIGH;
    HAL_TIM_PWM_ConfigChannel(&htim3, &sConfigOC, TIM_CHANNEL_2);
    
    sConfigOC.OCPolarity = TIM_OCPOLARITY_LOW;
    HAL_TIM_PWM_ConfigChannel(&htim3, &sConfigOC, TIM_CHANNEL_3);
    
    sConfigOC.OCPolarity = TIM_OCPOLARITY_HIGH;
    HAL_TIM_PWM_ConfigChannel(&htim3, &sConfigOC, TIM_CHANNEL_4);
}

/* ADC Initialization */
void ADC_Init(void) {
    hadc1.Instance = ADC1;
    hadc1.Init.OversamplingMode = DISABLE;
    hadc1.Init.ClockPrescaler = ADC_CLOCK_SYNC_PCLK_DIV2;
    hadc1.Init.Resolution = ADC_RESOLUTION_12B;
    hadc1.Init.SamplingTime = ADC_SAMPLETIME_79CYCLES_5;
    hadc1.Init.ScanConvMode = ADC_SCAN_DIRECTION_FORWARD;
    hadc1.Init.DataAlign = ADC_DATAALIGN_RIGHT;
    hadc1.Init.ContinuousConvMode = DISABLE;
    hadc1.Init.DiscontinuousConvMode = DISABLE;
    hadc1.Init.ExternalTrigConvEdge = ADC_EXTERNALTRIGCONVEDGE_NONE;
    hadc1.Init.DMAContinuousRequests = DISABLE;
    hadc1.Init.EOCSelection = ADC_EOC_SINGLE_CONV;
    hadc1.Init.Overrun = ADC_OVR_DATA_PRESERVED;
    hadc1.Init.LowPowerAutoWait = DISABLE;
    hadc1.Init.LowPowerFrequencyMode = DISABLE;
    hadc1.Init.LowPowerAutoPowerOff = DISABLE;
    HAL_ADC_Init(&hadc1);
}

/* GPIO Initialization (placeholder - implement pin configuration) */
void GPIO_Init(void) {
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    
    // Configure GPIO pins for PWM outputs (alternate function)
    // Configure GPIO pins for ADC inputs (analog mode)
    // TODO: Implement specific pin configurations
}

/* RTC Initialization */
void RTC_Init(void) {
    hrtc.Instance = RTC;
    hrtc.Init.HourFormat = RTC_HOURFORMAT_24;
    hrtc.Init.AsynchPrediv = 127;
    hrtc.Init.SynchPrediv = 255;
    hrtc.Init.OutPut = RTC_OUTPUT_DISABLE;
    hrtc.Init.OutPutRemap = RTC_OUTPUT_REMAP_NONE;
    hrtc.Init.OutPutPolarity = RTC_OUTPUT_POLARITY_HIGH;
    hrtc.Init.OutPutType = RTC_OUTPUT_TYPE_OPENDRAIN;
    HAL_RTC_Init(&hrtc);
}

/* System Clock Configuration */
void SystemClock_Config(void) {
    RCC_OscInitTypeDef RCC_OscInitStruct = {0};
    RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};
    
    // Configure HSI
    RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
    RCC_OscInitStruct.HSIState = RCC_HSI_ON;
    RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
    RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
    RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSI;
    RCC_OscInitStruct.PLL.PLLMUL = RCC_PLLMUL_4;
    RCC_OscInitStruct.PLL.PLLDIV = RCC_PLLDIV_2;
    HAL_RCC_OscConfig(&RCC_OscInitStruct);
    
    // Configure system clock
    RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK |
                                  RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
    RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
    RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
    RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;
    HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_1);
}
