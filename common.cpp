#define _CRT_SECURE_NO_WARNINGS
#include "common.h"
#include <windows.h>
#include <process.h>
#include <cstdio>
#include <io.h>
#include <fcntl.h>
#include <cstdarg>
#include <sys/stat.h>
#include <map>
#include <random>

extern uintptr_t g_hQuitEvent;
extern LogLevel g_logLevel;
std::string logLevelNames[] = { "DEBUG", "VERBOSE", "INFO", "WARNING", "ERROR" };

uintptr_t threadmaplock = CreateLockWrapper();
std::map<std::string, std::uint8_t> threadsMap;

std::uint8_t GetThreadCount(std::string name)
{
	uint8_t num;
	EnterLockWrapper(threadmaplock);
	auto it = threadsMap.find(name);
	if (threadsMap.end() != it)
	{
		++it->second;
		num = it->second;
	}
	else
	{
		threadsMap[name] = 0;
		num = 0;
	}
	LeaveLockWrapper(threadmaplock);
	return num;
}

void ClearSession(char* session)
{
	for (uint8_t i = 0; i < 8; ++i)
	{
		session[i] = 0;
	}
}

void ClearMemory(void* mem, size_t size)
{
	ZeroMemory(mem, size);
}

void vConsoleLog(LogLevel level, const char* format, va_list args)
{
	static uintptr_t logLock = CreateLockWrapper();
	EnterLockWrapper(logLock);
	printf("%s: ", logLevelNames[level].c_str());
	vprintf(format, args);
	printf("\n");
	LeaveLockWrapper(logLock);
}

void ConsoleLog(LogLevel level, const char* format, ...)
{
	if (level >= g_logLevel)
	{
		va_list argptr;
		va_start(argptr, format);
		vConsoleLog(level, format, argptr);
		va_end(argptr);
	}
}

namespace
{
	uintptr_t fileLogLock = CreateLockWrapper();
	char fileLogTag[32] = "no session";
}

void SetLogTag(const char* tag)
{
	EnterLockWrapper(fileLogLock);
	snprintf(fileLogTag, sizeof(fileLogTag), "%s", tag);
	LeaveLockWrapper(fileLogLock);
}

// Every client run from one folder appends to the same file, so each line is written whole, in one
// WriteFile, while holding a lock on the file itself: another process's line can't land in the middle.
void vFileLog(LogLevel level, const char* format, va_list args)
{
	const char* filename = "ddclient.log";
	char message[1024];
	char line[1200];

	vsnprintf(message, sizeof(message), format, args);
	SYSTEMTIME now;
	GetLocalTime(&now);

	EnterLockWrapper(fileLogLock);
	int len = snprintf(line, sizeof(line), "%04u-%02u-%02u %02u:%02u:%02u.%03u [%lu %s] %s: %s\r\n",
		now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond, now.wMilliseconds,
		GetCurrentProcessId(), fileLogTag, logLevelNames[level].c_str(), message);
	if (len < 0)
		len = 0;
	else if (len >= static_cast<int>(sizeof(line)))
	{
		len = sizeof(line) - 1;
		line[len - 2] = '\r';
		line[len - 1] = '\n';
	}

	HANDLE file = CreateFileA(filename, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (INVALID_HANDLE_VALUE != file)
	{
		OVERLAPPED whole = {};
		bool locked = (0 != LockFileEx(file, LOCKFILE_EXCLUSIVE_LOCK, 0, MAXDWORD, MAXDWORD, &whole));
		DWORD written = 0;
		WriteFile(file, line, static_cast<DWORD>(len), &written, nullptr);
		if (locked)
			UnlockFileEx(file, 0, MAXDWORD, MAXDWORD, &whole);
		CloseHandle(file);
	}
	LeaveLockWrapper(fileLogLock);
}

void FileLog(LogLevel level, const char* format, ...)
{
	
	if (level >= g_logLevel)
	{
		va_list argptr;
		va_start(argptr, format);
		vFileLog(level, format, argptr);
		va_end(argptr);
	}
}

uintptr_t CreateEventWrapper()
{
	return reinterpret_cast<uintptr_t>(CreateEvent(nullptr, TRUE, FALSE, nullptr));
}

void SetEventWrapper(uintptr_t event)
{
	SetEvent(reinterpret_cast<HANDLE>(event));
}

void ResetEventWrapper(uintptr_t event)
{
	ResetEvent(reinterpret_cast<HANDLE>(event));
}

void DestroyEventWrapper(uintptr_t event)
{
	CloseHandle(reinterpret_cast<HANDLE>(event));
}

uintptr_t CreateLockWrapper()
{
	CRITICAL_SECTION* lock = new CRITICAL_SECTION;
	InitializeCriticalSection(lock);
	return reinterpret_cast<uintptr_t>(lock);
}

bool TryEnterLockWrapper(uintptr_t lock)
{
	return (0 != TryEnterCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(lock)));
}

