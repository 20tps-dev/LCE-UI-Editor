#include "Panels.h"
#include "DocumentForm.h"

#include "../app/Commands.h"
#include "../app/Util.h"
#include "../fui/Swf.h"
#include "../fui/TimelineEdit.h"
#include "../render/Renderer.h"

#include <algorithm>
#include <cmath>
#include <ctime>

namespace
{

enum ColorStyle
{
	Style_None,
	Style_Brightness,
	Style_Tint,
	Style_Alpha,
	Style_Advanced,
};

bool approx(float a, float b)
{
	return std::fabs(a - b) < 0.0005f;
}

ColorStyle classify(const fui::ColorTransform &ct)
{
	if (ct.isIdentity())
		return Style_None;
	bool rgbIdentity = approx(ct.redMult, 1.0f) && approx(ct.greenMult, 1.0f) && approx(ct.blueMult, 1.0f) && approx(ct.redAdd, 0.0f) &&
		approx(ct.greenAdd, 0.0f) && approx(ct.blueAdd, 0.0f);
	bool alphaIdentity = approx(ct.alphaMult, 1.0f) && approx(ct.alphaAdd, 0.0f);
	if (rgbIdentity && approx(ct.alphaAdd, 0.0f))
		return Style_Alpha;
	if (!alphaIdentity)
		return Style_Advanced;
	bool sameMult = approx(ct.redMult, ct.greenMult) && approx(ct.redMult, ct.blueMult);
	bool sameAdd = approx(ct.redAdd, ct.greenAdd) && approx(ct.redAdd, ct.blueAdd);
	if (sameMult && sameAdd && approx(ct.redAdd, 0.0f) && ct.redMult < 1.0f)
		return Style_Brightness;
	if (sameMult && sameAdd && approx(ct.redMult, 1.0f - ct.redAdd) && ct.redAdd > 0.0f)
		return Style_Brightness;
	if (sameMult && ct.redMult <= 1.0f)
		return Style_Tint;
	return Style_Advanced;
}

float brightnessOf(const fui::ColorTransform &ct)
{
	if (approx(ct.redAdd, 0.0f))
		return ct.redMult - 1.0f;
	return ct.redAdd;
}

fui::ColorTransform brightness(float amount)
{
	fui::ColorTransform ct = fui::ColorTransform::identity();
	if (amount < 0.0f)
	{
		ct.redMult = ct.greenMult = ct.blueMult = 1.0f + amount;
	}
	else
	{
		ct.redMult = ct.greenMult = ct.blueMult = 1.0f - amount;
		ct.redAdd = ct.greenAdd = ct.blueAdd = amount;
	}
	return ct;
}

fui::ColorTransform tint(COLORREF color, float amount)
{
	fui::ColorTransform ct = fui::ColorTransform::identity();
	ct.redMult = ct.greenMult = ct.blueMult = 1.0f - amount;
	ct.redAdd = GetRValue(color) * amount / 255.0f;
	ct.greenAdd = GetGValue(color) * amount / 255.0f;
	ct.blueAdd = GetBValue(color) * amount / 255.0f;
	return ct;
}

COLORREF tintColor(const fui::ColorTransform &ct)
{
	float amount = 1.0f - ct.redMult;
	if (amount <= 0.0f)
		return RGB(255, 255, 255);
	auto channel = [amount](float add) { return (BYTE)std::max(0.0f, std::min(255.0f, add * 255.0f / amount + 0.5f)); };
	return RGB(channel(ct.redAdd), channel(ct.greenAdd), channel(ct.blueAdd));
}

std::wstring numberText(double value)
{
	wchar_t text[64];
	swprintf(text, 64, L"%g", value);
	return text;
}

const wchar_t *actionName(int type)
{
	switch (type)
	{
	case fui::Action_Stop: return L"stop";
	case fui::Action_GotoAndStop: return L"gotoAndStop";
	case fui::Action_GotoAndPlay: return L"gotoAndPlay";
	case fui::Action_Call: return L"call";
	default: return L"unknown";
	}
}

class PropertiesPanel : public DocumentForm
{
public:
	PropertiesPanel() : DocumentForm(L"properties", L"Properties") {}

