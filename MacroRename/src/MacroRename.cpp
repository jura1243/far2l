/*
	MacroRename - плагин для far2l: переименование файлов по шаблону с макросами.

	Вызов: F11 -> "Переименование файлов..."
	Макросы в шаблоне: [N] - старое имя без расширения, [E] - старое расширение,
	[C] - порядковый номер (начальное число задаётся в диалоге).
	Обрабатываются выделенные файлы, если выделения нет - файл под курсором.
*/

#define _FAR_NO_NAMELESS_UNIONS
#include "farplug-wide.h"
#include "WinCompat.h"

#include <utils.h>
#include <KeyFileHelper.h>

#include <cstdlib>
#include <string>
#include <vector>

#define INI_LOCATION InMyConfig("plugins/macrorename/config.ini")
#define INI_SECTION  "Settings"

static PluginStartupInfo g_info;
static FarStandardFunctions g_fsf;
static std::wstring g_template = L"[N].[E]";
static int g_start = 1;

// порядок строк должен совпадать с порядком строк в configs/plug/*.lng
enum {
	MMenu,
	MTitle,
	MOk,
	MTemplateLabel,
	MStartLabel,
	MHint,
	MCount,
	MRenameBtn,
	MCancelBtn,
	MBadInput,
	MNotFilePanel,
	MNoFile,
	MNoFileHint,
	MRenamed,
	MUnchanged,
	MFailed,
};

static const wchar_t *GetMsg(int id)
{
	return g_info.GetMsg(g_info.ModuleNumber, id);
}

static void ShowMessage(DWORD flags, const std::vector<std::wstring> &lines)
{
	std::vector<const wchar_t *> items;
	items.push_back(GetMsg(MTitle));
	for (const auto &line : lines)
		items.push_back(line.c_str());
	items.push_back(GetMsg(MOk));
	g_info.Message(g_info.ModuleNumber, flags, nullptr, items.data(), (int)items.size(), 1);
}

static void SplitName(const std::wstring &name, std::wstring &base, std::wstring &ext)
{
	const size_t dot = name.find_last_of(L'.');
	if (dot == std::wstring::npos || dot == 0) {
		base = name;
		ext.clear();
	} else {
		base = name.substr(0, dot);
		ext = name.substr(dot + 1);
	}
}

static std::wstring ExpandTemplate(const std::wstring &tpl, const std::wstring &base,
	const std::wstring &ext, int number)
{
	std::wstring out;
	for (size_t i = 0; i < tpl.size(); ++i) {
		if (tpl[i] == L'[' && i + 2 < tpl.size() && tpl[i + 2] == L']') {
			const wchar_t c = tpl[i + 1];
			if (c == L'N' || c == L'n') {
				out += base;
				i += 2;
				continue;
			}
			if (c == L'E' || c == L'e') {
				out += ext;
				i += 2;
				continue;
			}
			if (c == L'C' || c == L'c') {
				out += std::to_wstring(number);
				i += 2;
				continue;
			}
		}
		out += tpl[i];
	}
	return out;
}

static std::wstring GetPanelDir()
{
	const int size = g_info.Control(PANEL_ACTIVE, FCTL_GETPANELDIR, 0, 0);
	if (size <= 0)
		return std::wstring();
	std::vector<wchar_t> buf(size);
	g_info.Control(PANEL_ACTIVE, FCTL_GETPANELDIR, size, (LONG_PTR)buf.data());
	return std::wstring(buf.data());
}

static std::wstring GetItemName(bool selected, int index)
{
	const int cmd = selected ? FCTL_GETSELECTEDPANELITEM : FCTL_GETCURRENTPANELITEM;
	const int size = g_info.Control(PANEL_ACTIVE, cmd, index, 0);
	if (size <= 0)
		return std::wstring();

	std::wstring name;
	PluginPanelItem *item = (PluginPanelItem *)malloc(size);
	if (item) {
		g_info.Control(PANEL_ACTIVE, cmd, index, (LONG_PTR)item);
		if (item->FindData.lpwszFileName)
			name = item->FindData.lpwszFileName;
		free(item);
	}
	return name;
}

