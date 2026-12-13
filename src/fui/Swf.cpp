#include "Swf.h"

#include "Image.h"
#include "Tessellate.h"

#include "stb_image.h"
#include "stb_image_write.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <memory>

extern "C" unsigned char *stbi_zlib_compress(unsigned char *data, int data_len, int *out_len, int quality);

namespace fui
{

namespace
{

enum TagCode : uint16_t
{
	Tag_End = 0,
	Tag_ShowFrame = 1,
	Tag_DefineShape = 2,
	Tag_PlaceObject = 4,
	Tag_RemoveObject = 5,
	Tag_DefineBits = 6,
	Tag_JPEGTables = 8,
	Tag_SetBackgroundColor = 9,
	Tag_DefineFont = 10,
	Tag_DefineText = 11,
	Tag_DoAction = 12,
	Tag_DefineFontInfo = 13,
	Tag_DefineBitsLossless = 20,
	Tag_DefineBitsJPEG2 = 21,
	Tag_DefineShape2 = 22,
	Tag_PlaceObject2 = 26,
	Tag_RemoveObject2 = 28,
	Tag_DefineShape3 = 32,
	Tag_DefineText2 = 33,
	Tag_DefineBitsJPEG3 = 35,
	Tag_DefineBitsLossless2 = 36,
	Tag_DefineEditText = 37,
	Tag_DefineSprite = 39,
	Tag_FrameLabel = 43,
	Tag_DefineMorphShape = 46,
	Tag_DefineFont2 = 48,
	Tag_ExportAssets = 56,
	Tag_ImportAssets = 57,
	Tag_DoInitAction = 59,
	Tag_DefineFontInfo2 = 62,
	Tag_FileAttributes = 69,
	Tag_PlaceObject3 = 70,
	Tag_ImportAssets2 = 71,
	Tag_DoABC1 = 72,
	Tag_DefineFontAlignZones = 73,
	Tag_CSMTextSettings = 74,
	Tag_DefineFont3 = 75,
	Tag_SymbolClass = 76,
	Tag_Metadata = 77,
	Tag_DefineScalingGrid = 78,
	Tag_DoABC = 82,
	Tag_DefineShape4 = 83,
	Tag_DefineMorphShape2 = 84,
	Tag_DefineSceneAndFrameLabelData = 86,
	Tag_DefineFontName = 88,
	Tag_DefineBitsJPEG4 = 90,
	Tag_DefineFont4 = 91,
};


bool isDefinitionTag(uint16_t code)
{
	switch (code)
	{
	case 2: case 6: case 7: case 10: case 11: case 14: case 20: case 21: case 22: case 32: case 33: case 34: case 35: case 36: case 37:
	case 39: case 46: case 48: case 60: case 75: case 83: case 84: case 87: case 90: case 91:
		return true;
	default:
		return false;
	}
}

struct Hasher
{
	uint64_t value = 1469598103934665603ull;

	void bytes(const void *data, size_t size)
	{
		const uint8_t *p = static_cast<const uint8_t *>(data);
		for (size_t i = 0; i < size; ++i)
			value = (value ^ p[i]) * 1099511628211ull;
	}
	template <typename T>
	void put(const T &v) { bytes(&v, sizeof(T)); }
	void str(const std::string &s)
	{
		uint32_t n = (uint32_t)s.size();
		put(n);
		bytes(s.data(), s.size());
	}
};


struct ByteReader
{
	const uint8_t *data;
	size_t size;
	size_t pos = 0;
	bool bad = false;

	ByteReader(const uint8_t *d, size_t s) : data(d), size(s) {}

	bool has(size_t n) const { return pos + n <= size; }
	uint8_t u8()
	{
		if (!has(1)) { bad = true; return 0; }
		return data[pos++];
	}
	uint16_t u16()
	{
		if (!has(2)) { bad = true; pos = size; return 0; }
		uint16_t v = (uint16_t)(data[pos] | data[pos + 1] << 8);
		pos += 2;
		return v;
	}
	int16_t s16() { return (int16_t)u16(); }
	uint32_t u32()
	{
		if (!has(4)) { bad = true; pos = size; return 0; }
		uint32_t v = (uint32_t)data[pos] | (uint32_t)data[pos + 1] << 8 | (uint32_t)data[pos + 2] << 16 | (uint32_t)data[pos + 3] << 24;
		pos += 4;
		return v;
	}
	std::string cstr()
	{
		size_t start = pos;
		while (pos < size && data[pos] != 0)
			++pos;
		std::string s((const char *)data + start, pos - start);
		if (pos < size)
			++pos;
		return s;
	}
	void skip(size_t n)
	{
		if (!has(n)) { bad = true; pos = size; return; }
		pos += n;
	}
	std::vector<uint8_t> rest()
	{
		std::vector<uint8_t> out(data + pos, data + size);
		pos = size;
		return out;
	}

	uint32_t bitBuffer = 0;
	int bitCount = 0;
	void align() { bitCount = 0; }
	uint32_t ub(int n)
	{
		uint32_t v = 0;
		for (int i = 0; i < n; ++i)
		{
			if (bitCount == 0)
			{
				bitBuffer = u8();
				bitCount = 8;
			}
			--bitCount;
			v = v << 1 | (bitBuffer >> bitCount & 1);
		}
		return v;
	}
	int32_t sb(int n)
	{
		if (n == 0)
			return 0;
		uint32_t v = ub(n);
		if (v & (1u << (n - 1)))
			v |= ~0u << n;
		return (int32_t)v;
	}
	double fb(int n) { return sb(n) / 65536.0; }
};

struct TwipRect
{
	int32_t xMin = 0, xMax = 0, yMin = 0, yMax = 0;
};

TwipRect readRect(ByteReader &r)
{
	r.align();
	int n = (int)r.ub(5);
	TwipRect rect;
	rect.xMin = r.sb(n);
	rect.xMax = r.sb(n);
	rect.yMin = r.sb(n);
	rect.yMax = r.sb(n);
	r.align();
	return rect;
}

struct SwfMatrix
{
	double a = 1, b = 0, c = 0, d = 1, tx = 0, ty = 0;
};

SwfMatrix readMatrix(ByteReader &r)
{
	r.align();
	SwfMatrix m;
	if (r.ub(1))
	{
		int n = (int)r.ub(5);
		m.a = r.fb(n);
		m.d = r.fb(n);
	}
	if (r.ub(1))
	{
		int n = (int)r.ub(5);
		m.b = r.fb(n);
		m.c = r.fb(n);
	}
	int n = (int)r.ub(5);
	m.tx = r.sb(n);
	m.ty = r.sb(n);
	r.align();
	return m;
}

ColorTransform readCxform(ByteReader &r, bool alpha)
{
	r.align();
	ColorTransform cx = ColorTransform::identity();
	bool hasAdd = r.ub(1) != 0;
	bool hasMult = r.ub(1) != 0;
	int n = (int)r.ub(4);
	if (hasMult)
	{
		cx.redMult = r.sb(n) / 256.0f;
		cx.greenMult = r.sb(n) / 256.0f;
		cx.blueMult = r.sb(n) / 256.0f;
		if (alpha)
			cx.alphaMult = r.sb(n) / 256.0f;
	}
	if (hasAdd)
	{
		cx.redAdd = r.sb(n) / 255.0f;
		cx.greenAdd = r.sb(n) / 255.0f;
		cx.blueAdd = r.sb(n) / 255.0f;
		if (alpha)
			cx.alphaAdd = r.sb(n) / 255.0f;
	}
	r.align();
	return cx;
}

Color readRgb(ByteReader &r)
{
	Color c;
	c.r = r.u8();
	c.g = r.u8();
	c.b = r.u8();
	c.a = 255;
	return c;
}

Color readRgba(ByteReader &r)
{
	Color c = readRgb(r);
	c.a = r.u8();
	return c;
}

Matrix toFuiMatrix(const SwfMatrix &m)
{
	return { (float)m.a, (float)m.b, (float)m.c, (float)m.d, (float)(m.tx / 20.0), (float)(m.ty / 20.0) };
}


struct ByteWriter
{
	std::vector<uint8_t> out;

	void u8(uint8_t v) { flush(); out.push_back(v); }
	void u16(uint16_t v) { flush(); out.push_back((uint8_t)v); out.push_back((uint8_t)(v >> 8)); }
	void u32(uint32_t v)
	{
		flush();
		for (int i = 0; i < 4; ++i)
			out.push_back((uint8_t)(v >> (8 * i)));
	}
	void bytes(const std::vector<uint8_t> &v) { flush(); out.insert(out.end(), v.begin(), v.end()); }
	void bytes(const uint8_t *p, size_t n) { flush(); out.insert(out.end(), p, p + n); }
	void cstr(const std::string &s)
	{
		flush();
		out.insert(out.end(), s.begin(), s.end());
		out.push_back(0);
	}

