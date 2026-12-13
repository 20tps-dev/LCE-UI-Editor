#pragma once

#include <cstdint>
#include <string>
#include <vector>

std::wstring widen(const std::string &text);
std::string narrow(const std::wstring &text);
std::wstring fileNameOf(const std::wstring &path);
std::wstring directoryOf(const std::wstring &path);
std::wstring extensionOf(const std::wstring &path);
bool fileExists(const std::wstring &path);
bool readFile(const std::wstring &path, std::vector<uint8_t> &data);
bool writeFile(const std::wstring &path, const std::vector<uint8_t> &data);
std::wstring formatBytes(size_t bytes);