static bool ParseNumber(const wchar_t *s, int &value)
{
	if (!s)
		return false;
	// masked edit pads unfilled positions with spaces
	while (*s == L' ' || *s == L'\t')
		++s;
	const wchar_t *digits = s;
	while (*s >= L'0' && *s <= L'9')
		++s;
	if (s == digits)
		return false;
	while (*s == L' ' || *s == L'\t')
		++s;
	if (*s)
		return false;
	value = (int)wcstol(digits, nullptr, 10);
	return true;
}

static bool AskTemplate(int count, std::wstring &tpl, int &start)
{
	const std::wstring count_text = std::wstring(GetMsg(MCount)) + L" " + std::to_wstring(count);
	const std::wstring start_text = std::to_wstring(start);

	FarDialogItem items[] = {
		{DI_DOUBLEBOX, 3, 1, 62, 9, 0, {}, DIF_NONE,      0, GetMsg(MTitle), 0},
		{DI_TEXT,      5, 2,  0, 2, 0, {}, DIF_NONE,      0, GetMsg(MTemplateLabel), 0},
		{DI_EDIT,      5, 3, 60, 3, 0, {}, DIF_HISTORY,   0, tpl.c_str(), 0},
		{DI_TEXT,      5, 4,  0, 4, 0, {}, DIF_NONE,      0, GetMsg(MStartLabel), 0},
		{DI_FIXEDIT,  24, 4, 33, 4, 0, {}, DIF_MASKEDIT,  0, start_text.c_str(), 0},
		{DI_TEXT,      5, 5,  0, 5, 0, {}, DIF_NONE,      0, GetMsg(MHint), 0},
		{DI_TEXT,      5, 6,  0, 6, 0, {}, DIF_NONE,      0, count_text.c_str(), 0},
		{DI_TEXT,      5, 7,  0, 7, 0, {}, DIF_SEPARATOR, 0, L"", 0},
		{DI_BUTTON,    0, 8,  0, 8, 0, {}, DIF_CENTERGROUP, 1, GetMsg(MRenameBtn), 0},
		{DI_BUTTON,    0, 8,  0, 8, 0, {}, DIF_CENTERGROUP, 0, GetMsg(MCancelBtn), 0},
	};
	items[2].Param.History = L"MacroRenameTemplate";
	items[4].Param.Mask = L"999999999";

	HANDLE dlg = g_info.DialogInit(g_info.ModuleNumber, -1, -1, 66, 11, L"Contents",
		items, (int)(sizeof(items) / sizeof(items[0])), 0, 0, nullptr, 0);
	if (dlg == INVALID_HANDLE_VALUE)
		return false;

	bool ok = false;
	if (g_info.DialogRun(dlg) == 8) {
		const wchar_t *t = (const wchar_t *)g_info.SendDlgMessage(dlg, DM_GETCONSTTEXTPTR, 2, 0);
		const wchar_t *s = (const wchar_t *)g_info.SendDlgMessage(dlg, DM_GETCONSTTEXTPTR, 4, 0);
		int number = 0;
		if (t && *t && ParseNumber(s, number)) {
			tpl = t;
			start = number;
			ok = true;
		} else {
			ShowMessage(FMSG_WARNING, {GetMsg(MBadInput)});
		}
	}
	g_info.DialogFree(dlg);
	return ok;
}