	uint32_t bitBuffer = 0;
	int bitCount = 0;
	void ub(uint32_t v, int n)
	{
		for (int i = n - 1; i >= 0; --i)
		{
			bitBuffer = bitBuffer << 1 | (v >> i & 1);
			if (++bitCount == 8)
			{
				out.push_back((uint8_t)bitBuffer);
				bitBuffer = 0;
				bitCount = 0;
			}
		}
	}
	void sb(int32_t v, int n) { ub((uint32_t)v & (n >= 32 ? ~0u : ((1u << n) - 1)), n); }
	void flush()
	{
		if (bitCount > 0)
		{
			out.push_back((uint8_t)(bitBuffer << (8 - bitCount)));
			bitBuffer = 0;
			bitCount = 0;
		}
	}
};

int signedBits(int32_t v)
{
	if (v < 0)
		v = ~v;
	int n = 1;
	while (v)
	{
		++n;
		v >>= 1;
	}
	return n;
}

int unsignedBits(uint32_t v)
{
	int n = 0;
	while (v)
	{
		++n;
		v >>= 1;
	}
	return n;
}

void writeRect(ByteWriter &w, const TwipRect &r)
{
	int n = std::max({ signedBits(r.xMin), signedBits(r.xMax), signedBits(r.yMin), signedBits(r.yMax) });
	w.ub((uint32_t)n, 5);
	w.sb(r.xMin, n);
	w.sb(r.xMax, n);
	w.sb(r.yMin, n);
	w.sb(r.yMax, n);
	w.flush();
}

int32_t toFixed(double v)
{
	double scaled = std::round(v * 65536.0);
	scaled = std::max(-2147483647.0, std::min(2147483647.0, scaled));
	return (int32_t)scaled;
}

int32_t twips(double pixels)
{
	double t = std::round(pixels * 20.0);
	t = std::max(-1048575.0, std::min(1048575.0, t));
	return (int32_t)t;
}

void writeMatrix(ByteWriter &w, const Matrix &m, bool translateInPixels = true)
{
	int32_t a = toFixed(m.scaleX), d = toFixed(m.scaleY), b = toFixed(m.rotateSkew0), c = toFixed(m.rotateSkew1);
	int32_t tx = translateInPixels ? twips(m.translateX) : (int32_t)std::round(m.translateX);
	int32_t ty = translateInPixels ? twips(m.translateY) : (int32_t)std::round(m.translateY);
	bool hasScale = a != 65536 || d != 65536;
	w.ub(hasScale, 1);
	if (hasScale)
	{
		int n = std::max(signedBits(a), signedBits(d));
		w.ub((uint32_t)n, 5);
		w.sb(a, n);
		w.sb(d, n);
	}
	bool hasRotate = b != 0 || c != 0;
	w.ub(hasRotate, 1);
	if (hasRotate)
	{
		int n = std::max(signedBits(b), signedBits(c));
		w.ub((uint32_t)n, 5);
		w.sb(b, n);
		w.sb(c, n);
	}
	int n = (tx == 0 && ty == 0) ? 0 : std::max(signedBits(tx), signedBits(ty));
	w.ub((uint32_t)n, 5);
	if (n)
	{
		w.sb(tx, n);
		w.sb(ty, n);
	}
	w.flush();
}

void writeCxform(ByteWriter &w, const ColorTransform &cx)
{
	int32_t mult[4] = { (int32_t)std::lround(cx.redMult * 256.0f), (int32_t)std::lround(cx.greenMult * 256.0f), (int32_t)std::lround(cx.blueMult * 256.0f), (int32_t)std::lround(cx.alphaMult * 256.0f) };
	int32_t add[4] = { (int32_t)std::lround(cx.redAdd * 255.0f), (int32_t)std::lround(cx.greenAdd * 255.0f), (int32_t)std::lround(cx.blueAdd * 255.0f), (int32_t)std::lround(cx.alphaAdd * 255.0f) };
	for (int i = 0; i < 4; ++i)
	{
		mult[i] = std::max(-32768, std::min(32767, mult[i]));
		add[i] = std::max(-32768, std::min(32767, add[i]));
	}
	bool hasMult = mult[0] != 256 || mult[1] != 256 || mult[2] != 256 || mult[3] != 256;
	bool hasAdd = add[0] != 0 || add[1] != 0 || add[2] != 0 || add[3] != 0;
	int n = 1;
	for (int i = 0; i < 4; ++i)
	{
		if (hasMult)
			n = std::max(n, signedBits(mult[i]));
		if (hasAdd)
			n = std::max(n, signedBits(add[i]));
	}
	w.ub(hasAdd, 1);
	w.ub(hasMult, 1);
	w.ub((uint32_t)n, 4);
	if (hasMult)
		for (int i = 0; i < 4; ++i)
			w.sb(mult[i], n);
	if (hasAdd)
		for (int i = 0; i < 4; ++i)
			w.sb(add[i], n);
	w.flush();
}

void writeTag(ByteWriter &w, uint16_t code, const std::vector<uint8_t> &body, bool forceLong = false)
{
	if (body.size() < 63 && !forceLong)
	{
		w.u16((uint16_t)(code << 6 | body.size()));
	}
	else
	{
		w.u16((uint16_t)(code << 6 | 63));
		w.u32((uint32_t)body.size());
	}
	w.bytes(body);
}

bool prefersLongHeader(uint16_t code)
{
	return code == Tag_DefineBitsLossless || code == Tag_DefineBitsLossless2 || code == Tag_DefineBitsJPEG2 ||
		code == Tag_DefineBitsJPEG3 || code == Tag_DefineBitsJPEG4 || code == Tag_DefineBits;
}

void writeRawTag(ByteWriter &w, const SwfTag &tag)
{
	writeTag(w, tag.code, tag.body, prefersLongHeader(tag.code));
}

std::vector<uint8_t> zlibCompress(const std::vector<uint8_t> &data)
{
	int length = 0;
	unsigned char *packed = stbi_zlib_compress(const_cast<unsigned char *>(data.data()), (int)data.size(), &length, 8);
	std::vector<uint8_t> out;
	if (packed)
	{
		out.assign(packed, packed + length);
		free(packed);
	}
	return out;
}

bool zlibInflate(const uint8_t *data, size_t size, std::vector<uint8_t> &out, size_t expected = 0)
{
	int length = 0;
	char *raw = stbi_zlib_decode_malloc_guesssize((const char *)data, (int)size, expected ? (int)expected : (int)size * 4 + 1024, &length);
	if (!raw)
		return false;
	out.assign((uint8_t *)raw, (uint8_t *)raw + length);
	free(raw);
	return true;
}

void swapRedBlue(std::vector<uint32_t> &pixels)
{
	for (uint32_t &p : pixels)
		p = (p & 0xff00ff00u) | (p & 0xffu) << 16 | (p >> 16 & 0xffu);
}

void appendBytes(void *context, void *data, int size)
{
	std::vector<uint8_t> *out = static_cast<std::vector<uint8_t> *>(context);
	const uint8_t *bytes = static_cast<const uint8_t *>(data);
	out->insert(out->end(), bytes, bytes + size);
}

std::vector<uint8_t> encodeFuiPng(const std::vector<uint32_t> &bgra, int width, int height)
{
	std::vector<uint8_t> out;
	stbi_write_png_to_func(appendBytes, &out, width, height, 4, bgra.data(), width * 4);
	return out;
}

bool isJpeg(const uint8_t *p, size_t n) { return n > 3 && p[0] == 0xff && p[1] == 0xd8 && p[2] == 0xff; }
bool isPng(const uint8_t *p, size_t n) { return n > 8 && p[0] == 0x89 && p[1] == 'P' && p[2] == 'N' && p[3] == 'G'; }
bool isGif(const uint8_t *p, size_t n) { return n > 6 && p[0] == 'G' && p[1] == 'I' && p[2] == 'F'; }

std::vector<uint8_t> cleanJpeg(const uint8_t *data, size_t size)
{
	std::vector<uint8_t> out;
	out.reserve(size);
	size_t i = 0;
	if (size >= 4 && data[0] == 0xff && data[1] == 0xd9 && data[2] == 0xff && data[3] == 0xd8)
		i = 4;
	for (; i < size; ++i)
	{
		if (i + 3 < size && data[i] == 0xff && data[i + 1] == 0xd9 && data[i + 2] == 0xff && data[i + 3] == 0xd8 && i > 0)
		{
			i += 3;
			continue;
		}
		out.push_back(data[i]);
	}
	return out;
}

bool decodeAnyImage(const uint8_t *data, size_t size, std::vector<uint32_t> &bgra, int &width, int &height)
{
	int channels = 0;
	stbi_uc *rgba = stbi_load_from_memory(data, (int)size, &width, &height, &channels, 4);
	if (!rgba)
		return false;
	bgra.resize((size_t)width * height);
	memcpy(bgra.data(), rgba, bgra.size() * 4);
	stbi_image_free(rgba);
	swapRedBlue(bgra);
	return true;
}


struct FillStyleDef
{
	uint8_t type = 0;
	Color color = { 0, 0, 0, 255 };
	SwfMatrix matrix;
	struct Stop
	{
		uint8_t ratio;
		Color color;
	};
	std::vector<Stop> stops;
	uint16_t bitmapId = 0xffff;
};

struct LineStyleDef
{
	uint16_t width = 20;
	Color color = { 0, 0, 0, 255 };
};

FillStyleDef readFillStyle(ByteReader &r, int shapeVersion)
{
	FillStyleDef f;
	f.type = r.u8();
	if (f.type == 0x00)
	{
		f.color = shapeVersion >= 3 ? readRgba(r) : readRgb(r);
	}
	else if (f.type == 0x10 || f.type == 0x12 || f.type == 0x13)
	{
		f.matrix = readMatrix(r);
		uint8_t header = r.u8();
		int count = header & 0x0f;
		for (int i = 0; i < count; ++i)
		{
			FillStyleDef::Stop stop;
			stop.ratio = r.u8();
			stop.color = shapeVersion >= 3 ? readRgba(r) : readRgb(r);
			f.stops.push_back(stop);
		}
		if (f.type == 0x13)
			r.u16();
	}
	else if (f.type >= 0x40 && f.type <= 0x43)
	{
		f.bitmapId = r.u16();
		f.matrix = readMatrix(r);
	}
	return f;
}

void readStyles(ByteReader &r, int shapeVersion, std::vector<FillStyleDef> &fills, std::vector<LineStyleDef> &lines)
{
	fills.clear();
	lines.clear();
	int count = r.u8();
	if (count == 0xff && shapeVersion >= 2)
		count = r.u16();
	for (int i = 0; i < count && !r.bad; ++i)
		fills.push_back(readFillStyle(r, shapeVersion));
	count = r.u8();
	if (count == 0xff)
		count = r.u16();
	for (int i = 0; i < count && !r.bad; ++i)
	{
		LineStyleDef l;
		l.width = r.u16();
		if (shapeVersion == 4)
		{
			uint8_t f1 = r.u8();
			uint8_t f2 = r.u8();
			(void)f2;
			int join = f1 >> 4 & 3;
			bool hasFill = (f1 & 0x08) != 0;
			if (join == 2)
				r.u16();
			if (hasFill)
			{
				FillStyleDef fill = readFillStyle(r, shapeVersion);
				l.color = fill.type == 0 ? fill.color : (fill.stops.empty() ? Color{ 128, 128, 128, 255 } : fill.stops[0].color);
			}
			else
			{
				l.color = readRgba(r);
			}
		}
		else
		{
			l.color = shapeVersion >= 3 ? readRgba(r) : readRgb(r);
		}
		lines.push_back(l);
	}
}

struct ShapeLayer
{
	std::vector<FillStyleDef> fills;
	std::vector<LineStyleDef> lines;
	std::vector<std::vector<WindingEdge>> fillEdges;
	std::vector<std::vector<WindingEdge>> lineEdges;
};

bool parseShapeRecords(ByteReader &r, int shapeVersion, bool withStyles, std::vector<ShapeLayer> &layers, std::vector<uint16_t> *bitmapRefs)
{
	layers.emplace_back();
	if (withStyles)
		readStyles(r, shapeVersion, layers.back().fills, layers.back().lines);
	else
		layers.back().fills.push_back(FillStyleDef());
	auto prepare = [](ShapeLayer &layer) {
		layer.fillEdges.assign(layer.fills.size() + 1, {});
		layer.lineEdges.assign(layer.lines.size() + 1, {});
	};
	prepare(layers.back());
	if (bitmapRefs)
	{
		for (const FillStyleDef &f : layers.back().fills)
			if (f.bitmapId != 0xffff)
				bitmapRefs->push_back(f.bitmapId);
	}

	r.align();
	int fillBits = (int)r.ub(4);
	int lineBits = (int)r.ub(4);
	int32_t x = 0, y = 0;
	uint32_t fill0 = 0, fill1 = 0, line = 0;
	std::vector<std::pair<double, double>> points;

	auto addEdge = [&](double ax, double ay, double bx, double by) {
		ShapeLayer &layer = layers.back();
		WindingEdge e = { ax / 20.0, ay / 20.0, bx / 20.0, by / 20.0, 0 };
		if (fill0 && fill0 < layer.fillEdges.size())
		{
			e.winding = 1;
			layer.fillEdges[fill0].push_back(e);
		}
		if (fill1 && fill1 < layer.fillEdges.size())
		{
			e.winding = -1;
			layer.fillEdges[fill1].push_back(e);
		}
		if (line && line < layer.lineEdges.size())
		{
			e.winding = 1;
			layer.lineEdges[line].push_back(e);
		}
	};

	while (!r.bad)
	{
		if (r.ub(1) == 0)
		{
			uint32_t flags = r.ub(5);
			if (flags == 0)
				break;
			if (flags & 0x01)
			{
				int n = (int)r.ub(5);
				x = r.sb(n);
				y = r.sb(n);
			}
			if (flags & 0x02)
				fill0 = r.ub(fillBits);
			if (flags & 0x04)
				fill1 = r.ub(fillBits);
			if (flags & 0x08)
				line = r.ub(lineBits);
			if (flags & 0x10)
			{
				layers.emplace_back();
				readStyles(r, shapeVersion, layers.back().fills, layers.back().lines);
				prepare(layers.back());
				if (bitmapRefs)
				{
					for (const FillStyleDef &f : layers.back().fills)
						if (f.bitmapId != 0xffff)
							bitmapRefs->push_back(f.bitmapId);
				}
				r.align();
				fillBits = (int)r.ub(4);
				lineBits = (int)r.ub(4);
			}
		}
		else if (r.ub(1) == 1)
		{
			int n = (int)r.ub(4) + 2;
			int32_t dx = 0, dy = 0;
			if (r.ub(1))
			{
				dx = r.sb(n);
				dy = r.sb(n);
			}
			else if (r.ub(1))
			{
				dy = r.sb(n);
			}
			else
			{
				dx = r.sb(n);
			}
			addEdge(x, y, x + dx, y + dy);
			x += dx;
			y += dy;
		}
		else
		{
			int n = (int)r.ub(4) + 2;
			int32_t cx = x + r.sb(n);
			int32_t cy = y + r.sb(n);
			int32_t ax = cx + r.sb(n);
			int32_t ay = cy + r.sb(n);
			points.clear();
			flattenQuadratic(x, y, cx, cy, ax, ay, 2.0, points);
			double px = x, py = y;
			for (const auto &p : points)
			{
				addEdge(px, py, p.first, p.second);
				px = p.first;
				py = p.second;
			}
			x = ax;
			y = ay;
		}
	}
	r.align();
	return !r.bad;
}

struct GradientTexture
{
	std::vector<uint32_t> bgra;
	int width = 0;
	int height = 0;
};

Color lerpColor(const Color &a, const Color &b, double t)
{
	auto mix = [t](uint8_t x, uint8_t y) { return (uint8_t)std::lround(x + (y - x) * t); };
	return { mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b), mix(a.a, b.a) };
}

Color sampleGradient(const std::vector<FillStyleDef::Stop> &stops, double ratio)
{
	if (stops.empty())
		return { 0, 0, 0, 0 };
	double r = ratio * 255.0;
	if (r <= stops.front().ratio)
		return stops.front().color;
	for (size_t i = 1; i < stops.size(); ++i)
	{
		if (r <= stops[i].ratio)
		{
			double span = stops[i].ratio - stops[i - 1].ratio;
			double t = span > 0 ? (r - stops[i - 1].ratio) / span : 0.0;
			return lerpColor(stops[i - 1].color, stops[i].color, t);
		}
	}
	return stops.back().color;
}

GradientTexture makeGradientTexture(const FillStyleDef &fill)
{
	GradientTexture tex;
	bool radial = fill.type != 0x10;
	tex.width = radial ? 128 : 256;
	tex.height = radial ? 128 : 4;
	tex.bgra.resize((size_t)tex.width * tex.height);
	for (int y = 0; y < tex.height; ++y)
	{
		for (int x = 0; x < tex.width; ++x)
		{
			double u = (x + 0.5) / tex.width;
			double v = (y + 0.5) / tex.height;
			double ratio = u;
			if (radial)
			{
				double dx = u * 2.0 - 1.0, dy = v * 2.0 - 1.0;
				ratio = std::min(1.0, std::sqrt(dx * dx + dy * dy));
			}
			Color c = sampleGradient(fill.stops, ratio);
			tex.bgra[(size_t)y * tex.width + x] = (uint32_t)c.a << 24 | (uint32_t)c.r << 16 | (uint32_t)c.g << 8 | c.b;
		}
	}
	return tex;
}


struct CharRef
{
	ObjectType type = ObjectType::Stage;
	int index = -1;
};

struct Loader
{
	File &file;
	SwfSource &source;
	std::map<uint16_t, CharRef> dictionary;
	std::map<uint16_t, uint64_t> dictionaryFingerprints;
	std::vector<uint8_t> jpegTables;
	std::map<uint16_t, std::vector<SwfTag>> pendingEditTags;

