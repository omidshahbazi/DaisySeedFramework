#pragma once
#ifndef PERSISTENT_BLOB_COMMON_H
#define PERSISTENT_BLOB_COMMON_H

class PersistentBlobBase
{
	template <typename T>
	friend class DaisyPersistentBlob;

	template <typename T>
	friend class WindowsPersistentBlob;

public:
	static void Reset(void)
	{
		GetOffset() = QSPI_USER_DATA_START_ADDRESS;
	}

private:
	static uint32_t& GetOffset(void)
	{
		static uint32_t offset = QSPI_USER_DATA_START_ADDRESS;

		return offset;
	}

	static uint32_t GetAndIncrementOffset(uint16_t Size)
	{
		const uint32_t SECTOR_SIZE = QSPI_MIN_ERASE_SIZE;

		uint32_t& offset = GetOffset();

		uint32_t current = offset;

		ASSERT_VALUE_LESS_EQUAL(current + Size, QSPI_END_ADDRESS);

		offset += Size;
		offset = (offset + SECTOR_SIZE - 1) & ~(SECTOR_SIZE - 1);

		return current;
	}
};

template <typename T>
struct PersistentBlobData
{
public:
	PersistentBlobData(void)
		: DataSize(sizeof(T))
	{}

	bool operator!=(const PersistentBlobData& Other)
	{
		const uint8_t* selfData = reinterpret_cast<const uint8_t*>(&Data);
		const uint8_t* otherData = reinterpret_cast<const uint8_t*>(&Other.Data);

		for (uint16_t i = 0; i < sizeof(T); ++i)
			if (selfData[i] != otherData[i])
				return true;

		return false;
	}

	bool IsMatched(void) const
	{
		return DataSize == sizeof(T);
	}

	T Data;

	uint32_t DataSize;
};

template <typename BlobType>
struct PersistentBlobDelayedFlush
{
public:
	PersistentBlobDelayedFlush(NotNull<BlobType> Blob)
		: m_Blob(Blob),
		m_Requested(false),
		m_Time(0)
	{}

	void Update(float CurrentTime)
	{
		if (!m_Requested)
			return;

		if (CurrentTime < m_Time)
			return;

		ForceFlush();
	}

	void Request(float Time)
	{
		m_Time = Time;
		m_Requested = true;
	}

	void ForceFlush(void)
	{
		m_Requested = false;
		m_Blob->Flush();
	}

private:
	BlobType* m_Blob;
	bool m_Requested;
	float m_Time;
};

#endif