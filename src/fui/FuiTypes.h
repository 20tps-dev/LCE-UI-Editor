#pragma once

#include <cstdint>
#include <cstring>
#include <string>

namespace fui
{

enum class ObjectType : int32_t
{
	Stage = 0,
	Shape = 1,
	Timeline = 2,
	Bitmap = 3,
	Reference = 4,
	EditText = 5,
	CodeGenRect = 6,
};

enum EventFlags : uint8_t
{
	Event_Place = 0x1,
	Event_Remove = 0x2,
	Event_Matrix = 0x4,
	Event_ColorTransform = 0x8,
};

enum ActionType : uint8_t
{
	Action_Stop = 0x1e,
	Action_GotoAndStop = 0x1f,
	Action_GotoAndPlay = 0x20,
	Action_Call = 0x21,
};

#pragma pack(push, 4)

struct Rect
{
	float minX;
	float maxX;
	float minY;
	float maxY;

	float width() const { return maxX - minX; }
	float height() const { return maxY - minY; }
	bool empty() const { return minX == 0.0f && maxX == 0.0f && minY == 0.0f && maxY == 0.0f; }
};

struct RGBA
{
	uint8_t r;
	uint8_t g;
	uint8_t b;
	uint8_t a;
};

struct Matrix
{
	float scaleX;
	float rotateSkew0;
	float rotateSkew1;
	float scaleY;
	float translateX;
	float translateY;

	static Matrix identity() { return { 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f }; }
	static Matrix translation(float x, float y) { return { 1.0f, 0.0f, 0.0f, 1.0f, x, y }; }
	static Matrix scaling(float x, float y) { return { x, 0.0f, 0.0f, y, 0.0f, 0.0f }; }
	static Matrix rotation(float radians);

	Matrix operator*(const Matrix &rhs) const;
	bool operator==(const Matrix &rhs) const { return memcmp(this, &rhs, sizeof(Matrix)) == 0; }
	bool operator!=(const Matrix &rhs) const { return !(*this == rhs); }
	void apply(float x, float y, float &outX, float &outY) const;
	Matrix inverse() const;
	Rect transformRect(const Rect &rect) const;

	float xScale() const;
	float yScale() const;
	float rotationDegrees() const;
	float skewXDegrees() const;
	float skewYDegrees() const;
	static Matrix compose(float x, float y, float scaleX, float scaleY, float skewXDeg, float skewYDeg);
};

struct ColorTransform
{
	float redAdd;
	float greenAdd;
	float blueAdd;
	float alphaAdd;
	float redMult;
	float greenMult;
	float blueMult;
	float alphaMult;