	Loader(File &f, SwfSource &s) : file(f), source(s) {}

	void warn(const std::string &message)
	{
		if (std::find(source.warnings.begin(), source.warnings.end(), message) == source.warnings.end())
			source.warnings.push_back(message);
	}

	void remember(uint16_t id, ObjectType type, int index, uint64_t fingerprint, std::vector<SwfTag> tags, const std::vector<uint16_t> &depIds)
	{
		dictionary[id] = { type, index };
		dictionaryFingerprints[id] = fingerprint;
		std::vector<uint16_t> &ids = source.originalIds[(int)type];
		if ((int)ids.size() <= index)
			ids.resize(index + 1, 0);
		ids[index] = id;
		SwfOriginal original;
		original.id = id;
		original.tags = std::move(tags);
		for (uint16_t dep : depIds)
		{
			auto it = dictionaryFingerprints.find(dep);
			original.deps.push_back({ dep, it == dictionaryFingerprints.end() ? 0 : it->second });
		}
		source.originals[fingerprint].push_back(std::move(original));
	}

	int addBitmap(const std::vector<uint8_t> &data, int32_t format, int width, int height, int32_t zlibOffset)
	{
		Bitmap bitmap = {};
		bitmap.symbolIndex = -1;
		bitmap.format = format;
		bitmap.width = width;
		bitmap.height = height;
		bitmap.size = (int32_t)data.size();
		bitmap.zlibDataOffset = zlibOffset;
		bitmap.offset = file.appendImageData(data);
		file.bitmaps.push_back(bitmap);
		return (int)file.bitmaps.size() - 1;
	}

