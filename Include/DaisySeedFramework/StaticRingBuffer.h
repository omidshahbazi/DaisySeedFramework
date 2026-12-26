#pragma once
#ifndef STATIC_RING_BUFFER_H
#define STATIC_RING_BUFFER_H

#include <DigitalSignalProcessing/Debug.h>
#include <DigitalSignalProcessing/Memory.h>
#include <DigitalSignalProcessing/ExtendedDataTypes.h>
#include <DigitalSignalProcessing/NotNull.h>
#include <DigitalSignalProcessing/Math.h>

template <typename T, bool AllowOverwrite = true>
struct RingBuffer
{
public:
	typedef T ItemType;

public:
	RingBuffer(NotNull<T> Buffer, puint16_t Capacity)
		: m_Buffer(Buffer),
		m_Capacity(Capacity),
		m_Head(0),
		m_Tail(0),
		m_Count(0)
	{}

	RingBuffer(const RingBuffer&) = delete;

	bool Push(const T& Value)
	{
		if (m_Count >= m_Capacity)
		{
			if constexpr (AllowOverwrite)
			{
				m_Buffer[m_Head] = Value;
				m_Head = (m_Head + 1) % m_Capacity;
				m_Tail = (m_Tail + 1) % m_Capacity;
				return true;
			}
			else
				return false;
		}

		m_Buffer[m_Head] = Value;
		m_Head = (m_Head + 1) % m_Capacity;
		++m_Count;
		return true;
	}

	uint16_t Push(const T* Values, uint16_t Count)
	{
		if constexpr (AllowOverwrite)
		{
			for (uint16_t i = 0; i < Count; ++i)
				Push(Values[i]);

			return Count;
		}
		else
		{
			const uint16_t total = Math::Min(Count, GetFreeSpace());
			const uint16_t first = Math::Min(total, m_Capacity - m_Head);

			// The second part is what goes past the end of the buffer
			Memory::Copy(Values, m_Buffer + m_Head, first);
			Memory::Copy(Values + first, m_Buffer, total - first);

			m_Head = (m_Head + total) % m_Capacity;
			m_Count += total;

			return total;
		}
	}

	bool Pop(T& OutValue)
	{
		if (m_Count == 0)
			return false;

		OutValue = m_Buffer[m_Tail];
		m_Tail = (m_Tail + 1) % m_Capacity;
		--m_Count;
		return true;
	}

	uint16_t Pop(NotNull<T> OutBuffer, puint16_t Count)
	{
		T* buffer = OutBuffer;

		const uint16_t total = Math::Min((uint16_t)Count, m_Count);
		const uint16_t first = Math::Min(total, m_Capacity - m_Tail);

		Memory::Copy(m_Buffer + m_Tail, buffer, first);
		Memory::Copy(m_Buffer, buffer + first, total - first);

		m_Tail = (m_Tail + total) % m_Capacity;
		m_Count -= total;

		return total;
	}

	void Clear(void)
	{
		m_Head = 0;
		m_Tail = 0;
		m_Count = 0;
	}

	T* GetData(void)
	{
		return m_Buffer;
	}

	const T* GetData(void) const
	{
		return m_Buffer;
	}

	uint16_t GetSize(void) const
	{
		return m_Count;
	}

	uint16_t GetCapacity(void) const
	{
		return m_Capacity;
	}

	uint16_t GetFreeSpace(void) const
	{
		return m_Capacity - m_Count;
	}

	bool IsEmpty(void) const
	{
		return m_Count == 0;
	}

	bool IsFull(void) const
	{
		return m_Count == m_Capacity;
	}

	RingBuffer& operator=(const RingBuffer& Other)
	{
		Clear();

		Push(Other.m_Buffer, Other.m_Count);

		return *this;
	}

	T& operator[](uint16_t Index)
	{
		ASSERT_VALUE_LESS(Index, m_Capacity);

		return m_Buffer[Index];
	}

	const T& operator[](uint16_t Index) const
	{
		ASSERT_VALUE_LESS(Index, m_Capacity);

		return m_Buffer[Index];
	}

private:
	T* m_Buffer;
	uint16_t m_Capacity;
	uint16_t m_Head;
	uint16_t m_Tail;
	uint16_t m_Count;
};

template <typename T, uint16_t MaxSize, bool AllowOverwrite = true>
struct StaticRingBuffer : public RingBuffer<T, AllowOverwrite>
{
	STATIC_ASSERT(MaxSize != 0, "MaxSize must be greater than zero");

public:
	StaticRingBuffer(void)
		: RingBuffer<T, AllowOverwrite>(m_Buffer, MaxSize)
	{}

	template<uint16_t OtherMaxSize>
	StaticRingBuffer(const StaticRingBuffer<T, OtherMaxSize>& Other)
	{
		STATIC_ASSERT(OtherMaxSize <= MaxSize, "OtherMaxSize must be less than or equal to MaxSize");

		this->Clear();

		this->Push(Other.m_Buffer, Other.GetSize());
	}

private:
	T m_Buffer[MaxSize];
};

#endif