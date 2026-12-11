#pragma once
#ifndef DAISY_TIMER_PWM_H
#define DAISY_TIMER_PWM_H

#ifdef PLATFORM_HARDWARE

#include "DaisyInclude.h"
#include "DigitalSignalProcessing/ExtendedDataTypes.h"

// Hardware PWM on TIM3, TIM4 and TIM5 channels.
// Pins without a free timer channel are rejected by AddPin, use DaisyDMAPWM for those.
class DaisyTimerPWM
{
private:
	static constexpr uint8_t TIMER_COUNT = 3;
	static constexpr uint8_t CHANNEL_COUNT = 4;

public:
	DaisyTimerPWM(void);

	// Returns false if the pin has no timer channel or its channel is already used
	bool AddPin(daisy::Pin Pin);

	void RemovePin(daisy::Pin Pin);

	bool HasPin(daisy::Pin Pin) const;

	// Value is the duty cycle, 0 to 1
	void Write(daisy::Pin Pin, cc_ratio_t Value);

private:
	void InitializeTimer(uint8_t Timer);

	bool FindSlot(daisy::Pin Pin, uint8_t& Timer, uint8_t& Channel) const;

private:
	bool m_TimerInitialized[TIMER_COUNT];
	daisy::Pin m_ChannelPins[TIMER_COUNT][CHANNEL_COUNT];
	uint32_t m_Period[TIMER_COUNT];
};

#endif

#endif
