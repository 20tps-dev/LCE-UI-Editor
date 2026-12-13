#include "FuiTypes.h"

#include <algorithm>
#include <cmath>

namespace fui
{

static const float kRadToDeg = 57.29577951308232f;
static const float kDegToRad = 0.017453292519943295f;

Matrix Matrix::rotation(float radians)
{
	float c = cosf(radians);
	float s = sinf(radians);
	return { c, s, -s, c, 0.0f, 0.0f };
}

Matrix Matrix::operator*(const Matrix &rhs) const
{
	Matrix out;
	out.scaleX = scaleX * rhs.scaleX + rotateSkew1 * rhs.rotateSkew0;
	out.rotateSkew0 = rotateSkew0 * rhs.scaleX + scaleY * rhs.rotateSkew0;
	out.rotateSkew1 = scaleX * rhs.rotateSkew1 + rotateSkew1 * rhs.scaleY;
	out.scaleY = rotateSkew0 * rhs.rotateSkew1 + scaleY * rhs.scaleY;
	out.translateX = scaleX * rhs.translateX + rotateSkew1 * rhs.translateY + translateX;
	out.translateY = rotateSkew0 * rhs.translateX + scaleY * rhs.translateY + translateY;
	return out;
}

void Matrix::apply(float x, float y, float &outX, float &outY) const
{
	float tx = scaleX * x + rotateSkew1 * y + translateX;
	float ty = rotateSkew0 * x + scaleY * y + translateY;
	outX = tx;
	outY = ty;
}

Matrix Matrix::inverse() const
{
	float det = scaleX * scaleY - rotateSkew0 * rotateSkew1;
	if (det == 0.0f)
		return translation(-translateX, -translateY);
	float inv = 1.0f / det;
	Matrix out;
	out.scaleX = scaleY * inv;
	out.rotateSkew0 = -rotateSkew0 * inv;
	out.rotateSkew1 = -rotateSkew1 * inv;
	out.scaleY = scaleX * inv;
	out.translateX = (rotateSkew1 * translateY - scaleY * translateX) * inv;
	out.translateY = (rotateSkew0 * translateX - scaleX * translateY) * inv;
	return out;
}

Rect Matrix::transformRect(const Rect &rect) const
{
	float xs[4], ys[4];
	apply(rect.minX, rect.minY, xs[0], ys[0]);
	apply(rect.maxX, rect.minY, xs[1], ys[1]);
	apply(rect.maxX, rect.maxY, xs[2], ys[2]);
	apply(rect.minX, rect.maxY, xs[3], ys[3]);
	Rect out = { xs[0], xs[0], ys[0], ys[0] };
	for (int i = 1; i < 4; ++i)
	{
		out.minX = std::min(out.minX, xs[i]);
		out.maxX = std::max(out.maxX, xs[i]);
		out.minY = std::min(out.minY, ys[i]);
		out.maxY = std::max(out.maxY, ys[i]);
	}
	return out;
}

float Matrix::xScale() const
{
	return sqrtf(scaleX * scaleX + rotateSkew0 * rotateSkew0);
}

float Matrix::yScale() const
{
	float scale = sqrtf(rotateSkew1 * rotateSkew1 + scaleY * scaleY);
	return scaleX * scaleY - rotateSkew0 * rotateSkew1 < 0.0f ? -scale : scale;
}

float Matrix::skewYDegrees() const
{
	return atan2f(rotateSkew0, scaleX) * kRadToDeg;
}

float Matrix::skewXDegrees() const
{
	float sign = yScale() < 0.0f ? -1.0f : 1.0f;
	return atan2f(-rotateSkew1 * sign, scaleY * sign) * kRadToDeg;
}

float Matrix::rotationDegrees() const
{
	return skewYDegrees();
}

Matrix Matrix::compose(float x, float y, float sx, float sy, float skewXDeg, float skewYDeg)
{
	float kx = skewXDeg * kDegToRad;
	float ky = skewYDeg * kDegToRad;
	return { sx * cosf(ky), sx * sinf(ky), -sy * sinf(kx), sy * cosf(kx), x, y };
}

ColorTransform ColorTransform::operator*(const ColorTransform &rhs) const
{
	ColorTransform out;
	out.redMult = redMult * rhs.redMult;
	out.greenMult = greenMult * rhs.greenMult;
	out.blueMult = blueMult * rhs.blueMult;
	out.alphaMult = alphaMult * rhs.alphaMult;
	out.redAdd = redMult * rhs.redAdd + redAdd;
	out.greenAdd = greenMult * rhs.greenAdd + greenAdd;
	out.blueAdd = blueMult * rhs.blueAdd + blueAdd;
	out.alphaAdd = alphaMult * rhs.alphaAdd + alphaAdd;
	return out;
}

bool ColorTransform::isIdentity() const
{
	return redMult == 1.0f && greenMult == 1.0f && blueMult == 1.0f && alphaMult == 1.0f &&
		redAdd == 0.0f && greenAdd == 0.0f && blueAdd == 0.0f && alphaAdd == 0.0f;
}

const char *objectTypeName(ObjectType type)
{
	switch (type)
	{
	case ObjectType::Stage: return "Stage";
	case ObjectType::Shape: return "Shape";
	case ObjectType::Timeline: return "Movie Clip";
	case ObjectType::Bitmap: return "Bitmap";
	case ObjectType::Reference: return "Import";
	case ObjectType::EditText: return "Text Field";
	case ObjectType::CodeGenRect: return "Code Rect";
	}
	return "Unknown";
}

const char *bitmapFormatName(int32_t format)
{
	switch (format)
	{
	case 0: return "PNG (type 0)";
	case 1: return "PNG";
	case 3: return "PNG (type 3)";
	case 4: return "PNG (type 4)";
	case 6: return "JPEG";
	case 7: return "JPEG (type 7)";
	case 8: return "JPEG + zlib alpha";
	}
	return "Unknown";
}

bool isJpegFormat(int32_t format)
{
	return (unsigned int)(format - 6) < 3;
}

}
