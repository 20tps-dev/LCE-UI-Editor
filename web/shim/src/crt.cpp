// Microsoft C runtime behaviour the editor depends on.
#include <prefix.h>

#undef swprintf

int msvc_vswprintf(wchar_t *buffer, size_t count, const wchar_t *format, va_list args)
{
	std::wstring out;
	for (const wchar_t *p = format; *p; ++p)
	{
		out += *p;
		if (*p != L'%')
			continue;
		if (p[1] == L'%')
		{
			out += *++p;
			continue;
		}
		bool sized = false;
		while (p[1] && !iswalpha(p[1]))
			out += *++p;
		while (p[1] == L'l' || p[1] == L'h' || p[1] == L'z')
		{
			sized = true;
			out += *++p;
		}
		if (!p[1])
			break;
		wchar_t kind = *++p;
		if ((kind == L's' || kind == L'c') && !sized)
			out += L'l';
		out += kind == L'S' ? L's' : kind;
	}
	int written = vswprintf(buffer, count, out.c_str(), args);
	if (written < 0 && count)
		buffer[count - 1] = 0;
	return written;
}

int msvc_swprintf(wchar_t *buffer, size_t count, const wchar_t *format, ...)
{
	va_list args;
	va_start(args, format);
	int written = msvc_vswprintf(buffer, count, format, args);
	va_end(args);
	return written;
}
