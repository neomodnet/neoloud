/*
SoLoud audio engine - logging facilities
Copyright (c) 2025 William Horvath

This software is provided 'as-is', without any express or implied
warranty. In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

   1. The origin of this software must not be misrepresented; you must not
   claim that you wrote the original software. If you use this software
   in a product, an acknowledgment in the product documentation would be
   appreciated but is not required.

   2. Altered source versions must be plainly marked as such, and must not be
   misrepresented as being the original software.

   3. This notice may not be removed or altered from any source
   distribution.
*/

#include "soloud_config.h"

#include <cstdarg>
#include <stdio.h>
#include <new>

namespace SoLoud
{
namespace // anonymous
{
logFunctionType customStdoutFunction{nullptr};
void *customStdoutUserdata{nullptr};

logFunctionType customStderrFunction{nullptr};
void *customStderrUserdata{nullptr};

void callCustomFunction(logFunctionType aFunction, void *aUserdata, const char *fmt, va_list aArgs)
{
	va_list args_copy;
	va_copy(args_copy, aArgs);

	// enough for most messages
	char stackBuffer[256]{};
	const int len = vsnprintf(stackBuffer, sizeof(stackBuffer), fmt, aArgs);
	char *heapBuffer = len >= (int)sizeof(stackBuffer) ? new (std::nothrow) char[(size_t)len + 1] : nullptr;
	if (heapBuffer)
		vsnprintf(heapBuffer, (size_t)len + 1, fmt, args_copy);
	va_end(args_copy);

	// cut off if there isn't enough memory for all of it
	aFunction(heapBuffer ? heapBuffer : stackBuffer, aUserdata);
	delete[] heapBuffer;
}
} // namespace

void setStdoutLogFunction(logFunctionType aCustomStdout, void *aUserdata)
{
	customStdoutFunction = aCustomStdout;
	customStdoutUserdata = aUserdata;
}

void setStderrLogFunction(logFunctionType aCustomStderr, void *aUserdata)
{
	customStderrFunction = aCustomStderr;
	customStderrUserdata = aUserdata;
}

void logStdout(const char *fmt, ...)
{
	va_list varargs;
	va_start(varargs, fmt);
	if (customStdoutFunction) // DISCLAIMER: I have no idea what I'm doing here.
	{
		callCustomFunction(customStdoutFunction, customStdoutUserdata, fmt, varargs);
	}
	else
	{
		vfprintf(stdout, fmt, varargs);
	}
	va_end(varargs);
}

void logStderr(const char *fmt, ...)
{
	va_list varargs;
	va_start(varargs, fmt);
	if (customStderrFunction)
	{
		callCustomFunction(customStderrFunction, customStderrUserdata, fmt, varargs);
	}
	else
	{
		vfprintf(stderr, fmt, varargs);
	}
	va_end(varargs);
}

} // namespace SoLoud
