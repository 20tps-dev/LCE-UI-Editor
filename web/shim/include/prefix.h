// Force-included before every editor source file. Supplies the parts of Microsoft's C runtime the editor relies on.
#pragma once

#include <cctype>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <cwctype>
#include <string>
#include <strings.h>

// Microsoft's wide printf reads %s as a wide string and %S as a narrow one, the reverse of the C standard.
int msvc_swprintf(wchar_t *buffer, size_t count, const wchar_t *format, ...);
int msvc_vswprintf(wchar_t *buffer, size_t count, const wchar_t *format, va_list args);

template <size_t N>
int swprintf_s(wchar_t (&buffer)[N], const wchar_t *format, ...)
{
	va_list args;
	va_start(args, format);
	int written = msvc_vswprintf(buffer, N, format, args);
	va_end(args);
	return written;
}

#define swprintf msvc_swprintf
#define swscanf_s swscanf

#define _TRUNCATE ((size_t)-1)

template <size_t N>
int wcsncpy_s(wchar_t (&buffer)[N], const wchar_t *source, size_t count)
{
	size_t length = wcslen(source);
	if (count != _TRUNCATE && length > count)
		length = count;
	if (length > N - 1)
		length = N - 1;
	wmemcpy(buffer, source, length);
	buffer[length] = 0;
	return 0;
}

inline int _stricmp(const char *a, const char *b) { return strcasecmp(a, b); }
inline int _strnicmp(const char *a, const char *b, size_t n) { return strncasecmp(a, b, n); }
inline int _wcsicmp(const wchar_t *a, const wchar_t *b) { return wcscasecmp(a, b); }
inline int _wcsicmp(const char *a, const wchar_t *b)
{
	std::wstring wide(a, a + strlen(a));
	return wcscasecmp(wide.c_str(), b);
}
inline double _wtof(const wchar_t *text) { return wcstod(text, nullptr); }
inline int _wtoi(const wchar_t *text) { return (int)wcstol(text, nullptr, 10); }
inline int localtime_s(tm *out, const time_t *time) { return localtime_r(time, out) ? 0 : 1; }
