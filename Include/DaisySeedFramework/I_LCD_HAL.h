#pragma once
#ifndef I_LCD_HAL_H
#define I_LCD_HAL_H

#include "Point.h"
#include <DigitalSignalProcessing/ExtendedDataTypes.h>
#include <DigitalSignalProcessing/Color.h>

class I_LCD_HAL
{
public:
	enum class Orientations
	{
		UpRight = 0,
		UpsideDown,
		ToRight,
		ToLeft
	};

public:
	virtual void Update(bool Force = false) = 0;

	virtual void SetTargetFrameRate(puint8_t Value) = 0;
	virtual uint8_t GetTargetFrameRate(void) const = 0;

	virtual void Clear(Color Color) = 0;

	virtual void DrawPixel(Point Position, Color Color) = 0;

	virtual void DrawFilledRectangle(Point Position, uint16_t Width, uint16_t Height, Color Color)
	{
		for (uint32_t j = 0; j < Height; ++j)
			for (uint32_t i = 0; i < Width; ++i)
				DrawPixel({ Position.X + i, Position.Y + j }, Color);
	}

	virtual const Point& GetDimension(void) const = 0;
};

class Null_LCD_HAL : public I_LCD_HAL
{
public:
	void Update(bool Force = false) override
	{}

	void SetTargetFrameRate(puint8_t Value) override
	{}
	uint8_t GetTargetFrameRate(void) const override
	{
		return 0;
	}

	void Clear(Color Color) override
	{}

	void DrawPixel(Point Position, Color Color) override
	{}

	const Point& GetDimension(void) const override
	{
		static Point dim = {};

		return dim;
	}
};

#endif