	bool defineBitmap(const SwfTag &tag)
	{
		ByteReader r(tag.body.data(), tag.body.size());
		uint16_t id = r.u16();
		int index = -1;
		if (tag.code == Tag_DefineBitsLossless || tag.code == Tag_DefineBitsLossless2)
		{
			bool alpha = tag.code == Tag_DefineBitsLossless2;
			uint8_t format = r.u8();
			int width = r.u16();
			int height = r.u16();
			int tableSize = format == 3 ? r.u8() + 1 : 0;
			std::vector<uint8_t> raw;
			if (r.bad || !zlibInflate(r.data + r.pos, r.size - r.pos, raw))
			{
				warn("A lossless bitmap could not be decompressed.");
				return false;
			}
			std::vector<uint32_t> bgra((size_t)width * height, 0);
			if (format == 3)
			{
				int entry = alpha ? 4 : 3;
				std::vector<uint32_t> table(tableSize, 0);
				for (int i = 0; i < tableSize && (size_t)(i * entry + entry) <= raw.size(); ++i)
				{
					const uint8_t *p = &raw[(size_t)i * entry];
					uint8_t a = alpha ? p[3] : 255;
					table[i] = (uint32_t)a << 24 | (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
				}
				size_t base = (size_t)tableSize * entry;
				int stride = (width + 3) & ~3;
				for (int y = 0; y < height; ++y)
					for (int x = 0; x < width; ++x)
					{
						size_t at = base + (size_t)y * stride + x;
						if (at < raw.size() && raw[at] < table.size())
							bgra[(size_t)y * width + x] = table[raw[at]];
					}
			}
			else if (format == 4)
			{
				int stride = (width * 2 + 3) & ~3;
				for (int y = 0; y < height; ++y)
					for (int x = 0; x < width; ++x)
					{
						size_t at = (size_t)y * stride + x * 2;
						if (at + 1 >= raw.size())
							continue;
						uint16_t v = (uint16_t)(raw[at] << 8 | raw[at + 1]);
						uint8_t rr = (uint8_t)((v >> 10 & 31) * 255 / 31), gg = (uint8_t)((v >> 5 & 31) * 255 / 31), bb = (uint8_t)((v & 31) * 255 / 31);
						bgra[(size_t)y * width + x] = 0xff000000u | (uint32_t)rr << 16 | (uint32_t)gg << 8 | bb;
					}
			}
			else
			{
				for (size_t i = 0; i < bgra.size() && i * 4 + 3 < raw.size(); ++i)
				{
					const uint8_t *p = &raw[i * 4];
					uint8_t a = alpha ? p[0] : 255;
					uint8_t rr = p[1], gg = p[2], bb = p[3];
					if (alpha && a > 0 && a < 255)
					{
						rr = (uint8_t)std::min(255, rr * 255 / a);
						gg = (uint8_t)std::min(255, gg * 255 / a);
						bb = (uint8_t)std::min(255, bb * 255 / a);
					}
					bgra[i] = (uint32_t)a << 24 | (uint32_t)rr << 16 | (uint32_t)gg << 8 | bb;
				}
			}
			index = addBitmap(encodeFuiPng(bgra, width, height), 1, width, height, 0);
		}
		else
		{
			std::vector<uint8_t> image;
			std::vector<uint8_t> alphaData;
			if (tag.code == Tag_DefineBits)
			{
				std::vector<uint8_t> combined;
				if (!jpegTables.empty())
				{
					size_t tablesEnd = jpegTables.size();
					if (tablesEnd >= 2 && jpegTables[tablesEnd - 2] == 0xff && jpegTables[tablesEnd - 1] == 0xd9)
						tablesEnd -= 2;
					combined.assign(jpegTables.begin(), jpegTables.begin() + tablesEnd);
					size_t start = r.pos;
					if (start + 1 < r.size && r.data[start] == 0xff && r.data[start + 1] == 0xd8)
						start += 2;
					combined.insert(combined.end(), r.data + start, r.data + r.size);
				}
				else
				{
					combined.assign(r.data + r.pos, r.data + r.size);
				}
				image = cleanJpeg(combined.data(), combined.size());
			}
			else
			{
				uint32_t alphaOffset = 0;
				if (tag.code == Tag_DefineBitsJPEG3 || tag.code == Tag_DefineBitsJPEG4)
					alphaOffset = r.u32();
				if (tag.code == Tag_DefineBitsJPEG4)
					r.u16();
				size_t start = r.pos;
				size_t end = alphaOffset ? std::min(r.size, start + alphaOffset) : r.size;
				image.assign(r.data + start, r.data + end);
				if (alphaOffset)
					alphaData.assign(r.data + end, r.data + r.size);
				if (isJpeg(image.data(), image.size()) || (image.size() > 4 && image[0] == 0xff && image[1] == 0xd9))
					image = cleanJpeg(image.data(), image.size());
			}

			int width = 0, height = 0, channels = 0;
			if (isJpeg(image.data(), image.size()))
			{
				if (!stbi_info_from_memory(image.data(), (int)image.size(), &width, &height, &channels))
				{
					warn("A JPEG bitmap could not be read.");
					return false;
				}
				if (!alphaData.empty())
				{
					std::vector<uint8_t> data = image;
					int32_t offset = (int32_t)data.size();
					data.insert(data.end(), alphaData.begin(), alphaData.end());
					index = addBitmap(data, 8, width, height, offset);
				}
				else
				{
					index = addBitmap(image, 6, width, height, 0);
				}
			}
			else
			{
				std::vector<uint32_t> bgra;
				if (!decodeAnyImage(image.data(), image.size(), bgra, width, height))
				{
					warn("An embedded image could not be decoded.");
					return false;
				}
				index = addBitmap(encodeFuiPng(bgra, width, height), 1, width, height, 0);
			}
		}
		remember(id, ObjectType::Bitmap, index, fingerprintBitmap(file, index), { tag }, {});
		return true;
	}

	bool defineShape(const SwfTag &tag)
	{
		int version = tag.code == Tag_DefineShape ? 1 : tag.code == Tag_DefineShape2 ? 2 : tag.code == Tag_DefineShape3 ? 3 : 4;
		ByteReader r(tag.body.data(), tag.body.size());
		uint16_t id = r.u16();
		TwipRect bounds = readRect(r);
		if (version == 4)
		{
			readRect(r);
			r.u8();
		}
		std::vector<ShapeLayer> layers;
		std::vector<uint16_t> bitmapRefs;
		if (!parseShapeRecords(r, version, true, layers, &bitmapRefs))
			warn("A shape could not be read completely.");

		Shape shape;
		shape.record = {};
		shape.record.symbolIndex = -1;
		shape.record.rect = { bounds.xMin / 20.0f, bounds.xMax / 20.0f, bounds.yMin / 20.0f, bounds.yMax / 20.0f };
		for (ShapeLayer &layer : layers)
		{
			for (size_t s = 1; s < layer.fillEdges.size(); ++s)
			{
				if (layer.fillEdges[s].empty())
					continue;
				const FillStyleDef &fill = layer.fills[s - 1];
				ShapeComponent component;
				component.record = {};
				component.record.fill.bitmapIndex = -1;
				component.record.fill.matrix = Matrix::identity();
				if (fill.type == 0x00)
				{
					component.record.fill.type = 1;
					component.record.fill.color = colorToFile(fill.color);
					component.record.fill.matrix = {};
				}
				else if (fill.type >= 0x40)
				{
					auto it = dictionary.find(fill.bitmapId);
					if (it == dictionary.end() || it->second.type != ObjectType::Bitmap)
						continue;
					component.record.fill.type = 5;
					component.record.fill.bitmapIndex = it->second.index;
					const SwfMatrix &m = fill.matrix;
					component.record.fill.matrix = { (float)(m.a / 20.0), (float)(m.b / 20.0), (float)(m.c / 20.0), (float)(m.d / 20.0), (float)(m.tx / 20.0), (float)(m.ty / 20.0) };
				}
				else
				{
					GradientTexture tex = makeGradientTexture(fill);
					int bitmap = addBitmap(encodeFuiPng(tex.bgra, tex.width, tex.height), 1, tex.width, tex.height, 0);
					source.generatedBitmaps.insert(fingerprintBitmap(file, bitmap));
					component.record.fill.type = 3;
					component.record.fill.bitmapIndex = bitmap;
					component.record.fill.matrix = toFuiMatrix(fill.matrix);
				}
				tessellateFill(layer.fillEdges[s], component.verts);
				if (!component.verts.empty())
					shape.components.push_back(std::move(component));
			}
			for (size_t s = 1; s < layer.lineEdges.size(); ++s)
			{
				if (layer.lineEdges[s].empty())
					continue;
				const LineStyleDef &line = layer.lines[s - 1];
				ShapeComponent component;
				component.record = {};
				component.record.fill.type = 1;
				component.record.fill.bitmapIndex = -1;
				component.record.fill.color = colorToFile(line.color);
				tessellateStroke(layer.lineEdges[s], line.width / 20.0, component.verts);
				if (!component.verts.empty())
					shape.components.push_back(std::move(component));
			}
		}
		file.shapes.push_back(std::move(shape));
		int index = (int)file.shapes.size() - 1;
		remember(id, ObjectType::Shape, index, fingerprintShape(file, index), { tag }, bitmapRefs);
		return true;
	}

	bool defineFont(const SwfTag &tag)
	{
		ByteReader r(tag.body.data(), tag.body.size());
		uint16_t id = r.u16();
		std::string name;
		if (tag.code == Tag_DefineFont2 || tag.code == Tag_DefineFont3)
		{
			r.u8();
			r.u8();
			int length = r.u8();
			if (r.has(length))
				name.assign((const char *)r.data + r.pos, length);
			while (!name.empty() && name.back() == 0)
				name.pop_back();
		}
		else if (tag.code == Tag_DefineFont4)
		{
			r.u8();
			name = r.cstr();
		}
		if (name.empty())
			name = "Font" + std::to_string(id);
		FontName font = {};
		font.id = id;
		setFixedString(font.fontName, name);
		file.fontNames.push_back(font);
		int index = (int)file.fontNames.size() - 1;
		std::vector<SwfTag> tags = { tag };
		source.fontTags[id] = tags;
		dictionary[id] = { ObjectType::Stage, -1 };
		dictionaryFingerprints[id] = fingerprintFont(file, index);
		SwfOriginal original;
		original.id = id;
		source.originals[fingerprintFont(file, index)].push_back(original);
		return true;
	}

	bool defineEditText(const SwfTag &tag)
	{
		ByteReader r(tag.body.data(), tag.body.size());
		uint16_t id = r.u16();
		TwipRect bounds = readRect(r);
		uint8_t f1 = r.u8();
		uint8_t f2 = r.u8();
		bool hasText = f1 & 0x80, hasColor = f1 & 0x04, hasMax = f1 & 0x02, hasFont = f1 & 0x01;
		bool hasFontClass = f2 & 0x80, hasLayout = f2 & 0x20, html = f2 & 0x02;
		EditText text = {};
		text.unknown = -1;
		text.rect = { bounds.xMin / 20.0f, bounds.xMax / 20.0f, bounds.yMin / 20.0f, bounds.yMax / 20.0f };
		text.fontId = 0;
		Color color = { 0, 0, 0, 255 };
		uint16_t height = 240;
		if (hasFont)
			text.fontId = r.u16();
		std::string fontClass;
		if (hasFontClass)
			fontClass = r.cstr();
		if (hasFont || hasFontClass)
			height = r.u16();
		if (hasColor)
			color = readRgba(r);
		if (hasMax)
			r.u16();
		int align = 0;
		if (hasLayout)
		{
			align = r.u8();
			r.u16();
			r.u16();
			r.u16();
			r.s16();
		}
		r.cstr();
		std::string initial = hasText ? r.cstr() : std::string();
		text.fontScale = height / 20.0f;
		text.color = colorToFile(color);
		text.alignment = align;
		float two = 2.0f;
		memcpy(&text.unknown6, &two, 4);
		text.unknown7 = align == 2 ? 257 : 0;

		std::string htmlText;
		if (html && !initial.empty())
		{
			htmlText = initial;
		}
		else
		{
			std::string face = "_sans";
			for (const FontName &font : file.fontNames)
				if (font.id == text.fontId)
					face = fixedString(font.fontName);
			static const char *alignNames[] = { "left", "right", "center", "justify" };
			char hex[8];
			snprintf(hex, sizeof(hex), "#%02x%02x%02x", color.r, color.g, color.b);
			char size[16];
			snprintf(size, sizeof(size), "%g", height / 20.0);
			htmlText = std::string("<p align=\"") + alignNames[align & 3] + "\"><font face=\"" + face + "\" size=\"" + size + "\" color=\"" + hex +
				"\" letterSpacing=\"0.00\" kerning=\"1\">" + initial + "</font></p>";
		}
		if (htmlText.size() >= sizeof(text.htmlTextFormat))
			warn("Some text fields have HTML longer than FUI's 255 character limit and were shortened.");
		setFixedString(text.htmlTextFormat, htmlText);
		file.edittexts.push_back(text);
		int index = (int)file.edittexts.size() - 1;
		std::vector<SwfTag> tags = { tag };
		auto pending = pendingEditTags.find(id);
		if (pending != pendingEditTags.end())
			tags.insert(tags.end(), pending->second.begin(), pending->second.end());
		std::vector<uint16_t> deps;
		if (hasFont)
			deps.push_back(text.fontId);
		remember(id, ObjectType::EditText, index, fingerprintEditText(file, index), tags, deps);
		return true;
	}

	struct DisplayState
	{
		uint16_t character = 0;
		Matrix matrix = Matrix::identity();
		ColorTransform cx = ColorTransform::identity();
	};

	struct ClassPlacement
	{
		int timeline;
		int frame;
		int event;
		std::string name;
	};
	std::vector<ClassPlacement> classPlacements;

	bool readTimeline(const uint8_t *data, size_t size, Timeline &timeline, int timelineIndex, uint16_t ownerId, std::vector<uint16_t> *deps, std::vector<SwfTag> *defs)
	{
		ByteReader r(data, size);
		Frame frame = {};
		std::map<uint16_t, DisplayState> display;
		int frameIndex = 0;
		while (r.has(2))
		{
			uint16_t header = r.u16();
			uint16_t code = header >> 6;
			uint32_t length = header & 63;
			if (length == 63)
				length = r.u32();
			if (!r.has(length))
			{
				warn("A timeline was truncated.");
				break;
			}
			SwfTag tag;
			tag.code = code;
			tag.body.assign(r.data + r.pos, r.data + r.pos + length);
			r.skip(length);
			if (code == Tag_End)
				break;
			ByteReader t(tag.body.data(), tag.body.size());
			switch (code)
			{
			case Tag_ShowFrame:
				timeline.frames.push_back(frame);
				frame = {};
				++frameIndex;
				break;
			case Tag_FrameLabel:
				setFixedString(frame.record.frameName, t.cstr());
				break;
			case Tag_PlaceObject:
			case Tag_PlaceObject2:
			case Tag_PlaceObject3:
			{
				uint8_t flags = 0x06, flags2 = 0;
				uint16_t depth = 0, character = 0;
				bool hasCharacter = true, move = false, hasMatrix = true, hasCx = false;
				SwfMatrix matrix;
				ColorTransform cx = ColorTransform::identity();
				uint16_t ratio = 0, clipDepth = 0;
				std::string name;
				SwfPlaceExtra extra;
				bool hasExtra = false;
				if (code == Tag_PlaceObject)
				{
					character = t.u16();
					depth = t.u16();
					matrix = readMatrix(t);
					if (t.pos < t.size)
					{
						cx = readCxform(t, false);
						hasCx = true;
					}
				}
				else
				{
					flags = t.u8();
					if (code == Tag_PlaceObject3)
						flags2 = t.u8();
					depth = t.u16();
					move = flags & 0x01;
					hasCharacter = flags & 0x02;
					hasMatrix = flags & 0x04;
					hasCx = flags & 0x08;
					if (code == Tag_PlaceObject3 && ((flags2 & 0x08) || ((flags2 & 0x10) && !hasCharacter)))
					{
						extra.hasClassName = true;
						extra.className = t.cstr();
						hasExtra = true;
					}
					if (hasCharacter)
						character = t.u16();
					if (hasMatrix)
						matrix = readMatrix(t);
					if (hasCx)
						cx = readCxform(t, true);
					if (flags & 0x10)
						ratio = t.u16();
					if (flags & 0x20)
						name = t.cstr();
					if (flags & 0x40)
						clipDepth = t.u16();
					if (code == Tag_PlaceObject3)
					{
						if (flags2 & 0x01)
						{
							size_t start = t.pos;
							int count = t.u8();
							for (int i = 0; i < count && !t.bad; ++i)
							{
								uint8_t id = t.u8();
								switch (id)
								{
								case 0: t.skip(23); break;
								case 1: t.skip(9); break;
								case 2: t.skip(15); break;
								case 3: t.skip(27); break;
								case 4:
								case 7:
								{
									int n = t.u8();
									t.skip((size_t)n * 5 + 19);
									break;
								}
								case 5:
								{
									int mx = t.u8(), my = t.u8();
									t.skip(8 + (size_t)mx * my * 4 + 5);
									break;
								}
								case 6: t.skip(80); break;
								default: t.bad = true; break;
								}
							}
							extra.hasFilters = true;
							extra.filters.assign(t.data + start, t.data + std::min(t.pos, t.size));
							hasExtra = true;
						}
						if (flags2 & 0x02)
						{
							extra.hasBlendMode = true;
							extra.blendMode = t.u8();
							hasExtra = true;
						}
						if (flags2 & 0x04)
						{
							extra.hasCacheAsBitmap = true;
							extra.cacheAsBitmap = t.pos < t.size ? t.u8() : 1;
							hasExtra = true;
						}
						if (flags2 & 0x20)
						{
							extra.hasVisible = true;
							extra.visible = t.u8();
							hasExtra = true;
						}
						if (flags2 & 0x40)
						{
							extra.hasBackground = true;
							extra.background = t.u32();
							hasExtra = true;
						}
					}
					if (flags & 0x80)
					{
						extra.hasClipActions = true;
						extra.clipActions = t.rest();
						hasExtra = true;
						warn("AS2 clip actions are kept but cannot be edited.");
					}
				}
				std::string placedClass;
				if (extra.hasClassName && !hasCharacter && !move)
				{
					placedClass = extra.className;
					extra.hasClassName = false;
					extra.className.clear();
					hasExtra = extra.hasFilters || extra.hasBlendMode || extra.hasCacheAsBitmap || extra.hasVisible || extra.hasBackground || extra.hasClipActions;
				}
				if (hasExtra)
					source.placeExtras[(uint64_t)ownerId << 32 | (uint64_t)frameIndex << 16 | depth] = extra;

				DisplayState &state = display[depth];
				TimelineEvent event = {};
				event.depth = depth;
				event.nameIndex = -1;
				event.clipDepth = clipDepth;
				event.ratio = (uint8_t)std::min<uint16_t>(ratio, 255);
				event.colorTransform = {};
				bool placing = hasCharacter || !placedClass.empty();
				if (!placedClass.empty())
				{
					event.objectType = (uint8_t)ObjectType::Reference;
					event.index = 0;
					classPlacements.push_back({ timelineIndex, (int)timeline.frames.size(), (int)frame.events.size(), placedClass });
					state = DisplayState();
				}
				else if (hasCharacter)
				{
					auto it = dictionary.find(character);
					if (it == dictionary.end() || it->second.index < 0 || it->second.type == ObjectType::Stage)
					{
						warn("Some placed objects use character types FUI cannot show (they were left out).");
						break;
					}
					if (deps)
						deps->push_back(character);
					event.objectType = (uint8_t)it->second.type;
					event.index = (uint16_t)it->second.index;
					if (!move)
					{
						state = DisplayState();
					}
					state.character = character;
				}
				if (hasMatrix)
					state.matrix = toFuiMatrix(matrix);
				if (hasCx)
					state.cx = cx;
				if (placing)
				{
					event.eventType = Event_Place | Event_Matrix;
					event.matrix = state.matrix;
					if (hasCx || move)
					{
						event.eventType |= Event_ColorTransform;
						event.colorTransform = state.cx;
					}
				}
				else
				{
					if (hasMatrix)
					{
						event.eventType |= Event_Matrix;
						event.matrix = state.matrix;
					}
					if (hasCx)
					{
						event.eventType |= Event_ColorTransform;
						event.colorTransform = state.cx;
					}
				}
				if (!name.empty())
				{
					EventName en = {};
					setFixedString(en.name, name);
					file.eventNames.push_back(en);
					event.nameIndex = (int16_t)(file.eventNames.size() - 1);
				}
				if (event.eventType == 0 && name.empty() && !(flags & 0x50))
					break;
				frame.events.push_back(event);
				break;
			}
			case Tag_RemoveObject:
			case Tag_RemoveObject2:
			{
				if (code == Tag_RemoveObject)
					t.u16();
				uint16_t depth = t.u16();
				display.erase(depth);
				TimelineEvent event = {};
				event.eventType = Event_Remove;
				event.depth = depth;
				event.nameIndex = -1;
				frame.events.push_back(event);
				break;
			}
			default:
				if (defs)
					defs->push_back(tag);
				else if (code == Tag_DoAction || code == Tag_DoInitAction || code == Tag_DoABC || code == Tag_DoABC1)
					warn("Frame scripts inside movie clips are kept only while the clip is unchanged.");
				break;
			}
		}
		if (!frame.events.empty() || frame.record.frameName[0] || timeline.frames.empty())
			timeline.frames.push_back(frame);
		return true;
	}

	bool defineSprite(const SwfTag &tag)
	{
		ByteReader r(tag.body.data(), tag.body.size());
		uint16_t id = r.u16();
		r.u16();
		Timeline timeline = {};
		timeline.record.symbolIndex = -1;
		std::vector<uint16_t> deps;
		readTimeline(tag.body.data() + 4, tag.body.size() - 4, timeline, (int)file.timelines.size(), id, &deps, nullptr);
		file.timelines.push_back(timeline);
		int index = (int)file.timelines.size() - 1;
		std::sort(deps.begin(), deps.end());
		deps.erase(std::unique(deps.begin(), deps.end()), deps.end());
		dictionary[id] = { ObjectType::Timeline, index };
		std::vector<uint16_t> &ids = source.originalIds[(int)ObjectType::Timeline];
		if ((int)ids.size() <= index)
			ids.resize(index + 1, 0);
		ids[index] = id;
		pendingSprites.push_back({ index, { tag }, deps });
		return true;
	}

	struct PendingSprite
	{
		int index;
		std::vector<SwfTag> tags;
		std::vector<uint16_t> deps;
	};
	std::vector<PendingSprite> pendingSprites;

	void finishSprites()
	{
		for (PendingSprite &sprite : pendingSprites)
		{
			uint16_t id = source.originalIds[(int)ObjectType::Timeline][sprite.index];
			auto grid = scaleGrids.find(id);
			if (grid != scaleGrids.end())
				sprite.tags.push_back(grid->second);
			dictionaryFingerprints[id] = fingerprintTimeline(file, sprite.index);
		}
		for (PendingSprite &sprite : pendingSprites)
		{
			uint16_t id = source.originalIds[(int)ObjectType::Timeline][sprite.index];
			SwfOriginal original;
			original.id = id;
			original.tags = sprite.tags;
			for (uint16_t dep : sprite.deps)
			{
				auto it = dictionaryFingerprints.find(dep);
				original.deps.push_back({ dep, it == dictionaryFingerprints.end() ? 0 : it->second });
			}
			source.originals[fingerprintTimeline(file, sprite.index)].push_back(std::move(original));
		}
	}

	std::map<uint16_t, SwfTag> scaleGrids;

	void resolveClassPlacements()
	{
		for (const ClassPlacement &placement : classPlacements)
		{
			TimelineEvent &event = file.timelines[placement.timeline].frames[placement.frame].events[placement.event];
			int symbol = file.findSymbol(placement.name);
			if (symbol >= 0 && file.symbols[symbol].objectType != (int32_t)ObjectType::Reference)
			{
				event.objectType = (uint8_t)file.symbols[symbol].objectType;
				event.index = (uint16_t)file.symbols[symbol].index;
				const std::vector<uint16_t> &ids = source.originalIds[file.symbols[symbol].objectType];
				uint16_t id = event.index < ids.size() ? ids[event.index] : 0;
				for (PendingSprite &sprite : pendingSprites)
					if (sprite.index == placement.timeline && id)
						sprite.deps.push_back(id);
				continue;
			}
			int reference = -1;
			for (int i = 0; i < (int)file.references.size(); ++i)
				if (fixedString(file.references[i].name) == placement.name && !source.idReferences.count(placement.name))
					reference = i;
			if (reference < 0)
			{
				Reference ref = {};
				ref.symbolIndex = -1;
				setFixedString(ref.name, placement.name);
				ref.fileIndex = file.importAssets.empty() ? -1 : 0;
				file.references.push_back(ref);
				reference = (int)file.references.size() - 1;
			}
			event.objectType = (uint8_t)ObjectType::Reference;
			event.index = (uint16_t)reference;
		}
	}

	void defineImports(const SwfTag &tag)
	{
		ByteReader r(tag.body.data(), tag.body.size());
		std::string url = r.cstr();
		if (tag.code == Tag_ImportAssets2)
		{
			r.u8();
			r.u8();
		}
		int fileIndex = -1;
		for (int i = 0; i < (int)file.importAssets.size(); ++i)
			if (fixedString(file.importAssets[i].name) == url)
				fileIndex = i;
		if (fileIndex < 0)
		{
			ImportAsset asset = {};
			setFixedString(asset.name, url);
			file.importAssets.push_back(asset);
			fileIndex = (int)file.importAssets.size() - 1;
		}
		int count = r.u16();
		for (int i = 0; i < count && !r.bad; ++i)
		{
			uint16_t id = r.u16();
			std::string name = r.cstr();
			Reference ref = {};
			ref.symbolIndex = -1;
			setFixedString(ref.name, name);
			ref.fileIndex = fileIndex;
			file.references.push_back(ref);
			int index = (int)file.references.size() - 1;
			source.idReferences.insert(name);
			remember(id, ObjectType::Reference, index, fingerprintReference(file, index), {}, {});
		}
	}

	void defineSymbols(const SwfTag &tag)
	{
		ByteReader r(tag.body.data(), tag.body.size());
		int count = r.u16();
		if (tag.code == Tag_SymbolClass)
			source.usedSymbolClass = true;
		else
			source.usedExportAssets = true;
		for (int i = 0; i < count && !r.bad; ++i)
		{
			uint16_t id = r.u16();
			std::string name = r.cstr();
			CharRef ref;
			if (id == 0)
			{
				ref = { ObjectType::Timeline, 0 };
			}
			else
			{
				auto it = dictionary.find(id);
				if (it == dictionary.end() || it->second.index < 0)
				{
					source.rawSymbols.push_back({ id, name });
					continue;
				}
				ref = it->second;
			}
			bool duplicate = false;
			for (const Symbol &existing : file.symbols)
				duplicate = duplicate || (existing.objectType == (int32_t)ref.type && existing.index == ref.index && fixedString(existing.name) == name);
			if (duplicate)
				continue;
			Symbol symbol = {};
			setFixedString(symbol.name, name);
			symbol.objectType = (int32_t)ref.type;
			symbol.index = ref.index;
			file.symbols.push_back(symbol);
			int symbolIndex = (int)file.symbols.size() - 1;
			switch (ref.type)
			{
			case ObjectType::Timeline:
				if (file.timelines[ref.index].record.symbolIndex < 0)
					file.timelines[ref.index].record.symbolIndex = symbolIndex;
				break;
			case ObjectType::Shape:
				if (file.shapes[ref.index].record.symbolIndex < 0)
					file.shapes[ref.index].record.symbolIndex = symbolIndex;
				break;
			case ObjectType::Bitmap:
				if (file.bitmaps[ref.index].symbolIndex < 0)
					file.bitmaps[ref.index].symbolIndex = symbolIndex;
				break;
			case ObjectType::Reference:
				if (file.references[ref.index].symbolIndex < 0)
					file.references[ref.index].symbolIndex = symbolIndex;
				break;
			default:
				break;
			}
		}
	}
};

std::string baseName(const std::string &path)
{
	size_t slash = path.find_last_of("\\/");
	return slash == std::string::npos ? path : path.substr(slash + 1);
}

}


uint64_t fingerprintShape(const File &file, int index)
{
	Hasher h;
	h.put((uint8_t)1);
	const Shape &shape = file.shapes[index];
	h.put(shape.record.rect);
	for (const ShapeComponent &c : shape.components)
	{
		h.put(c.record.fill);
		uint32_t n = (uint32_t)c.verts.size();
		h.put(n);
		if (!c.verts.empty())
			h.bytes(c.verts.data(), c.verts.size() * sizeof(Vert));
	}
	return h.value;
}

uint64_t fingerprintBitmap(const File &file, int index)
{
	Hasher h;
	h.put((uint8_t)3);
	const Bitmap &b = file.bitmaps[index];
	h.put(b.format);
	h.put(b.width);
	h.put(b.height);
	h.put(b.zlibDataOffset);
	const uint8_t *data = file.bitmapData(index);
	if (data)
		h.bytes(data, (size_t)b.size);
	return h.value;
}

uint64_t fingerprintEditText(const File &file, int index)
{
	Hasher h;
	h.put((uint8_t)5);
	EditText t = file.edittexts[index];
	h.put(t);
	return h.value;
}

uint64_t fingerprintTimeline(const File &file, int index)
{
	Hasher h;
	h.put((uint8_t)2);
	const Timeline &t = file.timelines[index];
	h.put(t.record.rect);
	for (const Frame &frame : t.frames)
	{
		h.str(frame.label());
		uint32_t n = (uint32_t)frame.events.size();
		h.put(n);
		for (const TimelineEvent &e : frame.events)
		{
			h.put(e.eventType);
			h.put(e.objectType);
			h.put(e.ratio);
			h.put(e.depth);
			h.put(e.index);
			h.put(e.clipDepth);
			h.str(file.eventName(e.nameIndex));
			if (e.eventType & Event_Matrix)
				h.put(e.matrix);
			if (e.eventType & Event_ColorTransform)
				h.put(e.colorTransform);
		}
	}
	return h.value;
}

uint64_t fingerprintReference(const File &file, int index)
{
	Hasher h;
	h.put((uint8_t)4);
	const Reference &ref = file.references[index];
	h.str(fixedString(ref.name));
	if (ref.fileIndex >= 0 && ref.fileIndex < (int)file.importAssets.size())
		h.str(fixedString(file.importAssets[ref.fileIndex].name));
	return h.value;
}

uint64_t fingerprintFont(const File &file, int index)
{
	Hasher h;
	h.put((uint8_t)7);
	h.put(file.fontNames[index].id);
	h.str(fixedString(file.fontNames[index].fontName));
	return h.value;
}

bool isSwfData(const uint8_t *data, size_t size)
{
	return size >= 8 && (data[0] == 'F' || data[0] == 'C' || data[0] == 'Z') && data[1] == 'W' && data[2] == 'S';
}


bool loadSwf(const std::vector<uint8_t> &data, const std::string &fileName, File &out, std::string *error)
{
	auto fail = [error](const std::string &message) {
		if (error)
			*error = message;
		return false;
	};
	if (!isSwfData(data.data(), data.size()))
		return fail("The file is not a SWF movie.");
	if (data[0] == 'Z')
		return fail("LZMA-compressed SWF files are not supported. Re-save the movie with zlib compression or none.");

	uint32_t declared = (uint32_t)data[4] | (uint32_t)data[5] << 8 | (uint32_t)data[6] << 16 | (uint32_t)data[7] << 24;
	std::vector<uint8_t> body;
	if (data[0] == 'C')
	{
		if (!zlibInflate(data.data() + 8, data.size() - 8, body, declared > 8 ? declared - 8 : 0))
			return fail("The SWF data could not be decompressed.");
	}
	else
	{
		body.assign(data.begin() + 8, data.end());
	}

	auto source = std::make_shared<SwfSource>();
	source->version = data[3];
	source->compression = (char)data[0];

	File file = File::createEmpty(0, 0, baseName(fileName));
	file.timelines.clear();
	Timeline root = {};
	root.record.symbolIndex = -1;
	file.timelines.push_back(root);
	source->originalIds[(int)ObjectType::Timeline].push_back(0);

	ByteReader r(body.data(), body.size());
	TwipRect frame = readRect(r);
	file.header.frameSize = { frame.xMin / 20.0f, frame.xMax / 20.0f, frame.yMin / 20.0f, frame.yMax / 20.0f };
	source->frameRate = r.u16();
	r.u16();
	if (r.bad)
		return fail("The SWF header is damaged.");

	Loader loader(file, *source);
	std::vector<SwfTag> rootTags;
	std::vector<uint16_t> unusedDeps;
	int rootFrame = 0;
	uint32_t tagOrdinal = 0;

	ByteWriter rootTimeline;
	while (r.has(2))
	{
		uint16_t header = r.u16();
		uint16_t code = header >> 6;
		uint32_t length = header & 63;
		if (length == 63)
			length = r.u32();
		if (!r.has(length))
		{
			loader.warn("The SWF was truncated; the readable part was loaded.");
			break;
		}
		SwfTag tag;
		tag.code = code;
		tag.body.assign(r.data + r.pos, r.data + r.pos + length);
		r.skip(length);
		if (isDefinitionTag(code) && tag.body.size() >= 2)
			source->idOrder.emplace((uint16_t)(tag.body[0] | tag.body[1] << 8), tagOrdinal);
		++tagOrdinal;

		switch (code)
		{
		case Tag_End:
			r.pos = r.size;
			break;
		case Tag_ShowFrame:
		case Tag_PlaceObject:
		case Tag_PlaceObject2:
		case Tag_PlaceObject3:
		case Tag_RemoveObject:
		case Tag_RemoveObject2:
		case Tag_FrameLabel:
			writeTag(rootTimeline, code, tag.body);
			if (code == Tag_ShowFrame)
				++rootFrame;
			break;
		case Tag_FileAttributes:
		case Tag_Metadata:
		case Tag_SetBackgroundColor:
		case 65:
		case 64:
		case 58:
		case 24:
		case 41:
		case 63:
			source->headerTags.push_back(tag);
			break;
		case Tag_DefineSceneAndFrameLabelData:
		{
			source->hadSceneData = true;
			ByteReader t(tag.body.data(), tag.body.size());
			auto encodedU32 = [&t]() {
				uint32_t v = 0;
				for (int i = 0; i < 5; ++i)
				{
					uint8_t b = t.u8();
					v |= (uint32_t)(b & 0x7f) << (7 * i);
					if (!(b & 0x80))
						break;
				}
				return v;
			};
			uint32_t scenes = encodedU32();
			for (uint32_t i = 0; i < scenes && !t.bad; ++i)
			{
				source->sceneOffsets.push_back(encodedU32());
				source->sceneNames.push_back(t.cstr());
			}
			break;
		}
		case Tag_DoABC:
		case Tag_DoABC1:
		case Tag_DoAction:
		case Tag_DoInitAction:
			source->rootFrameTags[rootFrame].push_back(tag);
			break;
		case Tag_JPEGTables:
			loader.jpegTables = tag.body;
			source->headerTags.push_back(tag);
			break;
		case Tag_DefineBits:
		case Tag_DefineBitsJPEG2:
		case Tag_DefineBitsJPEG3:
		case Tag_DefineBitsJPEG4:
		case Tag_DefineBitsLossless:
		case Tag_DefineBitsLossless2:
			if (!loader.defineBitmap(tag))
			{
				source->rawDefinitions.push_back(tag);
				source->reservedIds.insert((uint16_t)(tag.body.size() >= 2 ? tag.body[0] | tag.body[1] << 8 : 0));
			}
			break;
		case Tag_DefineShape:
		case Tag_DefineShape2:
		case Tag_DefineShape3:
		case Tag_DefineShape4:
			loader.defineShape(tag);
			break;
		case Tag_DefineFont:
		case Tag_DefineFont2:
		case Tag_DefineFont3:
		case Tag_DefineFont4:
			loader.defineFont(tag);
			break;
		case Tag_DefineFontAlignZones:
		case Tag_DefineFontName:
		case Tag_DefineFontInfo:
		case Tag_DefineFontInfo2:
		{
			uint16_t id = (uint16_t)(tag.body.size() >= 2 ? tag.body[0] | tag.body[1] << 8 : 0);
			source->fontTags[id].push_back(tag);
			break;
		}
		case Tag_CSMTextSettings:
		{
			uint16_t id = (uint16_t)(tag.body.size() >= 2 ? tag.body[0] | tag.body[1] << 8 : 0);
			auto it = loader.dictionary.find(id);
			bool attached = false;
			if (it != loader.dictionary.end() && it->second.type == ObjectType::EditText)
			{
				uint64_t fp = loader.dictionaryFingerprints[id];
				auto original = source->originals.find(fp);
				if (original != source->originals.end())
					for (SwfOriginal &o : original->second)
						if (o.id == id && !attached)
						{
							o.tags.push_back(tag);
							attached = true;
						}
			}
			if (!attached)
				loader.pendingEditTags[id].push_back(tag);
			break;
		}
		case Tag_DefineEditText:
			loader.defineEditText(tag);
			break;
		case Tag_DefineSprite:
			loader.defineSprite(tag);
			break;
		case Tag_DefineScalingGrid:
		{
			ByteReader t(tag.body.data(), tag.body.size());
			uint16_t id = t.u16();
			TwipRect splitter = readRect(t);
			auto it = loader.dictionary.find(id);
			if (it != loader.dictionary.end() && it->second.type == ObjectType::Timeline)
			{
				file.timelines[it->second.index].record.rect = { splitter.xMin / 20.0f, splitter.xMax / 20.0f, splitter.yMin / 20.0f, splitter.yMax / 20.0f };
				loader.scaleGrids[id] = tag;
			}
			else
			{
				source->rawDefinitions.push_back(tag);
				loader.warn("Scaling grids on shapes or buttons are kept but cannot be edited.");
			}
			break;
		}
		case Tag_ImportAssets:
		case Tag_ImportAssets2:
			loader.defineImports(tag);
			break;
		case Tag_ExportAssets:
		case Tag_SymbolClass:
			loader.defineSymbols(tag);
			break;
		default:
		{
			source->rawDefinitions.push_back(tag);
			if (tag.body.size() >= 2)
				source->reservedIds.insert((uint16_t)(tag.body[0] | tag.body[1] << 8));
			loader.warn("The movie contains objects FUI cannot represent (tag " + std::to_string(code) + "); they are kept unchanged.");
			break;
		}
		}
	}

	rootTimeline.u16(0);
	loader.readTimeline(rootTimeline.out.data(), rootTimeline.out.size(), file.timelines[0], 0, 0, nullptr, nullptr);
	loader.resolveClassPlacements();
	while (file.timelines[0].frames.size() > (size_t)std::max(rootFrame, 1) && file.timelines[0].frames.back().events.empty() && !file.timelines[0].frames.back().record.frameName[0])
		file.timelines[0].frames.pop_back();
	loader.finishSprites();

	file.swf = source;
	out = std::move(file);
	return true;
}


namespace
{

struct Saver
{
	const File &file;
	const SwfSource *source;
	std::string *error;

