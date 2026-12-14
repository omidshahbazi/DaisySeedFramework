#ifdef PLATFORM_HARDWARE

#include "DaisySeedFramework/ILI9341_HAL.h"
#include "DaisySeedFramework/DaisySeedHAL.h"
#include <DigitalSignalProcessing/Math.h>
#include <DigitalSignalProcessing/Debug.h>
#include <DigitalSignalProcessing/Memory.h>

ILI9341_HAL::ILI9341_HAL(IHAL* HAL, GPIOPins SCLK, GPIOPins MOSI, GPIOPins NSS, GPIOPins DC, GPIOPins RST, Orientations Orientation, Point PixelSize)
	: m_HAL(HAL),
	m_PinSCLK(SCLK),
	m_PinMOSI(MOSI),
	m_PinNSS(NSS),
	m_PinDC(DC),
	m_PinRST(RST),
	m_PixelSize(PixelSize),
	m_Orientation(Orientation),
	m_FrameBuffer(nullptr),
	m_FrameBufferDirty(nullptr),
	m_TargetFrameRate(0),
	m_UpdateStep(0),
	m_NextUpdateTime(0),
	m_IsDMABusy(false),
	m_LastFrameBufferDirtyIndex(0)
{
	ASSERT(m_HAL != nullptr, "m_HAL cannot be null");
	ASSERT(m_PixelSize.X != 0, "PixelSize.X must be greater than zero");
	ASSERT(m_PixelSize.Y != 0, "PixelSize.Y must be greater than zero");
}

bool ILI9341_HAL::Initialize(void)
{
	ASSERT(m_FrameBuffer == nullptr, "ILI9341_HAL is already initialized");

	const uint32_t FrameBufferSize = m_PixelSize.X * m_PixelSize.Y;
	m_FrameBufferChunkSize = FrameBufferSize / FRAME_BUFFER_CHUNK_COUNT;
	m_FrameBuffer = Memory::Allocate<uint16_t>(FrameBufferSize, true);
	m_FrameBufferDirty = Memory::Allocate<bool>(FRAME_BUFFER_CHUNK_COUNT, true);
	Clear(ColorBlack);

	InitializeSPI(m_PinSCLK, m_PinMOSI, m_PinNSS, m_PinDC, m_PinRST);

	InitDriver(m_Orientation);

	SetTargetFrameRate(MAX_FRAME_RATE);

	return true;
}

bool ILI9341_HAL::Deinitialize(void)
{
	ASSERT(m_FrameBuffer != nullptr, "ILI9341_HAL is already initialized");

	Memory::Deallocate(m_FrameBuffer);
	m_FrameBuffer = nullptr;

	Memory::Deallocate(m_FrameBufferDirty);
	m_FrameBufferDirty = nullptr;

	return true;
}

void ILI9341_HAL::Update(bool Force)
{
	if (m_IsDMABusy)
		return;

	uint32_t time = m_HAL->GetTimeSinceStartupMs();
	if (!Force && time < m_NextUpdateTime)
		return;
	m_NextUpdateTime = time + m_UpdateStep;

	m_RenderListener();

	UpdateDataDMA();
}

void ILI9341_HAL::SetTargetFrameRate(puint8_t Value)
{
	m_TargetFrameRate = Math::Min(MAX_FRAME_RATE, (uint8_t)Value);

	m_UpdateStep = 1000 / m_TargetFrameRate;
}

void ILI9341_HAL::Clear(Color Color)
{
	Color.A = 255;
	DrawFilledRectangle({ 0, 0 }, m_Dimension.X, m_Dimension.Y, Color);

	Memory::Set(m_FrameBufferDirty, 1, FRAME_BUFFER_CHUNK_COUNT);
}

void ILI9341_HAL::DrawPixel(Point Position, Color Color)
{
	if (Position.X < 0 || Position.Y < 0 ||
		Position.X >= m_Dimension.X || Position.Y >= m_Dimension.Y)
		return;

	PaintPixel(Position.X, Position.Y, Color.R5G6B5(), Color.A);
}