	static ColorTransform identity() { return { 0, 0, 0, 0, 1, 1, 1, 1 }; }
	ColorTransform operator*(const ColorTransform &rhs) const;
	bool isIdentity() const;
};

struct Header
{
	uint8_t version;
	char signature[3];
	uint32_t unknown;
	uint32_t contentSize;
	char swfFileName[0x40];
	int32_t timelineCount;
	int32_t timelineEventNameCount;
	int32_t timelineActionCount;
	int32_t shapeCount;
	int32_t shapeComponentCount;
	int32_t vertCount;
	int32_t timelineFrameCount;
	int32_t timelineEventCount;
	int32_t referenceCount;
	int32_t edittextCount;
	int32_t symbolCount;
	int32_t bitmapCount;
	int32_t imagesSize;
	int32_t fontNameCount;
	int32_t importAssetCount;
	Rect frameSize;
};

struct TimelineRecord
{
	int32_t symbolIndex;
	int16_t frameIndex;
	int16_t frameCount;
	int16_t actionIndex;
	int16_t actionCount;
	Rect rect;
};

struct TimelineAction
{
	uint8_t actionType;
	uint8_t unknown;
	int16_t frameIndex;
	char strArg0[0x40];
	char strArg1[0x40];
};

struct ShapeRecord
{
	int32_t symbolIndex;
	int32_t componentIndex;
	int32_t componentCount;
	Rect rect;
};

struct FillStyle
{
	int32_t type;
	RGBA color;
	int32_t bitmapIndex;
	Matrix matrix;
};

struct ShapeComponentRecord
{
	FillStyle fill;
	int32_t vertIndex;
	int32_t vertCount;
};

struct Vert
{
	float x;
	float y;
};

struct FrameRecord
{
	char frameName[0x40];
	int32_t eventIndex;
	int32_t eventCount;
};

struct TimelineEvent
{
	uint8_t eventType;
	uint8_t flags;
	uint8_t objectType;
	uint8_t ratio;
	uint16_t depth;
	uint16_t index;
	uint16_t clipDepth;
	int16_t nameIndex;
	Matrix matrix;
	ColorTransform colorTransform;
	RGBA color;
};

struct EventName
{
	char name[0x40];
};

struct Reference
{
	int32_t symbolIndex;
	char name[0x40];
	int32_t fileIndex;
};

struct EditText
{
	int32_t unknown;
	Rect rect;
	int32_t fontId;
	float fontScale;
	RGBA color;
	int32_t alignment;
	int32_t unknown3;
	int32_t unknown4;
	int32_t unknown5;
	int32_t unknown6;
	int32_t unknown7;
	char htmlTextFormat[0x100];
};

struct FontName
{
	int32_t id;
	char fontName[0x100];
};

struct Symbol
{
	char name[0x40];
	int32_t objectType;
	int32_t index;
};

struct ImportAsset
{
	char name[0x40];
};

struct Bitmap
{
	int32_t symbolIndex;
	int32_t format;
	int32_t width;
	int32_t height;
	int32_t offset;
	int32_t size;
	int32_t zlibDataOffset;
	int32_t textureHandle;
};

#pragma pack(pop)

static_assert(sizeof(Header) == 0x98, "Header");
static_assert(sizeof(TimelineRecord) == 0x1c, "TimelineRecord");
static_assert(sizeof(TimelineAction) == 0x84, "TimelineAction");
static_assert(sizeof(ShapeRecord) == 0x1c, "ShapeRecord");
static_assert(sizeof(ShapeComponentRecord) == 0x2c, "ShapeComponentRecord");
static_assert(sizeof(Vert) == 0x8, "Vert");
static_assert(sizeof(FrameRecord) == 0x48, "FrameRecord");
static_assert(sizeof(TimelineEvent) == 0x48, "TimelineEvent");
static_assert(sizeof(EventName) == 0x40, "EventName");
static_assert(sizeof(Reference) == 0x48, "Reference");
static_assert(sizeof(EditText) == 0x138, "EditText");
static_assert(sizeof(FontName) == 0x104, "FontName");
static_assert(sizeof(Symbol) == 0x48, "Symbol");
static_assert(sizeof(ImportAsset) == 0x40, "ImportAsset");
static_assert(sizeof(Bitmap) == 0x20, "Bitmap");

template <size_t N>
inline std::string fixedString(const char (&field)[N])
{
	size_t length = 0;
	while (length < N && field[length] != '\0')
		++length;
	return std::string(field, length);
}

template <size_t N>
inline void setFixedString(char (&field)[N], const std::string &value)
{
	memset(field, 0, N);
	memcpy(field, value.data(), value.size() < N - 1 ? value.size() : N - 1);
}

struct Color
{
	uint8_t r, g, b, a;
};

inline Color colorFromFile(const RGBA &stored)
{
	return { stored.a, stored.b, stored.g, stored.r };
}

inline RGBA colorToFile(const Color &color)
{
	return { color.a, color.b, color.g, color.r };
}

const char *objectTypeName(ObjectType type);
const char *bitmapFormatName(int32_t format);
bool isJpegFormat(int32_t format);

}
