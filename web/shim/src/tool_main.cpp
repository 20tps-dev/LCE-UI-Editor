// Gives the command line tools the wide main function they expect.
#include <string>
#include <vector>

int wmain(int argc, wchar_t **argv);

int main(int argc, char **argv)
{
	std::vector<std::wstring> texts;
	for (int i = 0; i < argc; ++i)
		texts.emplace_back(argv[i], argv[i] + std::char_traits<char>::length(argv[i]));
	std::vector<wchar_t *> pointers;
	for (std::wstring &text : texts)
		pointers.push_back(&text[0]);
	pointers.push_back(nullptr);
	return wmain(argc, pointers.data());
}