	SIZE preferredSize() const override { return { 280, 420 }; }

protected:
	void build() override
	{
		Document *doc = app().document();
		if (!doc)
		{
			section(L"PROPERTIES");
			label(L"No document open.", 0, theme::TextDim);
			return;
		}
		switch (doc->selectionKind)
		{
		case SelectionKind::Instances:
			if (doc->selection.size() == 1 && doc->childAtDepth(doc->selection[0]))
				buildInstance(*doc, *doc->childAtDepth(doc->selection[0]));
			else
				buildMultiple(*doc);
			break;
		case SelectionKind::Frame:
			buildFrame(*doc);
			break;
		case SelectionKind::LibraryItem:
			buildLibraryItem(*doc, doc->libraryItem);
			break;
		default:
			if (doc->currentTimeline() == 0)
				buildDocument(*doc);
			else
				buildSymbolContext(*doc);
			break;
		}
	}

private:
	void header(const std::wstring &title, theme::Glyph icon, const std::wstring &detail)
	{
		row();
		label(title, 0, theme::Text, theme::boldFont());
		row();
		label(detail, 0, theme::TextDim);
		(void)icon;
		spacer(theme::scale(4));
	}

	void buildDocument(Document &doc)
	{
		fui::Header &h = doc.file.header;
		header(L"Document", theme::Glyph::Library, widen(doc.displayName()));

		section(L"PUBLISH");
		if (expanded())
		{
			row();
			value(L"Format:", widen(fui::formatName(doc.format)));
			if (doc.format == fui::SourceFormat::Fui)
			{
				row();
				text(L"Source SWF:", widen(fui::fixedString(h.swfFileName)), [&doc](const std::wstring &value) {
					fui::setFixedString(doc.file.header.swfFileName, narrow(value));
					app().edited(Change_Document);
				});
				row();
				number(L"Version:", h.version, { 1, 0, 255, 0 }, [&doc](double value) {
					doc.file.header.version = (uint8_t)value;
					app().edited(Change_Document);
				});
				row();
				text(L"Signature:", widen(std::string(h.signature, 3)), [&doc](const std::wstring &value) {
					std::string signature = narrow(value);
					signature.resize(3, ' ');
					memcpy(doc.file.header.signature, signature.data(), 3);
					app().edited(Change_Document);
				});
				row();
				value(L"Byte order:", doc.file.bigEndian ? L"Big endian" : L"Little endian");
			}
			else if (doc.format == fui::SourceFormat::Swf && doc.file.swf)
			{
				row();
				value(L"SWF version:", std::to_wstring(doc.file.swf->version));
				row();
				value(L"Compression:", doc.file.swf->compression == 'F' ? L"None" : L"zlib");
				row();
				value(L"Movie rate:", numberText(doc.file.swf->frameRate / 256.0) + L" fps");
			}
			row();
			value(L"Library name:", widen(doc.libraryName()));
			if (doc.fromArchive())
			{
				row();
				value(L"Archive:", fileNameOf(doc.archivePath));
				row();
				value(L"Entry:", widen(doc.archiveEntry));
			}
			else if (!doc.path.empty())
			{
				row();
				value(L"File:", doc.path);
			}
		}

		section(L"PROPERTIES");
		if (expanded())
		{
			row();
			number(L"FPS:", app().frameRate(), { 0.5, 1, 120, 2 }, [](double value) {
				app().setFrameRate(value);
				app().notify(Change_View);
			});
			row();
			label(L"Size:", theme::scale(52));
			number(L"W:", h.frameSize.width(), { 1, 1, 100000, 1 }, [&doc](double value) { setStage(doc, -1, -1, (float)value, -1); });
			number(L"H:", h.frameSize.height(), { 1, 1, 100000, 1 }, [&doc](double value) { setStage(doc, -1, -1, -1, (float)value); });
			row();
			label(L"Origin:", theme::scale(52));
			number(L"X:", h.frameSize.minX, {}, [&doc](double value) { setStage(doc, (float)value, -1, -1, -1); });
			number(L"Y:", h.frameSize.minY, {}, [&doc](double value) { setStage(doc, -1, (float)value, -1, -1); });
			row();
			button(L"Document Settings...", [] { app().command(Cmd_DocumentSettings); });
		}

		section(L"HEADER", true);
		if (expanded())
		{
			if (doc.format == fui::SourceFormat::Fui)
			{
				row();
				number(L"Unknown:", h.unknown, { 1, 0, 4294967295.0, 0 }, [&doc](double value) {
					doc.file.header.unknown = (uint32_t)value;
					app().edited(Change_Document);
				});
				row();
				number(L"Content size:", h.contentSize, { 1, 0, 4294967295.0, 0 }, [&doc](double value) {
					doc.file.header.contentSize = (uint32_t)value;
					app().edited(Change_Document);
				});
			}
			const fui::File &f = doc.file;
			const std::pair<const wchar_t *, size_t> counts[] = {
				{ L"Timelines:", f.timelines.size() },
				{ L"Event names:", f.eventNames.size() },
				{ L"Shapes:", f.shapes.size() },
				{ L"References:", f.references.size() },
				{ L"Edit texts:", f.edittexts.size() },
				{ L"Symbols:", f.symbols.size() },
				{ L"Bitmaps:", f.bitmaps.size() },
				{ L"Font names:", f.fontNames.size() },
				{ L"Imports:", f.importAssets.size() },
			};
			for (const auto &entry : counts)
			{
				row();
				value(entry.first, std::to_wstring(entry.second));
			}
			row();
			value(L"Image data:", formatBytes(f.imageBlobSize()));
			row();
			button(L"Dump Header to Output", [] { app().command(Cmd_DumpHeader); });
		}

		section(doc.format == fui::SourceFormat::Swf ? L"SWF HISTORY" : L"FUI HISTORY", true);
		if (expanded())
		{
			if (doc.history.empty())
			{
				row();
				label(L"Not saved in this session.", 0, theme::TextDim);
			}
			for (auto it = doc.history.rbegin(); it != doc.history.rend(); ++it)
			{
				wchar_t stamp[64];
				tm local = {};
				localtime_s(&local, &it->time);
				wcsftime(stamp, 64, L"%Y-%m-%d %H:%M:%S", &local);
				row();
				value(stamp, formatBytes(it->size));
			}
		}
	}