	std::vector<uint16_t> ids[8];
	std::set<uint16_t> used;
	uint16_t nextId = 1;
	std::map<uint16_t, uint64_t> idFingerprint;
	std::vector<uint64_t> fingerprints[8];
	std::vector<bool> bitmapNeeded;

	Saver(const File &f, std::string *e) : file(f), source(f.swf.get()), error(e) {}

	uint16_t allocate()
	{
		while (used.count(nextId) || (source && source->reservedIds.count(nextId)))
			++nextId;
		used.insert(nextId);
		return nextId++;
	}

	const SwfOriginal *original(uint64_t fp, uint16_t id) const
	{
		if (!source)
			return nullptr;
		auto it = source->originals.find(fp);
		if (it == source->originals.end())
			return nullptr;
		for (const SwfOriginal &o : it->second)
			if (o.id == id)
				return &o;
		return nullptr;
	}

	uint16_t freeOriginalId(uint64_t fp) const
	{
		if (!source)
			return 0;
		auto it = source->originals.find(fp);
		if (it == source->originals.end())
			return 0;
		for (const SwfOriginal &o : it->second)
			if (o.id && !used.count(o.id))
				return o.id;
		return 0;
	}

	void assign(ObjectType type, size_t count, uint64_t (*fingerprint)(const File &, int))
	{
		int t = (int)type;
		ids[t].assign(count, 0);
		fingerprints[t].resize(count);
		for (size_t i = 0; i < count; ++i)
			fingerprints[t][i] = fingerprint(file, (int)i);
	}

