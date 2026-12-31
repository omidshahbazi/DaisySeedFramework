#pragma once
#ifndef BITMAP_H
#define BITMAP_H

#include <DigitalSignalProcessing/DataTypes.h>

struct Bitmap
{
public:
	typedef uint64_t DataType;

public:
	uint8_t Width;
	uint8_t Height;
	const DataType* const Data; // The layers are one after another, from back to front
	uint8_t LayerCount;
	uint8_t BitsPerPixel; // Of each layer
};

#endif