void ILI9341_HAL::DrawFilledRectangle(Point Position, uint16_t Width, uint16_t Height, Color Color)
{
	const int32_t startX = Math::Max((int32_t)Position.X, (int32_t)0);
	const int32_t startY = Math::Max((int32_t)Position.Y, (int32_t)0);
	const int32_t endX = Math::Min((int32_t)Position.X + Width, (int32_t)m_Dimension.X);
	const int32_t endY = Math::Min((int32_t)Position.Y + Height, (int32_t)m_Dimension.Y);

	if (startX >= endX || startY >= endY)
		return;

	const uint16_t r5g6b5 = Color.R5G6B5();

	if (Color.A != 255)
	{
		for (int32_t y = startY; y < endY; ++y)
			for (int32_t x = startX; x < endX; ++x)
				PaintPixel(x, y, r5g6b5, Color.A);

		return;
	}

	const uint32_t stride = m_Dimension.X;
	const uint32_t rowLength = endX - startX;
	uint16_t* const firstRow = m_FrameBuffer + startX + (startY * stride);

	// Fill the first row, then copy it to the rest
	const uint16_t value = SWAP_ENDIAN_16BIT(r5g6b5);
	for (uint32_t i = 0; i < rowLength; ++i)
		firstRow[i] = value;

	uint16_t* row = firstRow;
	for (int32_t y = startY + 1; y < endY; ++y)
	{
		row += stride;
		Memory::Copy(firstRow, row, rowLength);
	}

	const uint32_t firstChunk = (startX + (startY * stride)) / m_FrameBufferChunkSize;
	const uint32_t lastChunk = ((endX - 1) + ((endY - 1) * stride)) / m_FrameBufferChunkSize;
	Memory::Set(m_FrameBufferDirty + firstChunk, 1, lastChunk - firstChunk + 1);
}

void ILI9341_HAL::PaintPixel(int16_t X, int16_t Y, uint16_t R5G6B5, uint8_t Alpha)
{
	uint32_t index = X + (Y * m_Dimension.X);

	if (Alpha != 255)
	{
		uint16_t currentColor = SWAP_ENDIAN_16BIT(m_FrameBuffer[index]);
		R5G6B5 = Color::BlendR5G6B5(R5G6B5, currentColor, Alpha);
	}

	m_FrameBuffer[index] = SWAP_ENDIAN_16BIT(R5G6B5);

	m_FrameBufferDirty[index / m_FrameBufferChunkSize] = true;
}

void ILI9341_HAL::InitializeSPI(GPIOPins SCLK, GPIOPins MOSI, GPIOPins NSS, GPIOPins DC, GPIOPins RST)
{
	daisy::SpiHandle::Config spiConfig;
	spiConfig.periph = daisy::SpiHandle::Config::Peripheral::SPI_1;
	spiConfig.mode = daisy::SpiHandle::Config::Mode::MASTER;
	spiConfig.direction = daisy::SpiHandle::Config::Direction::TWO_LINES_TX_ONLY;
	spiConfig.clock_polarity = daisy::SpiHandle::Config::ClockPolarity::LOW;
	spiConfig.baud_prescaler = daisy::SpiHandle::Config::BaudPrescaler::PS_2;
	spiConfig.clock_phase = daisy::SpiHandle::Config::ClockPhase::ONE_EDGE;
	spiConfig.nss = daisy::SpiHandle::Config::NSS::HARD_OUTPUT;
	spiConfig.datasize = 8;
	spiConfig.pin_config.sclk = DaisySeedHAL::GetPin((uint8_t)SCLK);
	spiConfig.pin_config.mosi = DaisySeedHAL::GetPin((uint8_t)MOSI);
	spiConfig.pin_config.nss = DaisySeedHAL::GetPin((uint8_t)NSS);

	m_SPI.Init(spiConfig);

	daisy::GPIO::Config pinConfig;
	pinConfig.mode = daisy::GPIO::Mode::OUTPUT;

	pinConfig.pin = DaisySeedHAL::GetPin((uint8_t)DC);
	m_DC.Init(pinConfig);

	pinConfig.pin = DaisySeedHAL::GetPin((uint8_t)RST);
	m_RST.Init(pinConfig);

	pinConfig.pin = DaisySeedHAL::GetPin((uint8_t)NSS);
	m_CS.Init(pinConfig);
	m_CS.Write(0);
}