	static void setStage(Document &doc, float x, float y, float width, float height)
	{
		fui::Rect &frame = doc.file.header.frameSize;
		fui::Rect size = frame;
		if (x != -1)
			size.minX = x;
		if (y != -1)
			size.minY = y;
		size.maxX = size.minX + (width != -1 ? width : frame.width());
		size.maxY = size.minY + (height != -1 ? height : frame.height());
		fui::Rect &root = doc.file.timelines[0].record.rect;
		if (memcmp(&root, &frame, sizeof(root)) == 0)
			root = size;
		frame = size;
		app().edited(Change_View);
	}

	void buildSymbolContext(Document &doc)
	{
		const fui::Timeline &timeline = doc.timeline();
		header(L"Symbol", theme::Glyph::Timeline, widen(doc.contextName((int)doc.contexts.size() - 1)));
		section(L"SYMBOL");
		if (expanded())
		{
			row();
			value(L"Timeline:", std::to_wstring(doc.currentTimeline()));
			row();
			value(L"Frames:", std::to_wstring(timeline.frames.size()));
			row();
			value(L"Actions:", std::to_wstring(timeline.actions.size()));
			row();
			value(L"Layers:", std::to_wstring(doc.layers().size()));
			rectFields(L"BOUNDS", doc.timeline().record.rect, [&doc](const fui::Rect &rect) {
				doc.timeline().record.rect = rect;
				app().edited(Change_View);
			});
			row();
			button(L"Back to Scene", [] { app().command(Cmd_EditDocument); });
		}
	}

	void rectFields(const std::wstring &caption, const fui::Rect &rect, std::function<void(const fui::Rect &)> commit)
	{
		row();
		label(caption, 0, theme::TextDim);
		row();
		number(L"Left:", rect.minX, {}, [rect, commit](double v) { fui::Rect r = rect; r.minX = (float)v; commit(r); });
		number(L"Right:", rect.maxX, {}, [rect, commit](double v) { fui::Rect r = rect; r.maxX = (float)v; commit(r); });
		row();
		number(L"Top:", rect.minY, {}, [rect, commit](double v) { fui::Rect r = rect; r.minY = (float)v; commit(r); });
		number(L"Bottom:", rect.maxY, {}, [rect, commit](double v) { fui::Rect r = rect; r.maxY = (float)v; commit(r); });
	}

	void buildMultiple(Document &doc)
	{
		header(L"Mixed", theme::Glyph::Shape, std::to_wstring(doc.selection.size()) + L" instances selected");
		positionSection(doc);
	}

	void positionSection(Document &doc)
	{
		section(L"POSITION AND SIZE");
		if (!expanded())
			return;
		fui::Rect bounds = edits::selectionBounds(doc, app().renderer());
		bool locked = m_constrain;
		row();
		number(L"X:", bounds.minX, {}, [&doc, bounds](double v) { setSelectionBounds(doc, (float)v, bounds.minY, bounds.width(), bounds.height()); app().edited(Change_Content); });
		number(L"Y:", bounds.minY, {}, [&doc, bounds](double v) { setSelectionBounds(doc, bounds.minX, (float)v, bounds.width(), bounds.height()); app().edited(Change_Content); });
		row();
		number(L"W:", bounds.width(), { 1, 0.1, 100000, 1 }, [&doc, bounds, locked](double v) {
			float h = locked && bounds.width() > 0.0f ? bounds.height() * (float)v / bounds.width() : bounds.height();
			setSelectionBounds(doc, bounds.minX, bounds.minY, (float)v, h);
			app().edited(Change_Content);
		});
		number(L"H:", bounds.height(), { 1, 0.1, 100000, 1 }, [&doc, bounds, locked](double v) {
			float w = locked && bounds.height() > 0.0f ? bounds.width() * (float)v / bounds.height() : bounds.width();
			setSelectionBounds(doc, bounds.minX, bounds.minY, w, (float)v);
			app().edited(Change_Content);
		});
		row();
		check(L"Constrain proportions", m_constrain, [this](bool v) { m_constrain = v; rebuild(); });
	}

