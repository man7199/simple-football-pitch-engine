#include "core/Log.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace ge
{
	namespace
	{
		FILE* g_LogFile = nullptr;
	}

	void SetLogFile(const char* path)
	{
		if (g_LogFile != nullptr)
		{
			fclose(g_LogFile);
			g_LogFile = nullptr;
		}
		if (path != nullptr && fopen_s(&g_LogFile, path, "w") != 0)
		{
			g_LogFile = nullptr;
		}
	}

	void LogMessage(const char* format, ...)
	{
		char buffer[2048];

		va_list args;
		va_start(args, format);
		vsnprintf(buffer, sizeof(buffer) - 2, format, args);
		va_end(args);

		// Always end with a new line, so callers do not have to.
		const size_t length = strlen(buffer);
		buffer[length] = '\n';
		buffer[length + 1] = '\0';

		OutputDebugStringA(buffer);
		if (g_LogFile != nullptr)
		{
			fputs(buffer, g_LogFile);
			fflush(g_LogFile);	// a crash must not lose the lines before it
		}
	}

	void FatalError(const char* file, int line, const char* message)
	{
		char buffer[2048];
		snprintf(buffer, sizeof(buffer), "%s(%d): %s", file, line, message);
		LogMessage("FATAL: %s", buffer);

		// Stop in the debugger right here when one is attached, so the call stack shows how we got here.
		if (IsDebuggerPresent())
		{
			__debugbreak();
		}

		MessageBoxA(nullptr, buffer, "grassengine - fatal error", MB_OK | MB_ICONERROR);
		ExitProcess(1);
	}

	void FatalHResult(const char* file, int line, const char* expression, HRESULT hr)
	{
		// Turn the error code into text, for example "The parameter is incorrect."
		char systemText[512] = {};
		FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, (DWORD)hr,
			MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), systemText, sizeof(systemText), nullptr);

		char message[2048];
		snprintf(message, sizeof(message), "%s\nfailed with 0x%08X %s", expression, (unsigned)hr, systemText);
		FatalError(file, line, message);
	}
}
