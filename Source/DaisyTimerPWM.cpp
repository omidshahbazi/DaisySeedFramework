#ifdef PLATFORM_HARDWARE

#include "DaisySeedFramework/DaisyTimerPWM.h"
#include <DigitalSignalProcessing/Math.h>
#include <util/hal_map.h>

// Same as DMAPWM, aliases to about 24 kHz at 48 kHz and 96 kHz sample rates
static constexpr uint32_t FREQUENCY = 72000;

struct TimerPWMMapping
{
public:
	daisy::Pin Pin;
	uint8_t Timer;	 // 0: TIM3, 1: TIM4, 2: TIM5
	uint8_t Channel; // 0 to 3
};

// Daisy Seed pins that can reach a TIM3, TIM4 or TIM5 channel on AF2
static constexpr TimerPWMMapping g_TimerPWMMappings[] =
	{
		{ daisy::seed::D19, 0, 0 }, // PA6
		{ daisy::seed::D9, 0, 0 },	// PB4
		{ daisy::seed::D18, 0, 1 }, // PA7
		{ daisy::seed::D10, 0, 1 }, // PB5
		{ daisy::seed::D4, 0, 2 },	// PC8
		{ daisy::seed::D17, 0, 3 }, // PB1
		{ daisy::seed::D3, 0, 3 },	// PC9

		{ daisy::seed::D13, 1, 0 }, // PB6
		{ daisy::seed::D14, 1, 1 }, // PB7
		{ daisy::seed::D11, 1, 2 }, // PB8
		{ daisy::seed::D12, 1, 3 }, // PB9

		{ daisy::seed::D25, 2, 0 }, // PA0
		{ daisy::seed::D24, 2, 1 }, // PA1
		{ daisy::seed::D28, 2, 2 }, // PA2
		{ daisy::seed::D16, 2, 3 }, // PA3
};

static TIM_TypeDef* GetTimer(uint8_t Timer)
{
	switch (Timer)
	{
	case 0:
		return TIM3;
	case 1:
		return TIM4;
	default:
		return TIM5;
	}
}

static volatile uint32_t* GetCompareRegister(TIM_TypeDef* Timer, uint8_t Channel)
{
	// CCR1 to CCR4 are consecutive
	return (&Timer->CCR1 + Channel);
}

DaisyTimerPWM::DaisyTimerPWM(void)
	: m_TimerInitialized{},
	m_ChannelPins{},
	m_Period{}
{}

bool DaisyTimerPWM::AddPin(daisy::Pin Pin)
{
	if (HasPin(Pin))
		return true;

	for (const TimerPWMMapping& mapping : g_TimerPWMMappings)
	{
		if (mapping.Pin != Pin)
			continue;

		if (m_ChannelPins[mapping.Timer][mapping.Channel].IsValid())
			return false;

		if (!m_TimerInitialized[mapping.Timer])
			InitializeTimer(mapping.Timer);

		TIM_TypeDef* timer = GetTimer(mapping.Timer);

		*GetCompareRegister(timer, mapping.Channel) = 0;

		// PWM mode 1 (OCxM = 0110) with compare preload, so a new duty starts on the next period
		volatile uint32_t* ccmr = (mapping.Channel < 2 ? &timer->CCMR1 : &timer->CCMR2);
		const uint8_t shift = (mapping.Channel % 2) * 8;
		*ccmr = (*ccmr & ~(0xFFU << shift)) | ((TIM_CCMR1_OC1M_1 | TIM_CCMR1_OC1M_2 | TIM_CCMR1_OC1PE) << shift);

		timer->CCER |= (TIM_CCER_CC1E << (mapping.Channel * 4));

		GPIO_InitTypeDef gpioInit = {};
		gpioInit.Pin = daisy::GetHALPin(Pin);
		gpioInit.Mode = GPIO_MODE_AF_PP;
		gpioInit.Pull = GPIO_NOPULL;
		// Slow edges, less noise on the ground
		gpioInit.Speed = GPIO_SPEED_FREQ_LOW;
		gpioInit.Alternate = (mapping.Timer == 0 ? GPIO_AF2_TIM3 : (mapping.Timer == 1 ? GPIO_AF2_TIM4 : GPIO_AF2_TIM5));
		HAL_GPIO_Init(daisy::GetHALPort(Pin), &gpioInit);

		m_ChannelPins[mapping.Timer][mapping.Channel] = Pin;

		return true;
	}

	return false;
}

void DaisyTimerPWM::RemovePin(daisy::Pin Pin)
{
	uint8_t timerIndex;
	uint8_t channel;
	if (!FindSlot(Pin, timerIndex, channel))
		return;

	TIM_TypeDef* timer = GetTimer(timerIndex);

	timer->CCER &= ~(TIM_CCER_CC1E << (channel * 4));
	*GetCompareRegister(timer, channel) = 0;

	m_ChannelPins[timerIndex][channel] = daisy::Pin();
}

bool DaisyTimerPWM::HasPin(daisy::Pin Pin) const
{
	uint8_t timer;
	uint8_t channel;
	return FindSlot(Pin, timer, channel);
}

void DaisyTimerPWM::Write(daisy::Pin Pin, cc_ratio_t Value)
{
	uint8_t timer;
	uint8_t channel;
	if (!FindSlot(Pin, timer, channel))
		return;

	// In PWM mode 1 the output is high while CNT < CCR, so CCR = period means 100%
	*GetCompareRegister(GetTimer(timer), channel) = (uint32_t)(Value * m_Period[timer] + 0.5F);
}

void DaisyTimerPWM::InitializeTimer(uint8_t Timer)
{
	switch (Timer)
	{
	case 0:
		__HAL_RCC_TIM3_CLK_ENABLE();
		break;
	case 1:
		__HAL_RCC_TIM4_CLK_ENABLE();
		break;
	default:
		__HAL_RCC_TIM5_CLK_ENABLE();
		break;
	}

	// Timers run at 2x PCLK1, same as libDaisy's TimerHandle assumes
	const uint32_t timerClock = daisy::System::GetPClk1Freq() * 2;
	const uint32_t period = (timerClock + (FREQUENCY / 2)) / FREQUENCY;

	TIM_TypeDef* timer = GetTimer(Timer);
	timer->CR1 = 0;
	timer->CCER = 0;
	timer->CCMR1 = 0;
	timer->CCMR2 = 0;
	timer->PSC = 0;
	timer->ARR = period - 1;
	timer->CNT = 0;
	timer->EGR = TIM_EGR_UG;
	timer->SR = 0;
	timer->CR1 = TIM_CR1_ARPE | TIM_CR1_CEN;

	m_Period[Timer] = period;
	m_TimerInitialized[Timer] = true;
}

bool DaisyTimerPWM::FindSlot(daisy::Pin Pin, uint8_t& Timer, uint8_t& Channel) const
{
	if (!Pin.IsValid())
		return false;

	for (uint8_t i = 0; i < TIMER_COUNT; ++i)
		for (uint8_t j = 0; j < CHANNEL_COUNT; ++j)
			if (m_ChannelPins[i][j] == Pin)
			{
				Timer = i;
				Channel = j;

				return true;
			}

	return false;
}

#endif
