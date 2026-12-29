#pragma once
#ifndef TEST_FRAMEWORK_H
#define TEST_FRAMEWORK_H

#ifdef ENABLE_TEST_FRAMEWORK

#include <DigitalSignalProcessing/FixedFunction.h>

class TestEntry
{
	friend class TestFramework;

public:
	typedef FixedFunction<void(const TestEntry& Test)> TestEntryPoint;

public:
	TestEntry(cstr Name, TestEntryPoint EntryPoint)
		: m_Name(Name),
		m_EntryPoint(EntryPoint),
		m_Next(s_First)
	{
		s_First = this;
	}

	void operator()()
	{
		m_EntryPoint(*this);
	}

	void ReportFail(cstr Expression, cstr File, int32_t Line) const;

private:
	cstr m_Name;
	TestEntryPoint m_EntryPoint;
	TestEntry* m_Next;

	inline static TestEntry* s_First = nullptr;
};

class TestFramework
{
	friend class TestEntry;

public:
	static uint16_t RunAll(void)
	{
		uint16_t failedCount = 0;

		for (TestEntry* entry = TestEntry::s_First; entry != nullptr; entry = entry->m_Next)
		{
			Log::WriteInfo("Test", "[ RUN ] %s", entry->m_Name);

			s_HasFailed = false;

			(*entry)();

			if (s_HasFailed)
				Log::WriteCritical("Test", "[ FAIL ] %s", entry->m_Name);
			else
				Log::WriteInfo("Test", "[ OK ] %s", entry->m_Name);

			if (s_HasFailed)
				++failedCount;
		}

		return failedCount;
	}

private:
	static void ReportFail(cstr Expression, cstr File, int32_t Line)
	{
		s_HasFailed = true;

		Log::WriteCritical("Test", "[ FAIL ] %s(%d): %s", File, Line, Expression);
	}

private:
	inline static bool s_HasFailed = false;
};

inline void TestEntry::ReportFail(cstr Expression, cstr File, int32_t Line) const
{
	TestFramework::ReportFail(Expression, File, Line);
}

#define TEST_FRAMEWORK_CHECK(Expression) \
	do \
	{ \
		if (Expression) \
			break; \
		Test.ReportFail(#Expression, __FILE__, __LINE__); \
		return; \
	} while (false)

#define Test(Name) \
static void __##Name##EntryPoint(const TestEntry& Test); \
static TestEntry __##Name##TestEntry(#Name, __##Name##EntryPoint); \
static void __##Name##EntryPoint(const TestEntry& Test) \

#else

#define TEST_FRAMEWORK_CHECK(Expression) do { (void)sizeof(Expression); } while (false)

#define Test(Name) static void __##Name##EntryPoint(void)

#endif

#endif