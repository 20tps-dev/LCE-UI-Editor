#include "Panels.h"

#include "DocumentForm.h"
#include "../app/Util.h"

#include <algorithm>

namespace
{

const uint8_t kActionTypes[] = { fui::Action_Stop, fui::Action_GotoAndStop, fui::Action_GotoAndPlay, fui::Action_Call };

int actionChoice(uint8_t type)
{
	for (int i = 0; i < 4; ++i)
	{
		if (kActionTypes[i] == type)
			return i;
	}
	return 4;
}

class ActionsPanel : public DocumentForm
{
public:
	ActionsPanel() : DocumentForm(L"actions", L"Actions") {}

	SIZE preferredSize() const override { return { 420, 300 }; }

protected:
	void build() override
	{
		Document *doc = app().document();
		if (!doc)
		{
			row();
			label(L"No document open.", 0, theme::TextDim);
			return;
		}
		fui::Timeline &timeline = doc->timeline();
		std::wstring context = widen(doc->contextName((int)doc->contexts.size()));
		section(L"ACTIONS - " + context);
		if (!expanded())
			return;
		if (timeline.actions.empty())
		{
			row();
			label(L"This timeline has no actions.", 0, theme::TextDim);
		}
		std::vector<int> order(timeline.actions.size());
		for (int i = 0; i < (int)order.size(); ++i)
			order[i] = i;
		std::stable_sort(order.begin(), order.end(), [&timeline](int a, int b) { return timeline.actions[a].frameIndex < timeline.actions[b].frameIndex; });
		for (int index : order)
			buildAction(*doc, index);
		row();
		button(L"Add Action at Frame " + std::to_wstring(doc->frame + 1), [doc]() {
			app().beginEdit();
			fui::TimelineAction action = {};
			action.actionType = fui::Action_Stop;
			action.frameIndex = (int16_t)doc->frame;
			doc->timeline().actions.push_back(action);
			app().edited(Change_Frame);
		}, theme::scale(170), theme::Glyph::Plus);
	}

private:
	void buildAction(Document &doc, int index)
	{
		fui::TimelineAction &action = doc.timeline().actions[index];
		bool current = action.frameIndex == doc.frame;
		row();
		label(L"#" + std::to_wstring(index), theme::scale(28), current ? theme::HotText : theme::TextDim, current ? theme::boldFont() : nullptr);
		std::vector<std::wstring> types = { L"stop", L"gotoAndStop", L"gotoAndPlay", L"call" };
		int selected = actionChoice(action.actionType);
		if (selected == 4)
			types.push_back(L"0x" + hex(action.actionType));
		choice(L"", types, selected, [&doc, index](int value) {
			if (value < 4)
			{
				doc.timeline().actions[index].actionType = kActionTypes[value];
				app().edited(Change_Frame);
			}
		}, theme::scale(110));
		number(L"Frame", action.frameIndex + 1, { 1, 1, 32767, 0 }, [&doc, index](double value) {
			doc.timeline().actions[index].frameIndex = (int16_t)(value - 1);
			app().edited(Change_Frame);
		});
		button(L"", [&doc, index]() {
			app().beginEdit();
			std::vector<fui::TimelineAction> &actions = doc.timeline().actions;
			actions.erase(actions.begin() + index);
			app().edited(Change_Frame);
		}, theme::scale(24), theme::Glyph::Trash);
		hint(L"Delete action");
		indent(theme::scale(28));
		row();
		text(L"Arg 1", widen(fui::fixedString(action.strArg0)), [&doc, index](const std::wstring &value) {
			fui::setFixedString(doc.timeline().actions[index].strArg0, narrow(value));
			app().edited(Change_Frame);
		});
		row();
		text(L"Arg 2", widen(fui::fixedString(action.strArg1)), [&doc, index](const std::wstring &value) {
			fui::setFixedString(doc.timeline().actions[index].strArg1, narrow(value));
			app().edited(Change_Frame);
		});
		row();
		number(L"Unknown", action.unknown, { 1, 0, 255, 0 }, [&doc, index](double value) {
			doc.timeline().actions[index].unknown = (uint8_t)value;
			app().edited(Change_Frame);
		});
		button(L"Go to Frame", [&doc, index]() {
			app().stopPlayback();
			doc.setFrame(doc.timeline().actions[index].frameIndex);
			app().notify(Change_Frame);
		}, theme::scale(90));
		indent(0);
		spacer(theme::scale(4));
	}

	static std::wstring hex(uint8_t value)
	{
		const wchar_t digits[] = L"0123456789ABCDEF";
		return std::wstring(1, digits[value >> 4]) + digits[value & 15];
	}
};

}

std::unique_ptr<Panel> createActionsPanel()
{
	return std::unique_ptr<Panel>(new ActionsPanel());
}
