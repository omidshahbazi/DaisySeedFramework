#ifdef PLATFORM_HARDWARE

#include "DaisySeedFramework/DaisyDMAPWM.h"
#include <util/hal_map.h>
#include <DigitalSignalProcessing/Math.h>
#include <DigitalSignalProcessing/Debug.h>

// 72 kHz aliases to about 24 kHz at both 48 kHz and 96 kHz sample rates, so any leakage
// into the ADC stays outside the audio band
static constexpr uint32_t FREQUENCY = 72'000;
static constexpr uint8_t STEP_COUNT = 32;

// Must be in non-cacheable SRAM1, otherwise the DMA reads stale data
static uint32_t g_DMAPWMBuffer[STEP_COUNT] DMA_BUFFER_MEM_SECTION;

DaisyDMAPWM::DaisyDMAPWM(void)
	: m_Port(daisy::PORTX),
	m_PinMask(0),
	m_Steps{},
	m_ActualFrequency(0),
	m_DMA{}
{}

bool DaisyDMAPWM::AddPin(daisy::Pin Pin)
{
	ASSERT(Pin.IsValid(), "Invalid pin");

	if (m_PinMask != 0 && Pin.port != m_Port)
		return false;

	m_Port = Pin.port;
	m_PinMask |= (1 << Pin.pin);
	m_Steps[Pin.pin] = 0;

	Initialize();

	UpdateBuffer();

	return true;
}

void DaisyDMAPWM::RemovePin(daisy::Pin Pin)
{
	if (!HasPin(Pin))
		return;

	m_PinMask &= ~(1 << Pin.pin);

	UpdateBuffer();

	// Leave the pin low, the caller reconfigures it
	daisy::GetHALPort(Pin)->BSRR = (daisy::GetHALPin(Pin) << 16);
}

bool DaisyDMAPWM::HasPin(daisy::Pin Pin) const
{
	return (Pin.IsValid() && Pin.port == m_Port && (m_PinMask & (1 << Pin.pin)) != 0);
}

void DaisyDMAPWM::Write(daisy::Pin Pin, cc_ratio_t Value)
{
	if (!HasPin(Pin))
		return;

	const uint8_t steps = (uint8_t)(Math::Clamp01(Value) * STEP_COUNT + 0.5F);
	if (m_Steps[Pin.pin] == steps)
		return;

	m_Steps[Pin.pin] = steps;

	UpdateBuffer();
}

void DaisyDMAPWM::Initialize(void)
{
	static bool isInitialized = false;
	if (isInitialized)
		return;
	isInitialized = true;

	for (uint8_t i = 0; i < STEP_COUNT; ++i)
		g_DMAPWMBuffer[i] = 0;

	__HAL_RCC_DMA2_CLK_ENABLE();

	m_DMA.Instance = DMA2_Stream7;
	m_DMA.Init.Request = DMA_REQUEST_TIM7_UP;
	m_DMA.Init.Direction = DMA_MEMORY_TO_PERIPH;
	m_DMA.Init.PeriphInc = DMA_PINC_DISABLE;
	m_DMA.Init.MemInc = DMA_MINC_ENABLE;
	m_DMA.Init.PeriphDataAlignment = DMA_PDATAALIGN_WORD;
	m_DMA.Init.MemDataAlignment = DMA_MDATAALIGN_WORD;
	m_DMA.Init.Mode = DMA_CIRCULAR;
	// Low, so the display SPI DMA on the same controller keeps priority
	m_DMA.Init.Priority = DMA_PRIORITY_LOW;
	m_DMA.Init.FIFOMode = DMA_FIFOMODE_DISABLE;

	bool result = (HAL_DMA_Init(&m_DMA) == HAL_OK);
	ASSERT(result, "DMAPWM DMA initialization failed");

	GPIO_TypeDef* port = daisy::GetHALPort(daisy::Pin(m_Port, 0));
	result = (HAL_DMA_Start(&m_DMA, (uint32_t)g_DMAPWMBuffer, (uint32_t)&port->BSRR, STEP_COUNT) == HAL_OK);
	ASSERT(result, "DMAPWM DMA start failed");

	// TIM7 runs at 2x PCLK1, same as libDaisy's TimerHandle assumes
	const uint32_t timerClock = daisy::System::GetPClk1Freq() * 2;
	const uint32_t stepRate = FREQUENCY * STEP_COUNT;
	const uint32_t period = (timerClock + (stepRate / 2)) / stepRate;

	m_ActualFrequency = timerClock / (period * STEP_COUNT);

	__HAL_RCC_TIM7_CLK_ENABLE();

	TIM7->CR1 = 0;
	TIM7->DIER = 0;
	TIM7->PSC = 0;
	TIM7->ARR = period - 1;
	TIM7->CNT = 0;
	TIM7->EGR = TIM_EGR_UG;
	TIM7->SR = 0;
	TIM7->DIER = TIM_DIER_UDE;
	TIM7->CR1 = TIM_CR1_ARPE | TIM_CR1_CEN;
}

void DaisyDMAPWM::UpdateBuffer(void)
{
	uint32_t buffer[STEP_COUNT] = {};

	for (uint8_t pin = 0; pin < 16; ++pin)
	{
		if ((m_PinMask & (1 << pin)) == 0)
			continue;

		const uint32_t set = (1 << pin);
		const uint32_t reset = (set << 16);
		const uint8_t steps = m_Steps[pin];

		if (steps == 0)
			buffer[0] |= reset;
		else
		{
			buffer[0] |= set;

			if (steps < STEP_COUNT)
				buffer[steps] |= reset;
		}
	}

	// A period that is being read while this runs mixes old and new values once, which is harmless
	for (uint8_t i = 0; i < STEP_COUNT; ++i)
		g_DMAPWMBuffer[i] = buffer[i];
}

#endif
