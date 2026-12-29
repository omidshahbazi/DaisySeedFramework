#pragma once
#ifndef DAISY_PERSISTENT_BLOB_H
#define DAISY_PERSISTENT_BLOB_H

#include "PersistentBlobCommon.h"
#include <fstream>
#include <filesystem>
#include <string>

class WindowsPersistentBlobBase
{
public:
	static const std::filesystem::path& GetRootPath(void)
	{
		return GetRoot();
	}

	static void SetRoot(const std::filesystem::path& Path)
	{
		GetRoot() = Path;

		CreateIfNeeded();
	}

	static void SetRootToLocal(const std::filesystem::path& Tail = "")
	{
		std::filesystem::path root = std::filesystem::current_path();
		root /= Tail;

		SetRoot(root);
	}

	static void SetRootToLocalAppData(const std::filesystem::path& Tail = "")
	{
		std::filesystem::path root = std::getenv("LocalAppData");
		root /= Tail;

		SetRoot(root);
	}

private:
	static std::filesystem::path& GetRoot(void)
	{
		static std::filesystem::path m_Root = std::filesystem::current_path();

		return m_Root;
	}

	static void CreateIfNeeded(void)
	{
		const std::filesystem::path& root = GetRoot();

		if (!std::filesystem::exists(root))
			std::filesystem::create_directory(root);
	}
};

template <typename T>
class WindowsPersistentBlob
{
public:
	WindowsPersistentBlob(void)
		: m_IsInitialized(false)
	{}

	bool Initialize(void*, const T& DefaultData = {})
	{
		ASSERT(!m_IsInitialized, "WindowsPersistentBlob is already initialized");

		m_DefaultData = DefaultData;

		m_FilePath = WindowsPersistentBlobBase::GetRootPath();
		m_FilePath /= (std::to_string(PersistentBlobBase::GetAndIncrementOffset(sizeof(T))) + ".bin");

		m_IsInitialized = true;

		std::ifstream file(m_FilePath, std::ios::binary | std::ios::ate);
		file.seekg(0, std::ios::beg);
		if (file.is_open())
		{
			file.read(reinterpret_cast<char*>(&m_Data), sizeof(PersistentBlobData<T>));
			file.close();
		}
		else
		{
			m_Data.Data = m_DefaultData;

			FlushToFile();

			return false;
		}

		if (!m_Data.IsMatched())
		{
			Erase();

			return false;
		}

		return true;
	}

	void Deinitialize(void)
	{
		ASSERT(m_IsInitialized, "WindowsPersistentBlob is not initialized");

		m_IsInitialized = false;
	}

	void Flush(void)
	{
		ASSERT(m_IsInitialized, "WindowsPersistentBlob is not initialized");

		FlushToFile();
	}

	void Erase(void)
	{
		ASSERT(m_IsInitialized, "WindowsPersistentBlob is not initialized");

		std::filesystem::remove(m_FilePath);

		m_Data.Data = m_DefaultData;
	}

	void Set(const T& Object)
	{
		ASSERT(m_IsInitialized, "WindowsPersistentBlob is not initialized");

		m_Data.Data = Object;
	}

	T& Get(void)
	{
		ASSERT(m_IsInitialized, "WindowsPersistentBlob is not initialized");

		return m_Data.Data;
	}

	const T& Get(void) const
	{
		ASSERT(m_IsInitialized, "WindowsPersistentBlob is not initialized");

		return m_Data.Data;
	}

private:
	void FlushToFile(void)
	{
		std::ofstream file(m_FilePath, std::ios::binary);
		if (file.is_open())
		{
			file.write(reinterpret_cast<const char*>(&m_Data), sizeof(PersistentBlobData<T>));
			file.close();
		}
	}

private:
	std::filesystem::path m_FilePath;
	bool m_IsInitialized;
	PersistentBlobData<T> m_Data;
	T m_DefaultData;
};

#endif