	bool skipId(int t, size_t i) const
	{
		if (t == (int)ObjectType::Timeline && i == 0)
			return true;
		if (t == (int)ObjectType::Reference)
			return !source || !source->idReferences.count(fixedString(file.references[i].name));
		return false;
	}

	void claimAll()
	{
		if (source)
			for (uint16_t id : source->reservedIds)
				used.insert(id);
		for (int t = 0; t < 8; ++t)
		{
			for (size_t i = 0; i < ids[t].size(); ++i)
			{
				if (skipId(t, i) || ids[t][i])
					continue;
				uint16_t id = freeOriginalId(fingerprints[t][i]);
				if (id)
				{
					ids[t][i] = id;
					used.insert(id);
				}
			}
		}
		for (int t = 0; t < 8; ++t)
		{
			for (size_t i = 0; i < ids[t].size(); ++i)
			{
				if (ids[t][i] || skipId(t, i))
					continue;
				uint16_t preferred = 0;
				if (source && i < source->originalIds[t].size())
					preferred = source->originalIds[t][i];
				if (preferred && !used.count(preferred))
				{
					ids[t][i] = preferred;
					used.insert(preferred);
				}
			}
		}
		for (int t = 0; t < 8; ++t)
			for (size_t i = 0; i < ids[t].size(); ++i)
			{
				if (skipId(t, i))
					continue;
				if (!ids[t][i])
					ids[t][i] = allocate();
				idFingerprint[ids[t][i]] = fingerprints[t][i];
			}
	}

	bool reusable(const SwfOriginal *o, uint16_t id) const
	{
		if (!o || o->id != id || o->tags.empty())
			return false;
		for (const auto &dep : o->deps)
		{
			auto it = idFingerprint.find(dep.first);
			if (it == idFingerprint.end() || it->second != dep.second)
				return false;
		}
		return true;
	}

	uint16_t objectId(ObjectType type, int index) const
	{
		int t = (int)type;
		if (index < 0 || index >= (int)ids[t].size())
			return 0;
		return ids[t][index];
	}


	std::vector<uint8_t> buildShape(int index, uint16_t id)
	{
		const Shape &shape = file.shapes[index];
		ByteWriter w;
		w.u16(id);
		TwipRect bounds = { twips(shape.record.rect.minX), twips(shape.record.rect.maxX), twips(shape.record.rect.minY), twips(shape.record.rect.maxY) };
		if (shape.record.rect.empty())
		{
			bool first = true;
			for (const ShapeComponent &c : shape.components)
				for (const Vert &v : c.verts)
				{
					int32_t x = twips(v.x), y = twips(v.y);
					if (first)
					{
						bounds = { x, x, y, y };
						first = false;
					}
					bounds.xMin = std::min(bounds.xMin, x);
					bounds.xMax = std::max(bounds.xMax, x);
					bounds.yMin = std::min(bounds.yMin, y);
					bounds.yMax = std::max(bounds.yMax, y);
				}
		}
		writeRect(w, bounds);

		bool firstLayer = true;
		int32_t penX = 0, penY = 0;
		auto writeFillStyle = [&](const FillStyle &fill) {
			if (fill.type == 1 || fill.bitmapIndex < 0 || fill.bitmapIndex >= (int)file.bitmaps.size())
			{
				Color c = colorFromFile(fill.color);
				if (fill.type != 1)
					c = { 0, 0, 0, 0 };
				w.u8(0x00);
				w.u8(c.r);
				w.u8(c.g);
				w.u8(c.b);
				w.u8(c.a);
				return;
			}
			const Bitmap &bitmap = file.bitmaps[fill.bitmapIndex];
			Matrix m;
			if (fill.type == 3)
			{
				Matrix box = { 32768.0f * 0.05f / std::max(1, bitmap.width), 0.0f, 0.0f, 32768.0f * 0.05f / std::max(1, bitmap.height), -16384.0f * 0.05f, -16384.0f * 0.05f };
				m = fill.matrix * box;
				w.u8(0x40);
			}
			else
			{
				m = fill.matrix;
				w.u8(0x41);
			}
			bitmapNeeded[fill.bitmapIndex] = true;
			w.u16(objectId(ObjectType::Bitmap, fill.bitmapIndex));
			Matrix scaled = { m.scaleX * 20.0f, m.rotateSkew0 * 20.0f, m.rotateSkew1 * 20.0f, m.scaleY * 20.0f, m.translateX, m.translateY };
			writeMatrix(w, scaled);
		};

		for (const ShapeComponent &component : shape.components)
		{
			if (firstLayer)
			{
				w.u8(1);
				writeFillStyle(component.record.fill);
				w.u8(0);
				w.ub(1, 4);
				w.ub(0, 4);
			}

			struct Point
			{
				int32_t x, y;
				bool operator<(const Point &o) const { return x != o.x ? x < o.x : y < o.y; }
				bool operator==(const Point &o) const { return x == o.x && y == o.y; }
			};
			std::map<std::pair<Point, Point>, int> edges;
			for (size_t v = 0; v + 2 < component.verts.size(); v += 3)
			{
				Point p[3];
				for (int k = 0; k < 3; ++k)
					p[k] = { twips(component.verts[v + k].x), twips(component.verts[v + k].y) };
				long long area = (long long)(p[1].x - p[0].x) * (p[2].y - p[0].y) - (long long)(p[2].x - p[0].x) * (p[1].y - p[0].y);
				if (area == 0)
					continue;
				if (area < 0)
					std::swap(p[1], p[2]);
				for (int k = 0; k < 3; ++k)
				{
					Point a = p[k], b = p[(k + 1) % 3];
					auto reverse = edges.find({ b, a });
					if (reverse != edges.end())
					{
						if (--reverse->second == 0)
							edges.erase(reverse);
					}
					else
					{
						++edges[{ a, b }];
					}
				}
			}
			std::multimap<Point, Point> outgoing;
			for (const auto &e : edges)
				for (int k = 0; k < e.second; ++k)
					outgoing.insert({ e.first.first, e.first.second });

			bool styleSet = false;
			if (!firstLayer)
			{
				w.ub(0, 1);
				w.ub(0x10, 5);
				w.flush();
				w.u8(1);
				writeFillStyle(component.record.fill);
				w.u8(0);
				w.ub(1, 4);
				w.ub(0, 4);
			}
			firstLayer = false;
			while (!outgoing.empty())
			{
				auto it = outgoing.begin();
				Point start = it->first;
				Point at = it->second;
				outgoing.erase(it);
				w.ub(0, 1);
				uint32_t flags = 0x01 | (styleSet ? 0 : 0x06);
				w.ub(flags, 5);
				int n = std::max(signedBits(start.x), signedBits(start.y));
				w.ub((uint32_t)n, 5);
				w.sb(start.x, n);
				w.sb(start.y, n);
				if (!styleSet)
				{
					w.ub(0, 1);
					w.ub(1, 1);
					styleSet = true;
				}
				penX = start.x;
				penY = start.y;
				auto line = [&](Point to) {
					int32_t dx = to.x - penX, dy = to.y - penY;
					w.ub(1, 1);
					w.ub(1, 1);
					int bits = std::max({ signedBits(dx), signedBits(dy), 2 });
					w.ub((uint32_t)(bits - 2), 4);
					if (dx != 0 && dy != 0)
					{
						w.ub(1, 1);
						w.sb(dx, bits);
						w.sb(dy, bits);
					}
					else
					{
						w.ub(0, 1);
						w.ub(dx == 0, 1);
						w.sb(dx == 0 ? dy : dx, bits);
					}
					penX = to.x;
					penY = to.y;
				};
				line(at);
				while (!(at == start))
				{
					auto next = outgoing.find(at);
					if (next == outgoing.end())
						break;
					Point to = next->second;
					outgoing.erase(next);
					line(to);
					at = to;
				}
			}
		}
		if (firstLayer)
		{
			w.u8(0);
			w.u8(0);
			w.ub(0, 4);
			w.ub(0, 4);
		}
		w.ub(0, 1);
		w.ub(0, 5);
		w.flush();
		return w.out;
	}


