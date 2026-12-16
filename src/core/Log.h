#pragma once

// Logging and error checks used everywhere in the engine.
//
//   GE_LOG("Created %u buffers", count);     printf-style, goes to the Visual Studio Output window
//   GE_CHECK_HR(device->CreateFence(...));   stops the program with a message if a D3D call fails
//   GE_ASSERT(index < count, "Index out of range");
//
// D3D12 functions report errors as HRESULT values. Checking every one of them right where it is called
// is the simplest way to find out *which* call went wrong; the message box shows the file, line and
// the call itself.

#include <Windows.h>

namespace ge
{
	void LogMessage(const char* format, ...);
	/** From now on every message also goes to this file (an exported game has no Output window). */
	void SetLogFile(const char* path);
	[[noreturn]] void FatalHResult(const char* file, int line, const char* expression, HRESULT hr);
	[[noreturn]] void FatalError(const char* file, int line, const char* message);
}

#define GE_LOG(...) ::ge::LogMessage(__VA_ARGS__)

#define GE_CHECK_HR(expression)                                                     \
	do                                                                              \
	{                                                                               \
		const HRESULT geHr = (expression);                                          \
		if (FAILED(geHr))                                                           \
		{                                                                           \
			::ge::FatalHResult(__FILE__, __LINE__, #expression, geHr);              \
		}                                                                           \
	} while (0)

#define GE_ASSERT(condition, message)                                               \
	do                                                                              \
	{                                                                               \
		if (!(condition))                                                           \
		{                                                                           \
			::ge::FatalError(__FILE__, __LINE__, message);                          \
		}                                                                           \
	} while (0)