	void buildInstance(Document &doc, fui::Instance &instance)
	{
		int depth = instance.depth;
		std::wstring kind = instance.isMissing() ? L"Missing Symbol" : widen(fui::objectTypeName(instance.object.type));
		std::wstring of = instance.isMissing() ? widen(instance.missingName) : widen(instance.object.file->objectDisplayName(instance.object.type, instance.object.index));
		header(kind, theme::Glyph::Timeline, L"Instance of: " + of);

		section(L"INSTANCE");
		if (expanded())
		{
			row();
			text(L"Name:", widen(instance.name), [&doc, depth](const std::wstring &value) {
				edits::setInstanceName(doc, depth, narrow(value));
				app().edited(Change_Content | Change_Frame);
			});
			row();
			value(L"Instance of:", of);
			if (!instance.isMissing() && instance.object.file != &doc.file)
			{
				row();
				int library = doc.libraries.indexOf(instance.object.file);
				value(L"Library:", library >= 0 ? widen(doc.libraries.label(doc.libraries.library(library))) : L"(external)");
			}
			if (instance.isTimeline())
			{
				row();
				value(L"Frames:", std::to_wstring(instance.frameCount()));
				if (instance.object.file == &doc.file)
				{
					row();
					int index = instance.object.index;
					button(L"Edit Symbol", [index] { app().editSymbol(index); });
				}
			}
		}

		positionSection(doc);

		section(L"TRANSFORM", true);
		if (expanded())
		{
			fui::Matrix m = instance.matrix;
			auto commitMatrix = [&doc, depth](const fui::Matrix &matrix) {
				edits::setMatrix(doc, depth, matrix);
				app().edited(Change_Content);
			};
			row();
			number(L"Reg X:", m.translateX, {}, [m, commitMatrix](double v) { fui::Matrix r = m; r.translateX = (float)v; commitMatrix(r); });
			number(L"Reg Y:", m.translateY, {}, [m, commitMatrix](double v) { fui::Matrix r = m; r.translateY = (float)v; commitMatrix(r); });
			row();
			number(L"a:", m.scaleX, { 0.01, -1000, 1000, 4 }, [m, commitMatrix](double v) { fui::Matrix r = m; r.scaleX = (float)v; commitMatrix(r); });
			number(L"b:", m.rotateSkew0, { 0.01, -1000, 1000, 4 }, [m, commitMatrix](double v) { fui::Matrix r = m; r.rotateSkew0 = (float)v; commitMatrix(r); });
			row();
			number(L"c:", m.rotateSkew1, { 0.01, -1000, 1000, 4 }, [m, commitMatrix](double v) { fui::Matrix r = m; r.rotateSkew1 = (float)v; commitMatrix(r); });
			number(L"d:", m.scaleY, { 0.01, -1000, 1000, 4 }, [m, commitMatrix](double v) { fui::Matrix r = m; r.scaleY = (float)v; commitMatrix(r); });
		}

		colorEffect(doc, instance);

		section(L"DISPLAY");
		if (expanded())
		{
			row();
			value(L"Depth:", std::to_wstring(depth));
			row();
			number(L"Clip depth:", instance.clipDepth, { 1, 0, 65535, 0 }, [&doc, depth](double v) {
				edits::setClipDepth(doc, depth, (int)v);
				app().edited(Change_Content | Change_Frame);
			});
			fui::TimelineEvent *place = edits::placement(doc, depth);
			row();
			number(L"Ratio:", instance.ratio, { 1, 0, 255, 0 }, [&doc, depth](double v) {
				if (fui::TimelineEvent *event = edits::placement(doc, depth))
				{
					event->ratio = (uint8_t)v;
					app().edited(Change_Content);
				}
			}, place != nullptr);
			row();
			number(L"Event type:", place ? place->eventType : 0, { 1, 0, 255, 0 }, [&doc, depth](double v) {
				if (fui::TimelineEvent *event = edits::placement(doc, depth))
				{
					event->eventType = (uint8_t)v;
					app().edited(Change_Content);
				}
			}, place != nullptr);
			row();
			value(L"Flags:", flagsText(instance.flags));
			fui::Color c = fui::colorFromFile(instance.color);
			row();
			value(L"Event color:", L"#" + hex(c.r) + hex(c.g) + hex(c.b) + hex(c.a));
		}

		if (fui::EditText *edit = ownEditText(doc, &instance))
			textSection(doc, *edit);
		else if (!instance.isMissing() && instance.object.type == fui::ObjectType::EditText)
			readOnlyText(instance);
	}