	SwfTag buildBitmap(int index, uint16_t id)
	{
		const Bitmap &bitmap = file.bitmaps[index];
		const uint8_t *data = file.bitmapData(index);
		SwfTag tag;
		ByteWriter w;
		w.u16(id);
		if (bitmap.format == 6 || bitmap.format == 7)
		{
			tag.code = Tag_DefineBitsJPEG2;
			w.bytes(data, bitmap.size);
		}
		else if (bitmap.format == 8 && bitmap.zlibDataOffset > 0 && bitmap.zlibDataOffset < bitmap.size)
		{
			tag.code = Tag_DefineBitsJPEG3;
			w.u32((uint32_t)bitmap.zlibDataOffset);
			w.bytes(data, bitmap.size);
		}
		else
		{
			Pixels pixels;
			tag.code = Tag_DefineBitsLossless2;
			if (!decodeBitmap(file, index, pixels))
			{
				pixels.width = std::max(1, bitmap.width);
				pixels.height = std::max(1, bitmap.height);
				pixels.bgra.assign((size_t)pixels.width * pixels.height, 0);
			}
			std::vector<uint8_t> raw;
			raw.reserve(pixels.bgra.size() * 4);
			for (uint32_t p : pixels.bgra)
			{
				uint8_t b = (uint8_t)(p & 0xff), g = (uint8_t)(p >> 8 & 0xff), r = (uint8_t)(p >> 16 & 0xff), a = (uint8_t)(p >> 24);
				r = (uint8_t)((r * a + 127) / 255);
				g = (uint8_t)((g * a + 127) / 255);
				b = (uint8_t)((b * a + 127) / 255);
				raw.push_back(a);
				raw.push_back(r);
				raw.push_back(g);
				raw.push_back(b);
			}
			w.u8(5);
			w.u16((uint16_t)pixels.width);
			w.u16((uint16_t)pixels.height);
			w.bytes(zlibCompress(raw));
		}
		tag.body = std::move(w.out);
		return tag;
	}


	static std::string stripHtml(const std::string &html)
	{
		std::string out;
		bool inTag = false;
		for (char c : html)
		{
			if (c == '<')
				inTag = true;
			else if (c == '>')
				inTag = false;
			else if (!inTag)
				out.push_back(c);
		}
		return out;
	}

	SwfTag buildEditText(int index, uint16_t id)
	{
		const EditText &text = file.edittexts[index];
		uint8_t f1 = 0x40 | 0x20, f2 = 0x01;
		uint16_t maxLength = 0, leftMargin = 0, rightMargin = 0, indent = 0;
		int16_t leading = 2 * 20;
		std::string variable;
		if (source && index < (int)source->originalIds[(int)ObjectType::EditText].size())
		{
			uint16_t oldId = source->originalIds[(int)ObjectType::EditText][index];
			const SwfTag *found = nullptr;
			for (const auto &entry : source->originals)
				for (const SwfOriginal &o : entry.second)
					if (o.id == oldId && !o.tags.empty() && o.tags[0].code == Tag_DefineEditText)
						found = &o.tags[0];
			if (found)
			{
				const SwfTag &old = *found;
				ByteReader r(old.body.data(), old.body.size());
				r.u16();
				readRect(r);
				f1 = r.u8();
				f2 = r.u8();
				if (f1 & 0x01)
					r.u16();
				if (f2 & 0x80)
					r.cstr();
				if ((f1 & 0x01) || (f2 & 0x80))
					r.u16();
				if (f1 & 0x04)
					r.u32();
				if (f1 & 0x02)
					maxLength = r.u16();
				if (f2 & 0x20)
				{
					r.u8();
					leftMargin = r.u16();
					rightMargin = r.u16();
					indent = r.u16();
					leading = r.s16();
				}
				variable = r.cstr();
			}
		}
		std::string html = fixedString(text.htmlTextFormat);
		bool isHtml = !html.empty() && html[0] == '<';
		f1 = (uint8_t)((f1 & 0x7a) | 0x80 | 0x04 | 0x01 | (maxLength ? 0x02 : 0));
		f2 = (uint8_t)((f2 & ~0xa2) | 0x20 | (isHtml ? 0x02 : 0));
		ByteWriter w;
		w.u16(id);
		TwipRect bounds = { twips(text.rect.minX), twips(text.rect.maxX), twips(text.rect.minY), twips(text.rect.maxY) };
		writeRect(w, bounds);
		w.u8(f1);
		w.u8(f2);
		uint16_t fontId = 0;
		for (int i = 0; i < (int)file.fontNames.size(); ++i)
			if (file.fontNames[i].id == text.fontId)
				fontId = objectId(ObjectType::Stage, i);
		w.u16(fontId ? fontId : (uint16_t)text.fontId);
		w.u16((uint16_t)std::lround(std::max(0.0f, text.fontScale) * 20.0f));
		Color c = colorFromFile(text.color);
		w.u8(c.r);
		w.u8(c.g);
		w.u8(c.b);
		w.u8(c.a);
		if (maxLength)
			w.u16(maxLength);
		w.u8((uint8_t)(text.alignment & 3));
		w.u16(leftMargin);
		w.u16(rightMargin);
		w.u16(indent);
		w.u16((uint16_t)leading);
		w.cstr(variable);
		w.cstr(isHtml ? html : stripHtml(html));
		SwfTag tag;
		tag.code = Tag_DefineEditText;
		tag.body = std::move(w.out);
		return tag;
	}


	void writeTimelineTags(ByteWriter &w, int index, uint16_t ownerId, bool root)
	{
		const Timeline &timeline = file.timelines[index];
		std::map<uint16_t, std::pair<int, int>> placed;
		for (size_t f = 0; f < timeline.frames.size(); ++f)
		{
			const Frame &frame = timeline.frames[f];
			std::string label = frame.label();
			if (!label.empty())
			{
				std::vector<uint8_t> body(label.begin(), label.end());
				body.push_back(0);
				writeTag(w, Tag_FrameLabel, body);
			}
			for (const TimelineEvent &event : frame.events)
			{
				if (event.eventType & Event_Remove)
				{
					ByteWriter t;
					t.u16(event.depth);
					writeTag(w, Tag_RemoveObject2, t.out);
					placed.erase(event.depth);
					continue;
				}
				bool place = (event.eventType & Event_Place) != 0;
				uint16_t character = 0;
				std::string placedClass;
				if (place)
				{
					character = objectId((ObjectType)event.objectType, event.index);
					if (!character && event.objectType == (uint8_t)ObjectType::Reference && event.index < file.references.size())
						placedClass = fixedString(file.references[event.index].name);
					else if (!character)
						continue;
				}
				auto existing = placed.find(event.depth);
				bool move = !place || existing != placed.end();
				bool replace = place && move;
				bool hasMatrix = (event.eventType & Event_Matrix) != 0 || (place && !move);
				bool hasCx = (event.eventType & Event_ColorTransform) && (!event.colorTransform.isIdentity() || !place);
				if (place && move && existing != placed.end() && existing->second == std::make_pair((int)event.objectType, (int)event.index))
					replace = false;
				std::string name = place ? file.eventName(event.nameIndex) : std::string();

				const SwfPlaceExtra *extra = nullptr;
				if (source)
				{
					auto it = source->placeExtras.find((uint64_t)ownerId << 32 | (uint64_t)f << 16 | event.depth);
					if (it != source->placeExtras.end())
						extra = &it->second;
				}

				uint8_t flags = 0;
				if (move)
					flags |= 0x01;
				if (place && (!move || replace) && character)
					flags |= 0x02;
				if (hasMatrix)
					flags |= 0x04;
				if (hasCx)
					flags |= 0x08;
				if (place && event.ratio)
					flags |= 0x10;
				if (!name.empty() && (!move || replace))
					flags |= 0x20;
				if (place && event.clipDepth)
					flags |= 0x40;
				if (extra && extra->hasClipActions)
					flags |= 0x80;
				uint8_t flags2 = 0;
				if (!placedClass.empty() && (!move || replace))
					flags2 |= 0x08;
				if ((flags & 0x02) && event.objectType == (uint8_t)ObjectType::Bitmap)
					flags2 |= 0x10;
				if (extra)
				{
					if (extra->hasFilters) flags2 |= 0x01;
					if (extra->hasBlendMode) flags2 |= 0x02;
					if (extra->hasCacheAsBitmap) flags2 |= 0x04;
					if (extra->hasClassName) flags2 |= 0x08;
					if (extra->hasVisible) flags2 |= 0x20;
					if (extra->hasBackground) flags2 |= 0x40;
				}
				bool v3 = flags2 != 0;
				ByteWriter t;
				t.u8(flags);
				if (v3)
					t.u8(flags2);
				t.u16(event.depth);
				if (flags2 & 0x08)
					t.cstr(!placedClass.empty() && (!move || replace) ? placedClass : extra->className);
				if (flags & 0x02)
					t.u16(character);
				if (hasMatrix)
					writeMatrix(t, (event.eventType & Event_Matrix) ? event.matrix : Matrix::identity());
				if (hasCx)
					writeCxform(t, event.colorTransform);
				if (flags & 0x10)
					t.u16(event.ratio);
				if (flags & 0x20)
					t.cstr(name);
				if (flags & 0x40)
					t.u16(event.clipDepth);
				if (v3 && extra)
				{
					if (extra->hasFilters) t.bytes(extra->filters);
					if (extra->hasBlendMode) t.u8(extra->blendMode);
					if (extra->hasCacheAsBitmap) t.u8(extra->cacheAsBitmap);
					if (extra->hasVisible) t.u8(extra->visible);
					if (extra->hasBackground) t.u32(extra->background);
				}
				if (extra && extra->hasClipActions)
					t.bytes(extra->clipActions);
				if (!(flags & 0x0f) && !(flags & 0xf0) && !v3)
					continue;
				writeTag(w, v3 ? Tag_PlaceObject3 : Tag_PlaceObject2, t.out);
				if (place)
					placed[event.depth] = { (int)event.objectType, (int)event.index };
			}
			if (root && source)
			{
				auto scripts = source->rootFrameTags.find((int)f);
				if (scripts != source->rootFrameTags.end())
					for (const SwfTag &tag : scripts->second)
						writeRawTag(w, tag);
			}
			if (root && f == 0)
				writeSymbols(w);
			writeTag(w, Tag_ShowFrame, {});
		}
	}

	std::vector<uint16_t> timelineDeps(int index) const
	{
		std::vector<uint16_t> deps;
		for (const Frame &frame : file.timelines[index].frames)
			for (const TimelineEvent &event : frame.events)
				if (event.eventType & Event_Place)
				{
					uint16_t id = objectId((ObjectType)event.objectType, event.index);
					if (id)
						deps.push_back(id);
				}
		return deps;
	}

	void writeSymbols(ByteWriter &w)
	{
		std::vector<std::pair<uint16_t, std::string>> entries;
		for (const Symbol &symbol : file.symbols)
		{
			ObjectType type = (ObjectType)symbol.objectType;
			uint16_t id = 0;
			if (type == ObjectType::Timeline && symbol.index == 0)
				id = 0;
			else
			{
				id = objectId(type, symbol.index);
				if (!id)
					continue;
			}
			std::string name = fixedString(symbol.name);
			if (type == ObjectType::Reference)
				continue;
			entries.push_back({ id, name });
		}
		if (source)
			entries.insert(entries.end(), source->rawSymbols.begin(), source->rawSymbols.end());
		if (entries.empty())
			return;
		bool exportAssets = source && source->usedExportAssets && !source->usedSymbolClass;
		ByteWriter t;
		t.u16((uint16_t)entries.size());
		for (const auto &entry : entries)
		{
			t.u16(entry.first);
			t.cstr(entry.second);
		}
		writeTag(w, exportAssets ? Tag_ExportAssets : Tag_SymbolClass, t.out);
	}

