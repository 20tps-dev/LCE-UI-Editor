#pragma once

#include <windows.h>

#include <string>

namespace theme
{

extern const COLORREF AppBack;
extern const COLORREF MenuBar;
extern const COLORREF MenuHot;
extern const COLORREF MenuText;
extern const COLORREF PanelHeader;
extern const COLORREF PanelHeaderText;
extern const COLORREF TabHot;
extern const COLORREF PanelBody;
extern const COLORREF PanelBorder;
extern const COLORREF BevelLight;
extern const COLORREF BevelDark;
extern const COLORREF Text;
extern const COLORREF TextDim;
extern const COLORREF HotText;
extern const COLORREF FieldBack;
extern const COLORREF FieldBorder;
extern const COLORREF SectionBack;
extern const COLORREF ButtonFace;
extern const COLORREF ButtonPressed;
extern const COLORREF Selection;
extern const COLORREF SelectionText;
extern const COLORREF Pasteboard;
extern const COLORREF CellBack;
extern const COLORREF CellFifth;
extern const COLORREF CellGrid;
extern const COLORREF CellSpan;
extern const COLORREF CellSelected;
extern const COLORREF Playhead;
extern const COLORREF DockPreview;

enum class Glyph
{
	None,
	Arrow,
	Transform,
	Hand,
	Zoom,
	Eyedropper,
	Play,
	Pause,
	First,
	Last,
	Previous,
	Next,
	Plus,
	Minus,
	Trash,
	Folder,
	Eye,
	Lock,
	Collapsed,
	Expanded,
	Close,
	Menu,
	Search,
	Timeline,
	Bitmap,
	Shape,
	Text,
	Font,
	Reference,
	Library,
	AlignLeft,
	AlignCenterH,
	AlignRight,
	AlignTop,
	AlignCenterV,
	AlignBottom,
	DistributeH,
	DistributeV,
	MatchWidth,
	MatchHeight,
	Loop,
	Layer,
	Flag,
	Subselect,
	Lasso,
	Pen,
	Pencil,
	Line,
	Rectangle,
	Oval,
	Brush,
	Bucket,
	Eraser,
	Swap,
	Scene,
	Archive,
	Help,
	Info,
};

void initialize();
void shutdown();

int scale(int pixels);
HFONT uiFont();
HFONT boldFont();
HFONT smallFont();
HFONT monoFont();

void fill(HDC hdc, const RECT &rect, COLORREF color);
void gradient(HDC hdc, const RECT &rect, COLORREF top, COLORREF bottom);
COLORREF shade(COLORREF color, int delta);
void frame(HDC hdc, const RECT &rect, COLORREF color);
void line(HDC hdc, int x0, int y0, int x1, int y1, COLORREF color);
void bevel(HDC hdc, const RECT &rect, bool raised);
void text(HDC hdc, const std::wstring &value, RECT rect, COLORREF color, UINT format, HFONT font = nullptr);
int textWidth(HDC hdc, const std::wstring &value, HFONT font = nullptr);
void glyph(HDC hdc, Glyph which, const RECT &rect, COLORREF color);
void dottedUnderline(HDC hdc, int x0, int x1, int y, COLORREF color);
void picture(HDC hdc, int resource, const RECT &rect, BYTE alpha = 255);
SIZE pictureSize(int resource);

class Buffer
{
public:
	Buffer(HDC target, const RECT &rect);
	~Buffer();

	HDC dc() const { return m_dc; }

private:
	HDC m_target;
	HDC m_dc;
	HBITMAP m_bitmap;
	HGDIOBJ m_previous;
	RECT m_rect;
};

}
