#pragma once
#ifndef DAISY_DMA_PWM_H
#define DAISY_DMA_PWM_H

#ifdef PLATFORM_HARDWARE

#include "DaisyInclude.h"
#include "DigitalSignalProcessing/ExtendedDataTypes.h"

// PWM for pins that have no timer channel.
// TIM7 fires DMA2_Stream7 STEP_COUNT times per PWM period, and the DMA copies a pattern
// from a buffer into the port's BSRR register. No CPU time and no jitter.
// BSRR writes are atomic, so other pins on the same port are not affected.
// All pins of one instance must be on the same GPIO port, and only one instance can exist,
// because it owns TIM7, DMA2_Stream7 and a static buffer.
class DaisyDMAPWM
{
public:
	DaisyDMAPWM(void);

	// Returns false if the pin is on a different port than the pins already added
	bool AddPin(daisy::Pin Pin);

	void RemovePin(daisy::Pin Pin);

	bool HasPin(daisy::Pin Pin) const;

	// Value is the duty cycle, 0 to 1
	void Write(daisy::Pin Pin, cc_ratio_t Value);

	uint32_t GetActualFrequency(void) const
	{
		return m_ActualFrequency;
	}

private:
	void Initialize(void);

	void UpdateBuffer(void);

private:
	daisy::GPIOPort m_Port;
	uint16_t m_PinMask;
	uint8_t m_Steps[16];
	uint32_t m_ActualFrequency;
	DMA_HandleTypeDef m_DMA;
};

#endif

#endif