void ILI9341_HAL::InitDriver(Orientations Orientation)
{
	m_RST.Write(0);
	m_HAL->Delay(100);

	m_RST.Write(1);
	m_HAL->Delay(100);

	// Software Reset
	SendCommand(0x01);
	m_HAL->Delay(100);

	// command list is based on https://github.com/martnak/STM32-ILI9341

	// POWER CONTROL A
	SendCommand(0xCB);
	{
		uint8_t data[5] = { 0x39, 0x2C, 0x00, 0x34, 0x02 };
		SendData(data, 5);
	}

	// POWER CONTROL B
	SendCommand(0xCF);
	{
		uint8_t data[3] = { 0x00, 0xC1, 0x30 };
		SendData(data, 3);
	}

	// DRIVER TIMING CONTROL A
	SendCommand(0xE8);
	{
		uint8_t data[3] = { 0x85, 0x00, 0x78 };
		SendData(data, 3);
	}

	// DRIVER TIMING CONTROL B
	SendCommand(0xEA);
	{
		uint8_t data[2] = { 0x00, 0x00 };
		SendData(data, 2);
	}

	// POWER ON SEQUENCE CONTROL
	SendCommand(0xED);
	{
		uint8_t data[4] = { 0x64, 0x03, 0x12, 0x81 };
		SendData(data, 4);
	}

	// PUMP RATIO CONTROL
	SendCommand(0xF7);
	{
		uint8_t data[1] = { 0x20 };
		SendData(data, 1);
	}

	// POWER CONTROL,VRH[5:0]
	SendCommand(0xC0);
	{
		uint8_t data[1] = { 0x23 };
		SendData(data, 1);
	}

	// POWER CONTROL,SAP[2:0];BT[3:0]
	SendCommand(0xC1);
	{
		uint8_t data[1] = { 0x10 };
		SendData(data, 1);
	}

	// VCM CONTROL
	SendCommand(0xC5);
	{
		uint8_t data[2] = { 0x3E, 0x28 };
		SendData(data, 2);
	}

	// VCM CONTROL 2
	SendCommand(0xC7);
	{
		uint8_t data[1] = { 0x86 };
		SendData(data, 1);
	}

	// MEMORY ACCESS CONTROL
	SendCommand(0x36);
	{
		uint8_t data[1] = { 0x48 };
		SendData(data, 1);
	}

	// PIXEL FORMAT
	SendCommand(0x3A);
	{
		uint8_t data[1] = { 0x55 };
		SendData(data, 1);
	}

	// FRAME RATIO CONTROL, STANDARD RGB COLOR
	SendCommand(0xB1);
	{
		uint8_t data[2] = { 0x00, 0x18 };
		SendData(data, 2);
	}

	// DISPLAY FUNCTION CONTROL
	SendCommand(0xB6);
	{
		uint8_t data[3] = { 0x08, 0x82, 0x27 };
		SendData(data, 3);
	}

	// 3GAMMA FUNCTION DISABLE
	SendCommand(0xF2);
	{
		uint8_t data[1] = { 0x00 };
		SendData(data, 1);
	}

	// GAMMA CURVE SELECTED
	SendCommand(0x26);
	{
		uint8_t data[1] = { 0x01 };
		SendData(data, 1);
	}

	// POSITIVE GAMMA CORRECTION
	SendCommand(0xE0);
	{
		uint8_t data[15] = { 0x0F,
						  0x31,
						  0x2B,
						  0x0C,
						  0x0E,
						  0x08,
						  0x4E,
						  0xF1,
						  0x37,
						  0x07,
						  0x10,
						  0x03,
						  0x0E,
						  0x09,
						  0x00 };
		SendData(data, 15);
	}

	// NEGATIVE GAMMA CORRECTION
	SendCommand(0xE1);
	{
		uint8_t data[15] = { 0x00,
						  0x0E,
						  0x14,
						  0x03,
						  0x11,
						  0x07,
						  0x31,
						  0xC1,
						  0x48,
						  0x08,
						  0x0F,
						  0x0C,
						  0x31,
						  0x36,
						  0x0F };
		SendData(data, 15);
	}

	// EXIT SLEEP
	SendCommand(0x11);
	m_HAL->Delay(100);

	// SET BACKGROUND TO BLACK
	SetAddressWindow(0, 0, m_Dimension.X - 1, m_Dimension.Y - 1);
	m_DC.Write(1);
	uint8_t black[2] = { 0, 0 };
	for (uint32_t i = 0; i < m_PixelSize.X * m_PixelSize.Y; i++)
		m_SPI.BlockingTransmit(black, 2);

	// TURN ON DISPLAY
	SendCommand(0x29);

	// MADCTL
	SendCommand(0x36);
	m_HAL->Delay(10);
	{
		uint8_t data[1] = { SetOrientationAndGetTheRotationBits(Orientation) };
		SendData(data, 1);
	}
}