	static std::wstring hex(uint8_t value)
	{
		wchar_t text[4];
		swprintf(text, 4, L"%02X", value);
		return text;
	}

	static std::wstring flagsText(uint8_t flags)
	{
		std::wstring text;
		const std::pair<uint8_t, const wchar_t *> names[] = {
			{ fui::Event_Place, L"Place" },
			{ fui::Event_Remove, L"Remove" },
			{ fui::Event_Matrix, L"Matrix" },
			{ fui::Event_ColorTransform, L"Color" },
		};
		for (const auto &entry : names)
		{
			if (!(flags & entry.first))
				continue;
			if (!text.empty())
				text += L", ";
			text += entry.second;
		}
		return text.empty() ? L"None" : text;
	}

	void colorEffect(Document &doc, fui::Instance &instance)
	{
		section(L"COLOR EFFECT");
		if (!expanded())
			return;
		int depth = instance.depth;
		fui::ColorTransform ct = instance.colorTransform;
		ColorStyle style = classify(ct);
		auto commit = [&doc, depth](const fui::ColorTransform &value) {
			edits::setColorTransform(doc, depth, value);
			app().edited(Change_Content);
		};
		row();
		choice(L"Style:", { L"None", L"Brightness", L"Tint", L"Alpha", L"Advanced" }, style, [ct, commit](int selected) {
			fui::ColorTransform next = fui::ColorTransform::identity();
			switch (selected)
			{
			case Style_Brightness: next = brightness(0.0f); break;
			case Style_Tint: next = tint(RGB(255, 255, 255), 0.0f); break;
			case Style_Alpha: next.alphaMult = ct.alphaMult; break;
			case Style_Advanced: next = ct; break;
			default: break;
			}
			commit(next);
		}, theme::scale(110));

		switch (style)
		{
		case Style_Brightness:
			row();
			number(L"Bright:", brightnessOf(ct) * 100.0, { 1, -100, 100, 0, L"%" }, [commit](double v) { commit(brightness((float)v / 100.0f)); });
			break;
		case Style_Tint:
		{
			COLORREF color = tintColor(ct);
			float amount = 1.0f - ct.redMult;
			row();
			swatch(L"Tint:", color, [commit, amount](COLORREF c) { commit(tint(c, amount)); });
			number(L"", amount * 100.0, { 1, 0, 100, 0, L"%" }, [commit, color](double v) { commit(tint(color, (float)v / 100.0f)); });
			row();
			number(L"Red:", GetRValue(color), { 1, 0, 255, 0 }, [commit, color, amount](double v) { commit(tint(RGB((int)v, GetGValue(color), GetBValue(color)), amount)); });
			number(L"Green:", GetGValue(color), { 1, 0, 255, 0 }, [commit, color, amount](double v) { commit(tint(RGB(GetRValue(color), (int)v, GetBValue(color)), amount)); });
			row();
			number(L"Blue:", GetBValue(color), { 1, 0, 255, 0 }, [commit, color, amount](double v) { commit(tint(RGB(GetRValue(color), GetGValue(color), (int)v), amount)); });
			break;
		}
		case Style_Alpha:
			row();
			number(L"Alpha:", ct.alphaMult * 100.0, { 1, 0, 100, 0, L"%" }, [commit, ct](double v) {
				fui::ColorTransform next = ct;
				next.alphaMult = (float)v / 100.0f;
				commit(next);
			});
			break;
		case Style_Advanced:
		{
			struct Channel
			{
				const wchar_t *name;
				float fui::ColorTransform::*mult;
				float fui::ColorTransform::*add;
			};
			const Channel channels[] = {
				{ L"Alpha", &fui::ColorTransform::alphaMult, &fui::ColorTransform::alphaAdd },
				{ L"Red", &fui::ColorTransform::redMult, &fui::ColorTransform::redAdd },
				{ L"Green", &fui::ColorTransform::greenMult, &fui::ColorTransform::greenAdd },
				{ L"Blue", &fui::ColorTransform::blueMult, &fui::ColorTransform::blueAdd },
			};
			for (const Channel &channel : channels)
			{
				auto mult = channel.mult;
				auto add = channel.add;
				row();
				number(std::wstring(channel.name) + L":", ct.*mult * 100.0, { 1, -1000, 1000, 0, L"%" }, [commit, ct, mult](double v) {
					fui::ColorTransform next = ct;
					next.*mult = (float)v / 100.0f;
					commit(next);
				});
				number(L"+", ct.*add * 255.0, { 1, -255, 255, 0 }, [commit, ct, add](double v) {
					fui::ColorTransform next = ct;
					next.*add = (float)v / 255.0f;
					commit(next);
				});
			}
			break;
		}
		default:
			break;
		}
	}