void EnterLockWrapper(uintptr_t lock)
{
	EnterCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(lock));
}

void LeaveLockWrapper(uintptr_t lock)
{
	LeaveCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(lock));
}

void DestroyLockWrapper(uintptr_t lock)
{
	DeleteCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(lock));
	delete reinterpret_cast<CRITICAL_SECTION*>(lock);
}

uintptr_t StartThread(unsigned int(threadfunction)(void*), void* param)
{
	uintptr_t handle = _beginthreadex(nullptr, 0, threadfunction, param, 0, nullptr);
	if (0 == handle || -1 == handle)
	{
		return 0;
	}
	return handle;
}

bool WaitFor(uintptr_t handle, std::uint32_t milli)
{
	DWORD result = WaitForSingleObject(reinterpret_cast<HANDLE>(handle), milli);
	if (WAIT_TIMEOUT == result)
		return false;
	else if (WAIT_OBJECT_0 != result)
	{
		//error
		return false;
	}
	return true;
}

char* ReadTextFile(const char* filename)
{
	char* text = nullptr;
	unsigned int doneBeenRead = 0;
	int fd = _open(filename, _O_RDONLY);
	if (-1 == fd)
	{
		return nullptr;
	}

	struct _stat st;
	if (-1 == _fstat(fd, &st))
	{
		int err = errno;
		_close(fd);
		errno = err;
		return nullptr;
	}

	text = new char[st.st_size + 1];

	// Ask only for the room that's left, so a file that grew since _fstat can't overrun the buffer.
	unsigned int size = static_cast<unsigned int>(st.st_size);
	int r = 1;
	while (doneBeenRead < size)
	{
		r = _read(fd, &text[doneBeenRead], size - doneBeenRead);
		if (r <= 0)
			break;
		doneBeenRead += r;
	}
	if (-1 == r)
	{
		int err = errno;
		delete[] text;
		_close(fd);
		errno = err;
		return nullptr;
	}
	text[doneBeenRead] = '\0';

	_close(fd);

	return text;
}

bool WriteTextFile(const char* filename, const char* text, uint32_t len)
{
	int fd = _open(filename, _O_WRONLY | _O_CREAT | _O_TRUNC, _S_IREAD | _S_IWRITE);
	if (-1 == fd)
	{
		return false;
	}

	int w = _write(fd, text, len);
	if (-1 == w)
	{
		_close(fd);
		return false;
	}

	_close(fd);

	return true;
}

void AbortGame()
{
	SetEventWrapper(g_hQuitEvent);
}

bool WaitForQuit(std::uint32_t milli)
{
	return WaitFor(g_hQuitEvent, milli);
}

std::string rot13(std::string s)
{
	uint8_t c;
	std::string newString;
	char upperLimit;
	for (int i = 0; i < s.size(); ++i)
	{
		c = s[i] + 13;
		upperLimit = (s[i] < 'Z' ? 'Z' : 'z');
		if (c > upperLimit)
			c -= 26;
		newString += c;
	}
	return newString;
}

std::uint32_t minimum(std::uint32_t a, std::uint32_t b)
{
	return (a > b ? b : a);
}

std::uint32_t maximum(std::uint32_t a, std::uint32_t b)
{
	return (a < b? b : a);
}

int RandomInt(int min, int max)
{
	// rand()/srand() keep separate state per thread in the MSVC runtime, so seeding on one
	// thread did nothing for the others. Give each thread its own properly seeded engine instead.
	thread_local std::mt19937 engine = []()
	{
		std::random_device device;
		std::seed_seq seed{ device(), device(), device(), device() };
		return std::mt19937(seed);
	}();
	return std::uniform_int_distribution<int>(min, max)(engine);
}

void randomString(char* str, uint8_t length)
{
	for (uint8_t i = 0; i < length; ++i)
	{
		str[i] = randomBase36Char();
	}
}

char randomBase36Char()
{
	uint8_t num = static_cast<uint8_t>(RandomInt(0, 35));
	if (num < 10)
		num += '0';
	else
		num += ('a' - 10);
	return static_cast<char>(num);
}