uint8_t ILI9341_HAL::SetOrientationAndGetTheRotationBits(Orientations Orientation)
{
	uint8_t ili_bgr = 0x08;
	uint8_t ili_mx = 0x40;
	uint8_t ili_my = 0x80;
	uint8_t ili_mv = 0x20;

	uint8_t rotationBits = ili_bgr;

	switch (Orientation)
	{
	case Orientations::UpRight:
	{
		m_Dimension = m_PixelSize;
		rotationBits |= ili_mx | ili_my | ili_mv;
	}
	break;

	case Orientations::UpsideDown:
	{
		m_Dimension = { m_PixelSize.Y, m_PixelSize.X };
		rotationBits |= ili_my;
	}
	break;

	case Orientations::ToRight:
	{
		m_Dimension = m_PixelSize;
		rotationBits |= ili_mx | ili_my | ili_mv;
	}
	break;

	case Orientations::ToLeft:
	{
		m_Dimension = m_PixelSize;
		rotationBits |= ili_mv;
	}
	break;
	}

	return rotationBits;
}

void ILI9341_HAL::SendCommand(uint8_t Command)
{
	m_DC.Write(0);

	m_SPI.BlockingTransmit(&Command, 1);
}

void ILI9341_HAL::SendData(uint8_t* Buffer, uint32_t Size)
{
	m_DC.Write(1);

	m_SPI.BlockingTransmit(Buffer, Size);
}

void ILI9341_HAL::SetAddressWindow(uint16_t X0, uint16_t Y0, uint16_t X1, uint16_t Y1)
{
	// Column address set
	SendCommand(0x2A); // CASET
	{
		uint8_t data[4] = { (uint8_t)((X0 >> 8) & 0xFF),
						 (uint8_t)(X0 & 0xFF),
						 (uint8_t)((X1 >> 8) & 0xFF),
						 (uint8_t)(X1 & 0xFF) };
		SendData(data, 4);
	}

	// Row address set
	SendCommand(0x2B); // RASET
	{
		uint8_t data[4] = { (uint8_t)((Y0 >> 8) & 0xFF),
						 (uint8_t)(Y0 & 0xFF),
						 (uint8_t)((Y1 >> 8) & 0xFF),
						 (uint8_t)(Y1 & 0xFF) };
		SendData(data, 4);
	}

	// Write to RAM
	SendCommand(0x2C); // RAMWR
}

void ILI9341_HAL::UpdateDataDMA(void)
{
	bool found = false;
	for (uint8_t i = m_LastFrameBufferDirtyIndex; i < FRAME_BUFFER_CHUNK_COUNT; ++i)
	{
		if (!m_FrameBufferDirty[i])
			continue;

		m_LastFrameBufferDirtyIndex = i;
		found = true;
		break;
	}

	if (!found)
	{
		m_IsDMABusy = false;
		m_LastFrameBufferDirtyIndex = 0;

		return;
	}

	const uint16_t chunkHeight = m_FrameBufferChunkSize / m_Dimension.X;

	const uint16_t x0 = 0;
	const uint16_t y0 = m_LastFrameBufferDirtyIndex * chunkHeight;
	const uint16_t x1 = m_Dimension.X - 1;
	const uint16_t y1 = y0 + chunkHeight;
	SetAddressWindow(x0, y0, x1, y1);

	m_IsDMABusy = true;

	uint8_t* data = reinterpret_cast<uint8_t*>(m_FrameBuffer + (m_LastFrameBufferDirtyIndex * m_FrameBufferChunkSize));
	uint32_t length = m_FrameBufferChunkSize * sizeof(uint16_t);

	dsy_dma_clear_cache_for_buffer(data, length);

	m_DC.Write(1);

	m_SPI.DmaTransmit(data, length, nullptr, &OnDMATransmissionCompleted, this);
}

void ILI9341_HAL::OnDMATransmissionCompleted(void* Context, daisy::SpiHandle::Result Result)
{
	ILI9341_HAL* thisPtr = static_cast<ILI9341_HAL*>(Context);

	if (Result != daisy::SpiHandle::Result::OK)
	{
		// The chunk is still dirty, so the next Update sends it again
		thisPtr->m_IsDMABusy = false;
		thisPtr->m_LastFrameBufferDirtyIndex = 0;

		return;
	}

	thisPtr->m_FrameBufferDirty[thisPtr->m_LastFrameBufferDirtyIndex] = false;

	if (++thisPtr->m_LastFrameBufferDirtyIndex == FRAME_BUFFER_CHUNK_COUNT)
	{
		thisPtr->m_IsDMABusy = false;
		thisPtr->m_LastFrameBufferDirtyIndex = 0;

		return;
	}

	thisPtr->UpdateDataDMA();
}

#endif