	std::vector<std::wstring> fontOptions(const fui::File &file, int fontId, int &selected)
	{
		std::vector<std::wstring> options;
		selected = -1;
		for (size_t i = 0; i < file.fontNames.size(); ++i)
		{
			if (file.fontNames[i].id == fontId)
				selected = (int)i;
			options.push_back(std::to_wstring(file.fontNames[i].id) + L": " + widen(fui::fixedString(file.fontNames[i].fontName)));
		}
		if (selected < 0)
		{
			selected = (int)options.size();
			options.push_back(std::to_wstring(fontId) + L": (not in this file)");
		}
		return options;
	}

	void textSection(Document &doc, fui::EditText &edit)
	{
		int index = (int)(&edit - doc.file.edittexts.data());
		auto get = [&doc, index]() -> fui::EditText & { return doc.file.edittexts[index]; };
		section(L"TEXT");
		if (expanded())
		{
			row();
			label(L"HTML text:", 0, theme::TextDim);
			row();
			multiline(widen(fui::fixedString(edit.htmlTextFormat)), 4, [get](const std::wstring &value) {
				fui::setFixedString(get().htmlTextFormat, narrow(value));
				app().edited(Change_Content);
			});
			row();
			int selected = 0;
			std::vector<std::wstring> fonts = fontOptions(doc.file, edit.fontId, selected);
			std::vector<int> ids;
			for (const fui::FontName &font : doc.file.fontNames)
				ids.push_back(font.id);
			choice(L"Font:", fonts, selected, [get, ids](int picked) {
				if (picked < (int)ids.size())
				{
					get().fontId = ids[picked];
					app().edited(Change_Content);
				}
			});
			row();
			number(L"Size:", edit.fontScale, { 0.5, 0, 1000, 2 }, [get](double v) {
				get().fontScale = (float)v;
				app().edited(Change_Content);
			});
			row();
			swatch(L"Color:", toColorRef(edit.color), [get](COLORREF c) {
				get().color = fromColorRef(c, get().color);
				app().edited(Change_Content);
			});
			fui::Color color = fui::colorFromFile(edit.color);
			number(L"Alpha:", color.a, { 1, 0, 255, 0 }, [get](double v) {
				fui::Color c = fui::colorFromFile(get().color);
				c.a = (uint8_t)v;
				get().color = fui::colorToFile(c);
				app().edited(Change_Content);
			});
			row();
			int align = edit.alignment == 1 ? 2 : edit.alignment == 2 ? 1 : edit.alignment == 0 ? 0 : 3;
			std::vector<std::wstring> aligns = { L"Left", L"Center", L"Right" };
			if (align == 3)
				aligns.push_back(L"Value " + std::to_wstring(edit.alignment));
			choice(L"Align:", aligns, align, [get](int picked) {
				if (picked > 2)
					return;
				get().alignment = picked == 0 ? 0 : picked == 1 ? 2 : 1;
				app().edited(Change_Content);
			});
			rectFields(L"Text box", edit.rect, [get](const fui::Rect &rect) {
				get().rect = rect;
				app().edited(Change_Content);
			});
		}
		section(L"TEXT ADVANCED", true);
		if (expanded())
		{
			struct Field
			{
				const wchar_t *name;
				int32_t fui::EditText::*member;
			};
			const Field fields[] = {
				{ L"Unknown:", &fui::EditText::unknown },
				{ L"Unknown 3:", &fui::EditText::unknown3 },
				{ L"Unknown 4:", &fui::EditText::unknown4 },
				{ L"Unknown 5:", &fui::EditText::unknown5 },
				{ L"Unknown 6:", &fui::EditText::unknown6 },
				{ L"Unknown 7:", &fui::EditText::unknown7 },
				{ L"Alignment:", &fui::EditText::alignment },
				{ L"Font id:", &fui::EditText::fontId },
			};
			for (const Field &field : fields)
			{
				auto member = field.member;
				row();
				number(field.name, edit.*member, { 1, -2147483648.0, 2147483647.0, 0 }, [get, member](double v) {
					get().*member = (int32_t)v;
					app().edited(Change_Content);
				});
			}
		}
	}