	bool save(std::vector<uint8_t> &out)
	{
		assign(ObjectType::Shape, file.shapes.size(), fingerprintShape);
		assign(ObjectType::Bitmap, file.bitmaps.size(), fingerprintBitmap);
		assign(ObjectType::EditText, file.edittexts.size(), fingerprintEditText);
		assign(ObjectType::Timeline, file.timelines.size(), fingerprintTimeline);
		assign(ObjectType::Reference, file.references.size(), fingerprintReference);
		assign(ObjectType::Stage, file.fontNames.size(), fingerprintFont);
		for (size_t i = 0; i < file.fontNames.size(); ++i)
		{
			uint16_t id = (uint16_t)file.fontNames[i].id;
			if (id && !used.count(id))
			{
				ids[(int)ObjectType::Stage][i] = id;
				used.insert(id);
			}
		}
		claimAll();
		bitmapNeeded.assign(file.bitmaps.size(), false);

		ByteWriter defs;

		std::map<int, std::vector<std::pair<uint16_t, std::string>>> imports;
		for (size_t i = 0; i < file.references.size(); ++i)
			if (ids[(int)ObjectType::Reference][i])
				imports[file.references[i].fileIndex].push_back({ ids[(int)ObjectType::Reference][i], fixedString(file.references[i].name) });
		for (int asset = 0; asset < (int)file.importAssets.size(); ++asset)
		{
			const auto &group = imports[asset];
			ByteWriter t;
			t.cstr(fixedString(file.importAssets[asset].name));
			t.u8(1);
			t.u8(0);
			t.u16((uint16_t)group.size());
			for (const auto &entry : group)
			{
				t.u16(entry.first);
				t.cstr(entry.second);
			}
			writeTag(defs, Tag_ImportAssets2, t.out);
		}

		struct Unit
		{
			uint16_t id = 0;
			double position = 0;
			int previous = -1;
			std::vector<uint16_t> deps;
			std::vector<uint8_t> bytes;
			int state = 0;
		};
		std::vector<Unit> units;
		std::vector<SwfTag> trailing;
		int lastInGroup = -1;
		double lastPosition = -1;
		auto beginGroup = [&]() {
			lastInGroup = -1;
			lastPosition = -1;
		};
		auto addUnit = [&](uint16_t id, std::vector<uint16_t> deps, std::vector<uint8_t> bytes) {
			Unit unit;
			unit.id = id;
			const std::map<uint16_t, uint32_t> *order = source ? &source->idOrder : nullptr;
			auto known = order ? order->find(id) : std::map<uint16_t, uint32_t>::const_iterator();
			if (order && known != order->end() && known->second > lastPosition)
				unit.position = known->second;
			else
				unit.position = lastPosition < 0 ? 1e9 + units.size() : lastPosition + 1e-6;
			lastPosition = unit.position;
			unit.previous = lastInGroup;
			unit.deps = std::move(deps);
			unit.bytes = std::move(bytes);
			units.push_back(std::move(unit));
			lastInGroup = (int)units.size() - 1;
		};
		auto rawBytes = [](const std::vector<SwfTag> &tags) {
			ByteWriter w;
			for (const SwfTag &tag : tags)
				writeRawTag(w, tag);
			return w.out;
		};

		beginGroup();
		if (source)
			for (const SwfTag &tag : source->rawDefinitions)
			{
				if (tag.code == Tag_DefineScalingGrid || tag.body.size() < 2)
					trailing.push_back(tag);
				else
					addUnit((uint16_t)(tag.body[0] | tag.body[1] << 8), {}, rawBytes({ tag }));
			}

		beginGroup();
		for (size_t i = 0; i < file.fontNames.size(); ++i)
		{
			uint16_t id = ids[(int)ObjectType::Stage][i];
			uint16_t originalId = (uint16_t)file.fontNames[i].id;
			if (source && id == originalId)
			{
				auto tags = source->fontTags.find(originalId);
				if (tags != source->fontTags.end())
				{
					addUnit(id, {}, rawBytes(tags->second));
					continue;
				}
			}
			std::string name = fixedString(file.fontNames[i].fontName);
			ByteWriter t;
			t.u16(id);
			t.u8(0x04);
			t.u8(0);
			t.u8((uint8_t)std::min<size_t>(name.size(), 255));
			t.bytes((const uint8_t *)name.data(), std::min<size_t>(name.size(), 255));
			t.u16(0);
			t.u16(2);
			ByteWriter w;
			writeTag(w, Tag_DefineFont3, t.out);
			addUnit(id, {}, w.out);
		}

		beginGroup();
		for (size_t i = 0; i < file.shapes.size(); ++i)
		{
			uint16_t id = ids[(int)ObjectType::Shape][i];
			const SwfOriginal *o = original(fingerprints[(int)ObjectType::Shape][i], id);
			std::vector<uint16_t> deps;
			if (reusable(o, id))
			{
				for (const auto &dep : o->deps)
				{
					deps.push_back(dep.first);
					for (size_t b = 0; b < ids[(int)ObjectType::Bitmap].size(); ++b)
						if (ids[(int)ObjectType::Bitmap][b] == dep.first)
							bitmapNeeded[b] = true;
				}
				addUnit(id, deps, rawBytes(o->tags));
				continue;
			}
			ByteWriter w;
			writeTag(w, Tag_DefineShape3, buildShape((int)i, id));
			for (const ShapeComponent &c : file.shapes[i].components)
				if (c.record.fill.type != 1)
				{
					uint16_t dep = objectId(ObjectType::Bitmap, c.record.fill.bitmapIndex);
					if (dep)
						deps.push_back(dep);
				}
			addUnit(id, deps, w.out);
		}
		beginGroup();
		for (size_t i = 0; i < file.bitmaps.size(); ++i)
		{
			bool generated = source && source->generatedBitmaps.count(fingerprints[(int)ObjectType::Bitmap][i]);
			if (generated && !bitmapNeeded[i] && file.bitmaps[i].symbolIndex < 0)
				continue;
			uint16_t id = ids[(int)ObjectType::Bitmap][i];
			const SwfOriginal *o = original(fingerprints[(int)ObjectType::Bitmap][i], id);
			if (reusable(o, id))
			{
				addUnit(id, {}, rawBytes(o->tags));
				continue;
			}
			addUnit(id, {}, rawBytes({ buildBitmap((int)i, id) }));
		}

		beginGroup();
		for (size_t i = 0; i < file.edittexts.size(); ++i)
		{
			uint16_t id = ids[(int)ObjectType::EditText][i];
			const SwfOriginal *o = original(fingerprints[(int)ObjectType::EditText][i], id);
			std::vector<uint16_t> deps;
			for (size_t f = 0; f < file.fontNames.size(); ++f)
				if (file.fontNames[f].id == file.edittexts[i].fontId)
					deps.push_back(ids[(int)ObjectType::Stage][f]);
			if (reusable(o, id))
			{
				addUnit(id, deps, rawBytes(o->tags));
				continue;
			}
			addUnit(id, deps, rawBytes({ buildEditText((int)i, id) }));
		}

		beginGroup();
		for (size_t index = 1; index < file.timelines.size(); ++index)
		{
			uint16_t id = ids[(int)ObjectType::Timeline][index];
			std::vector<uint16_t> deps = timelineDeps((int)index);
			const SwfOriginal *o = original(fingerprints[(int)ObjectType::Timeline][index], id);
			if (reusable(o, id))
			{
				addUnit(id, deps, rawBytes(o->tags));
				continue;
			}
			const Timeline &timeline = file.timelines[index];
			ByteWriter body;
			body.u16(id);
			body.u16((uint16_t)timeline.frames.size());
			uint16_t owner = source && index < source->originalIds[(int)ObjectType::Timeline].size() ? source->originalIds[(int)ObjectType::Timeline][index] : 0;
			writeTimelineTags(body, (int)index, owner ? owner : id, false);
			body.u16(0);
			ByteWriter w;
			writeTag(w, Tag_DefineSprite, body.out);
			if (!timeline.record.rect.empty())
			{
				ByteWriter grid;
				grid.u16(id);
				writeRect(grid, { twips(timeline.record.rect.minX), twips(timeline.record.rect.maxX), twips(timeline.record.rect.minY), twips(timeline.record.rect.maxY) });
				writeTag(w, Tag_DefineScalingGrid, grid.out);
			}
			addUnit(id, deps, w.out);
		}

		std::vector<size_t> order(units.size());
		for (size_t i = 0; i < order.size(); ++i)
			order[i] = i;
		std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return units[a].position < units[b].position; });
		std::map<uint16_t, size_t> unitById;
		for (size_t i = 0; i < units.size(); ++i)
			unitById.emplace(units[i].id, i);
		std::function<void(size_t)> emit = [&](size_t i) {
			if (units[i].state)
				return;
			units[i].state = 1;
			if (units[i].previous >= 0)
				emit((size_t)units[i].previous);
			for (uint16_t dep : units[i].deps)
			{
				auto it = unitById.find(dep);
				if (it != unitById.end() && it->second != i)
					emit(it->second);
			}
			units[i].state = 2;
			defs.bytes(units[i].bytes);
		};
		for (size_t i : order)
			emit(i);
		for (const SwfTag &tag : trailing)
			writeRawTag(defs, tag);

		ByteWriter movie;
		const Rect &frame = file.header.frameSize;
		writeRect(movie, { twips(frame.minX), twips(frame.maxX), twips(frame.minY), twips(frame.maxY) });
		movie.u16(source ? source->frameRate : (uint16_t)(30 << 8));
		const Timeline &root = file.timelines[0];
		movie.u16((uint16_t)std::max<size_t>(1, root.frames.size()));

		bool hasFileAttributes = false;
		if (source)
		{
			for (const SwfTag &tag : source->headerTags)
				hasFileAttributes = hasFileAttributes || tag.code == Tag_FileAttributes;
		}
		if (!hasFileAttributes)
		{
			bool as3 = source && !source->rootFrameTags.empty();
			writeTag(movie, Tag_FileAttributes, { (uint8_t)(as3 ? 0x08 : 0x00), 0, 0, 0 });
		}
		if (source)
		{
			for (const SwfTag &tag : source->headerTags)
				writeRawTag(movie, tag);
		}
		else
		{
			writeTag(movie, Tag_SetBackgroundColor, { 0xff, 0xff, 0xff });
		}
		if (!source || source->hadSceneData)
		{
			ByteWriter t;
			auto encoded = [&t](uint32_t v) {
				do
				{
					uint8_t b = v & 0x7f;
					v >>= 7;
					if (v)
						b |= 0x80;
					t.u8(b);
				} while (v);
			};
			size_t scenes = source && !source->sceneNames.empty() ? source->sceneNames.size() : 1;
			encoded((uint32_t)scenes);
			for (size_t i = 0; i < scenes; ++i)
			{
				uint32_t offset = source && i < source->sceneOffsets.size() ? source->sceneOffsets[i] : 0;
				encoded(std::min<uint32_t>(offset, (uint32_t)std::max<size_t>(1, root.frames.size()) - 1));
				t.cstr(source && i < source->sceneNames.size() ? source->sceneNames[i] : "Scene 1");
			}
			std::vector<std::pair<uint32_t, std::string>> labels;
			for (size_t f = 0; f < root.frames.size(); ++f)
				if (!root.frames[f].label().empty())
					labels.push_back({ (uint32_t)f, root.frames[f].label() });
			encoded((uint32_t)labels.size());
			for (const auto &label : labels)
			{
				encoded(label.first);
				t.cstr(label.second);
			}
			writeTag(movie, Tag_DefineSceneAndFrameLabelData, t.out);
		}
		movie.bytes(defs.out);
		if (root.frames.empty())
		{
			writeSymbols(movie);
			writeTag(movie, Tag_ShowFrame, {});
		}
		else
		{
			writeTimelineTags(movie, 0, 0, true);
		}
		writeTag(movie, Tag_End, {});

		uint8_t version = source ? source->version : 10;
		char compression = source ? source->compression : 'C';
		out.clear();
		out.push_back((uint8_t)(compression == 'F' ? 'F' : 'C'));
		out.push_back('W');
		out.push_back('S');
		out.push_back(version);
		uint32_t total = (uint32_t)(movie.out.size() + 8);
		for (int i = 0; i < 4; ++i)
			out.push_back((uint8_t)(total >> (8 * i)));
		if (compression == 'F')
		{
			out.insert(out.end(), movie.out.begin(), movie.out.end());
		}
		else
		{
			std::vector<uint8_t> packed = zlibCompress(movie.out);
			if (packed.empty())
			{
				if (error)
					*error = "The movie could not be compressed.";
				return false;
			}
			out.insert(out.end(), packed.begin(), packed.end());
		}
		return true;
	}
};

}

bool saveSwf(const File &file, std::vector<uint8_t> &out, std::string *error)
{
	if (file.timelines.empty())
	{
		if (error)
			*error = "The document has no root timeline.";
		return false;
	}
	Saver saver(file, error);
	return saver.save(out);
}

}

namespace fui
{

bool replaceScripts(File &file, const std::vector<uint8_t> &compiled, std::string *error)
{
	if (!file.swf)
	{
		if (error)
			*error = "The document has no SWF data to hold ActionScript.";
		return false;
	}
	File other;
	if (!loadSwf(compiled, "compiled.swf", other, error))
		return false;
	auto isAbc = [](const SwfTag &tag) { return tag.code == Tag_DoABC || tag.code == Tag_DoABC1; };
	std::shared_ptr<SwfSource> source = std::make_shared<SwfSource>(*file.swf);
	for (auto &frame : source->rootFrameTags)
		frame.second.erase(std::remove_if(frame.second.begin(), frame.second.end(), isAbc), frame.second.end());
	int added = 0;
	for (const auto &frame : other.swf->rootFrameTags)
		for (const SwfTag &tag : frame.second)
			if (isAbc(tag))
			{
				source->rootFrameTags[frame.first].push_back(tag);
				++added;
			}
	if (!added)
	{
		if (error)
			*error = "The compiled movie contains no ActionScript.";
		return false;
	}
	file.swf = source;
	return true;
}

}
