#pragma once
#include <cstdint>
#include <string>

#define INFINITE 0xFFFFFFFF

// From the chattiest to the most serious: a level shows itself and everything after it.
// The names in logLevelNames (common.cpp) and --log-level (main.cpp) go in the same order.
enum LogLevel {
	lDEBUG,
	lVERBOSE,
	lINFO,
	lWARN,
	lERROR
};
const uint8_t MAX_PLAYERS = 8;
extern LogLevel g_logLevel;
void ClearSession(char* session);
void ClearMemory(void* mem, size_t size);

void vConsoleLog(LogLevel level, const char* format, va_list args);
void vFileLog(LogLevel level, const char* format, va_list args);

void ConsoleLog(LogLevel level, const char* format, ...);
void FileLog(LogLevel level, const char* format, ...);
// Shown in every FileLog line after the time and process id: the client sets it to its sessions.
void SetLogTag(const char* tag);

uintptr_t CreateEventWrapper();
void SetEventWrapper(uintptr_t event);
void ResetEventWrapper(uintptr_t event);
void DestroyEventWrapper(uintptr_t event);

uintptr_t CreateLockWrapper();
bool TryEnterLockWrapper(uintptr_t lock);
void EnterLockWrapper(uintptr_t lock);
void LeaveLockWrapper(uintptr_t lock);
void DestroyLockWrapper(uintptr_t lock);

uintptr_t StartThread(unsigned int(threadfunction)(void*), void*);

bool WaitFor(uintptr_t handle, std::uint32_t milli);

char* ReadTextFile(const char* filename);
bool WriteTextFile(const char* filename, const char* text, uint32_t len);

void AbortGame();
// Waits up to `milli` ms for the global quit event; returns true if a quit was requested.
bool WaitForQuit(std::uint32_t milli);

std::string rot13(std::string s);

std::uint32_t minimum(std::uint32_t a, std::uint32_t b);
std::uint32_t maximum(std::uint32_t a, std::uint32_t b);

// A uniformly random integer from min to max, inclusive. Safe on any thread: each thread
// has its own generator, seeded from the OS the first time that thread asks.
int RandomInt(int min, int max);
void randomString(char* str, uint8_t length);
std::uint8_t GetThreadCount(std::string name);

char randomBase36Char();