	void readOnlyText(fui::Instance &instance)
	{
		const fui::EditText &edit = instance.object.file->edittexts[instance.object.index];
		section(L"TEXT");
		if (!expanded())
			return;
		row();
		label(L"Defined in a library; open that file to edit.", 0, theme::TextDim);
		row();
		value(L"Text:", Renderer::editTextPlain(edit));
		row();
		value(L"Font id:", std::to_wstring(edit.fontId));
		row();
		value(L"Size:", numberText(edit.fontScale));
	}

	void buildFrame(Document &doc)
	{
		fui::Timeline &timeline = doc.timeline();
		int frameIndex = doc.frame;
		header(L"Frame", theme::Glyph::Flag, L"Frame " + std::to_wstring(frameIndex + 1) + L" of " + std::to_wstring(timeline.frames.size()));
		if (frameIndex >= (int)timeline.frames.size())
		{
			row();
			label(L"Beyond the last frame.", 0, theme::TextDim);
			return;
		}
		fui::Frame &frame = timeline.frames[frameIndex];

		section(L"LABEL");
		if (expanded())
		{
			row();
			text(L"Name:", widen(frame.label()), [&doc, frameIndex](const std::wstring &value) {
				fui::setFrameLabel(doc.timeline(), frameIndex, narrow(value));
				app().edited(Change_Frame);
			});
			row();
			value(L"Events:", std::to_wstring(frame.events.size()));
		}

		section(L"ACTIONS");
		if (expanded())
		{
			int count = 0;
			for (const fui::TimelineAction &action : timeline.actions)
			{
				if (action.frameIndex != frameIndex)
					continue;
				++count;
				std::wstring line = actionName(action.actionType);
				std::string arg0 = fui::fixedString(action.strArg0);
				std::string arg1 = fui::fixedString(action.strArg1);
				if (!arg0.empty() || !arg1.empty())
					line += L"(\"" + widen(arg0) + (arg1.empty() ? L"" : L"\", \"" + widen(arg1)) + L"\")";
				row();
				label(line);
			}
			if (!count)
			{
				row();
				label(L"No actions on this frame.", 0, theme::TextDim);
			}
			row();
			button(L"Open Actions", [] { app().command(Cmd_AddAction); }, 0, theme::Glyph::Flag);
		}

		int depth = doc.activeDepth;
		fui::EventLocation key = depth >= 0 ? fui::findKeyframe(timeline, depth, frameIndex) : fui::EventLocation();
		if (!key.valid() || key.frame != frameIndex)
			return;
		section(L"KEYFRAME EVENT", true);
		if (!expanded())
			return;
		fui::TimelineEvent &event = timeline.frames[key.frame].events[key.event];
		int eventIndex = key.event;
		auto get = [&doc, frameIndex, eventIndex]() -> fui::TimelineEvent & { return doc.timeline().frames[frameIndex].events[eventIndex]; };
		struct Field
		{
			const wchar_t *name;
			uint8_t fui::TimelineEvent::*member;
		};
		const Field fields[] = {
			{ L"Event type:", &fui::TimelineEvent::eventType },
			{ L"Flags:", &fui::TimelineEvent::flags },
			{ L"Object type:", &fui::TimelineEvent::objectType },
			{ L"Ratio:", &fui::TimelineEvent::ratio },
		};
		row();
		value(L"Depth:", std::to_wstring(event.depth));
		for (const Field &field : fields)
		{
			auto member = field.member;
			row();
			number(field.name, event.*member, { 1, 0, 255, 0 }, [get, member](double v) {
				get().*member = (uint8_t)v;
				app().edited(Change_Content | Change_Frame);
			});
		}
		row();
		number(L"Index:", event.index, { 1, 0, 65535, 0 }, [get](double v) {
			get().index = (uint16_t)v;
			app().edited(Change_Content | Change_Frame);
		});
		row();
		number(L"Name index:", event.nameIndex, { 1, -1, 32767, 0 }, [get](double v) {
			get().nameIndex = (int16_t)v;
			app().edited(Change_Content | Change_Frame);
		});
		row();
		value(L"Name:", event.nameIndex >= 0 ? widen(doc.file.eventName(event.nameIndex)) : L"(none)");
	}

