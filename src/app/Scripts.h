#pragma once


#include <cstdint>
#include <string>
#include <vector>

namespace scripts
{

struct Script
{
	std::wstring path;
	std::wstring className;
	std::string text;
};

class Workspace
{
public:
	Workspace();
	~Workspace();
	const std::wstring &dir() const { return m_dir; }

private:
	std::wstring m_dir;
};

std::wstring findDecompiler(const std::wstring &configured);

bool exportScripts(const std::wstring &decompiler, const std::vector<uint8_t> &swf, const Workspace &workspace,
	std::vector<Script> &out, std::string &error);

bool importScripts(const std::wstring &decompiler, const Workspace &workspace, const std::vector<Script> &changed,
	std::vector<uint8_t> &compiled, std::string &error, int &errorScript, int &errorLine);

}
