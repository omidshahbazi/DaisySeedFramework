#pragma once
#ifndef BITMAP_H
#define BITMAP_H

#include <DigitalSignalProcessing/ExtendedDataTypes.h>

struct Bitmap
{
public:
	static constexpr uint8_t MaxLayerCount = 2;

public:
	typedef uint64_t DataType;

public:
	uint8_t Width;
	uint8_t Height;
	const DataType* const Data; // The layers are one after another, from back to front
	cc_uint8_t<1, MaxLayerCount> LayerCount;
	uint8_t BitsPerPixel; // Of each layer
};

#endif