	void buildLibraryItem(Document &doc, const LibraryItem &item)
	{
		if (!item.valid())
		{
			buildDocument(doc);
			return;
		}
		const fui::File &file = *item.file;
		bool own = &file == &doc.file;
		std::wstring name = item.symbol >= 0 ? widen(file.symbolName(item.symbol)) : widen(file.objectDisplayName(item.type, item.index));
		header(widen(fui::objectTypeName(item.type)), theme::Glyph::Library, name);

		section(L"ITEM");
		if (expanded())
		{
			row();
			if (own && item.symbol >= 0)
			{
				int symbol = item.symbol;
				text(L"Name:", name, [&doc, symbol](const std::wstring &value) {
					edits::renameSymbol(doc, symbol, narrow(value));
					app().edited(Change_Library);
				});
			}
			else
			{
				value(L"Name:", name);
			}
			row();
			value(L"Type:", widen(fui::objectTypeName(item.type)));
			row();
			value(L"Index:", std::to_wstring(item.index));
			row();
			if (own)
			{
				value(L"Source:", L"This document");
			}
			else
			{
				int library = doc.libraries.indexOf(&file);
				value(L"Source:", library >= 0 ? widen(doc.libraries.label(doc.libraries.library(library))) : L"(external)");
			}
		}

		switch (item.type)
		{
		case fui::ObjectType::Bitmap:
		{
			const fui::Bitmap &bitmap = file.bitmaps[item.index];
			section(L"BITMAP");
			if (!expanded())
				break;
			row();
			value(L"Format:", widen(fui::bitmapFormatName(bitmap.format)) + L" (" + std::to_wstring(bitmap.format) + L")");
			row();
			value(L"Size:", std::to_wstring(bitmap.width) + L" x " + std::to_wstring(bitmap.height));
			row();
			value(L"Data:", formatBytes(file.bitmapDataSize(item.index)));
			row();
			value(L"Offset:", std::to_wstring(bitmap.offset));
			row();
			value(L"Zlib offset:", std::to_wstring(bitmap.zlibDataOffset));
			int index = item.index;
			const fui::File *source = &file;
			row();
			button(L"Export...", [source, index] { app().exportBitmap(*source, index); }, 0, theme::Glyph::Folder);
			button(L"Replace...", [&doc, index] { app().replaceBitmap(doc, index); }, 0, theme::Glyph::Bitmap, own);
			break;
		}
		case fui::ObjectType::Timeline:
		{
			const fui::Timeline &timeline = file.timelines[item.index];
			section(L"SYMBOL");
			if (!expanded())
				break;
			row();
			value(L"Frames:", std::to_wstring(timeline.frames.size()));
			row();
			value(L"Actions:", std::to_wstring(timeline.actions.size()));
			row();
			value(L"Size:", numberText(timeline.record.rect.width()) + L" x " + numberText(timeline.record.rect.height()));
			if (own)
			{
				int index = item.index;
				row();
				button(L"Edit Symbol", [index] { app().editSymbol(index); }, 0, theme::Glyph::Timeline);
			}
			break;
		}
		case fui::ObjectType::Reference:
		{
			const fui::Reference &reference = file.references[item.index];
			section(L"REFERENCE");
			if (!expanded())
				break;
			row();
			value(L"Target:", widen(fui::fixedString(reference.name)));
			row();
			value(L"Symbol index:", std::to_wstring(reference.symbolIndex));
			row();
			value(L"Import index:", std::to_wstring(reference.fileIndex));
			row();
			value(L"Library:", widen(doc.libraries.importLabel(&file, reference.fileIndex)));
			fui::ObjectRef target = doc.libraries.resolveReference(&file, item.index);
			row();
			value(L"Resolved:", target.valid() ? widen(target.file->objectDisplayName(target.type, target.index)) : L"Missing");
			break;
		}
		case fui::ObjectType::EditText:
		{
			const fui::EditText &edit = file.edittexts[item.index];
			section(L"TEXT");
			if (!expanded())
				break;
			row();
			value(L"Text:", Renderer::editTextPlain(edit));
			row();
			value(L"Font id:", std::to_wstring(edit.fontId));
			row();
			value(L"Size:", numberText(edit.fontScale));
			break;
		}
		case fui::ObjectType::Shape:
		{
			section(L"SHAPE");
			if (!expanded())
				break;
			row();
			value(L"Components:", std::to_wstring(file.shapes[item.index].components.size()));
			fui::Rect bounds = file.shapes[item.index].record.rect;
			row();
			value(L"Size:", numberText(bounds.width()) + L" x " + numberText(bounds.height()));
			break;
		}
		default:
			break;
		}
	}

	bool m_constrain = true;
};

}

std::unique_ptr<Panel> createPropertiesPanel()
{
	return std::unique_ptr<Panel>(new PropertiesPanel());
}