static void RenameFiles()
{
	PanelInfo pi = {};
	g_info.Control(PANEL_ACTIVE, FCTL_GETPANELINFO, 0, (LONG_PTR)&pi);
	if (pi.PanelType != PTYPE_FILEPANEL || pi.Plugin) {
		ShowMessage(FMSG_WARNING, {GetMsg(MNotFilePanel)});
		return;
	}

	const bool selected = pi.SelectedItemsNumber > 0;
	const int count = selected ? pi.SelectedItemsNumber : 1;

	if (!selected) {
		const std::wstring name = GetItemName(false, 0);
		if (name.empty() || name == L".." || name == L".") {
			ShowMessage(FMSG_WARNING, {GetMsg(MNoFile), GetMsg(MNoFileHint)});
			return;
		}
	}

	std::wstring tpl = g_template;
	int start = g_start;
	if (!AskTemplate(count, tpl, start))
		return;

	const std::wstring dir = GetPanelDir();
	std::wstring prefix = dir;
	if (!prefix.empty() && prefix.back() != L'/')
		prefix += L'/';

	int renamed = 0, unchanged = 0, failed = 0;
	for (int i = 0; i < count; ++i) {
		const std::wstring name = GetItemName(selected, i);
		if (name.empty() || name == L".." || name == L".")
			continue;

		std::wstring base, ext;
		SplitName(name, base, ext);
		const std::wstring newname = ExpandTemplate(tpl, base, ext, start + i);

		if (newname == name) {
			++unchanged;
			continue;
		}
		if (newname.empty() || newname == L"." || newname == L".."
				|| newname.find(L'/') != std::wstring::npos) {
			++failed;
			continue;
		}

		const std::wstring from = prefix + name;
		const std::wstring to = prefix + newname;
		if (MoveFile(from.c_str(), to.c_str()))
			++renamed;
		else
			++failed;
	}

	g_template = tpl;
	g_start = start;
	KeyFileHelper kfh(INI_LOCATION);
	kfh.SetString(INI_SECTION, "Template", tpl.c_str());
	kfh.SetInt(INI_SECTION, "StartNumber", start);

	g_info.Control(PANEL_ACTIVE, FCTL_UPDATEPANEL, 0, 0);
	g_info.Control(PANEL_ACTIVE, FCTL_REDRAWPANEL, 0, 0);

	std::vector<std::wstring> lines;
	lines.push_back(std::wstring(GetMsg(MRenamed)) + L" " + std::to_wstring(renamed));
	if (unchanged)
		lines.push_back(std::wstring(GetMsg(MUnchanged)) + L" " + std::to_wstring(unchanged));
	if (failed)
		lines.push_back(std::wstring(GetMsg(MFailed)) + L" " + std::to_wstring(failed));
	ShowMessage(failed ? FMSG_WARNING : 0, lines);
}

SHAREDSYMBOL void WINAPI SetStartupInfoW(const struct PluginStartupInfo *Info)
{
	g_info = *Info;
	g_fsf = *Info->FSF;
	g_info.FSF = &g_fsf;

	KeyFileReadSection kfh(INI_LOCATION, INI_SECTION);
	wchar_t buf[512];
	kfh.GetChars(buf, sizeof(buf) / sizeof(buf[0]), "Template", L"[N].[E]");
	g_template = buf;
	g_start = kfh.GetInt("StartNumber", 1);
	if (g_start < 0)
		g_start = 1;
}

SHAREDSYMBOL void WINAPI GetPluginInfoW(struct PluginInfo *Info)
{
	Info->StructSize = sizeof(*Info);
	Info->Flags = 0;
	static const wchar_t *menu_strings[1];
	menu_strings[0] = GetMsg(MMenu);
	Info->PluginMenuStrings = menu_strings;
	Info->PluginMenuStringsNumber = 1;
	Info->PluginConfigStrings = nullptr;
	Info->PluginConfigStringsNumber = 0;
}

SHAREDSYMBOL HANDLE WINAPI OpenPluginW(int OpenFrom, INT_PTR Item)
{
	if (OpenFrom == OPEN_PLUGINSMENU)
		RenameFiles();
	return INVALID_HANDLE_VALUE;
}

SHAREDSYMBOL int WINAPI GetMinFarVersionW()
{
	return FARMANAGERVERSION;
}
