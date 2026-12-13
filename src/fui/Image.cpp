#include "Image.h"

#include "stb_image.h"
#include "stb_image_write.h"

#include <cstdlib>

namespace fui
{

namespace
{

void swapRedBlue(std::vector<uint32_t> &pixels)
{
	for (uint32_t &p : pixels)
		p = (p & 0xff00ff00u) | (p & 0xffu) << 16 | (p >> 16 & 0xffu);
}

bool decodeRaw(const uint8_t *data, int size, Pixels &out, bool swapChannels)
{
	int width = 0;
	int height = 0;
	int channels = 0;
	stbi_uc *rgba = stbi_load_from_memory(data, size, &width, &height, &channels, 4);
	if (!rgba)
		return false;
	out.width = width;
	out.height = height;
	out.bgra.resize((size_t)width * height);
	memcpy(out.bgra.data(), rgba, out.bgra.size() * 4);
	stbi_image_free(rgba);
	if (swapChannels)
		swapRedBlue(out.bgra);
	return true;
}

void appendBytes(void *context, void *data, int size)
{
	std::vector<uint8_t> *out = static_cast<std::vector<uint8_t> *>(context);
	const uint8_t *bytes = static_cast<const uint8_t *>(data);
	out->insert(out->end(), bytes, bytes + size);
}

std::vector<uint8_t> writePng(const std::vector<uint32_t> &pixels, int width, int height)
{
	std::vector<uint8_t> out;
	stbi_write_png_to_func(appendBytes, &out, width, height, 4, pixels.data(), width * 4);
	return out;
}

bool isJpegData(const std::vector<uint8_t> &data)
{
	return data.size() > 3 && data[0] == 0xff && data[1] == 0xd8 && data[2] == 0xff;
}

}

bool decodeBitmap(const File &file, int index, Pixels &out)
{
	const uint8_t *data = file.bitmapData(index);
	if (!data)
		return false;
	const Bitmap &bitmap = file.bitmaps[index];
	bool jpeg = isJpegFormat(bitmap.format);
	int size = bitmap.size;
	if (jpeg && bitmap.zlibDataOffset > 0 && bitmap.zlibDataOffset < size)
		size = bitmap.zlibDataOffset;

	if (!decodeRaw(data, size, out, jpeg))
		return false;

	if (bitmap.format == 8 && bitmap.zlibDataOffset > 0 && bitmap.zlibDataOffset < bitmap.size)
	{
		std::vector<uint8_t> alpha((size_t)out.width * out.height);
		int length = stbi_zlib_decode_buffer(reinterpret_cast<char *>(alpha.data()), (int)alpha.size(),
			reinterpret_cast<const char *>(data + bitmap.zlibDataOffset), bitmap.size - bitmap.zlibDataOffset);
		for (int i = 0; i < length && i < (int)out.bgra.size(); ++i)
			out.bgra[i] = (out.bgra[i] & 0x00ffffffu) | (uint32_t)alpha[i] << 24;
	}
	return true;
}

bool decodeImageFile(const std::vector<uint8_t> &data, Pixels &out)
{
	return !data.empty() && decodeRaw(data.data(), (int)data.size(), out, true);
}

std::vector<uint8_t> encodePng(const Pixels &pixels)
{
	std::vector<uint32_t> rgba = pixels.bgra;
	swapRedBlue(rgba);
	return writePng(rgba, pixels.width, pixels.height);
}

std::string exportExtension(const File &file, int index)
{
	if (index < 0 || index >= (int)file.bitmaps.size())
		return ".png";
	int32_t format = file.bitmaps[index].format;
	return format == 6 || format == 7 ? ".jpg" : ".png";
}

bool exportBitmap(const File &file, int index, std::vector<uint8_t> &out)
{
	const uint8_t *data = file.bitmapData(index);
	if (!data)
		return false;
	if (exportExtension(file, index) == ".jpg")
	{
		const Bitmap &bitmap = file.bitmaps[index];
		int size = bitmap.zlibDataOffset > 0 && bitmap.zlibDataOffset < bitmap.size ? bitmap.zlibDataOffset : bitmap.size;
		out.assign(data, data + size);
		return true;
	}
	Pixels pixels;
	if (!decodeBitmap(file, index, pixels))
		return false;
	out = encodePng(pixels);
	return !out.empty();
}

bool importBitmap(File &file, int index, const std::vector<uint8_t> &data, std::string *error)
{
	if (index < 0 || index >= (int)file.bitmaps.size())
		return false;

	Pixels pixels;
	if (!decodeImageFile(data, pixels))
	{
		if (error)
			*error = "The image could not be decoded. Use a PNG or JPEG file.";
		return false;
	}

	int32_t format = file.bitmaps[index].format;
	if ((format == 6 || format == 7) && isJpegData(data))
	{
		file.replaceBitmapData(index, data, format, pixels.width, pixels.height, 0);
		return true;
	}

	int32_t pngFormat = isJpegFormat(format) ? 1 : format;
	std::vector<uint8_t> encoded = writePng(pixels.bgra, pixels.width, pixels.height);
	if (encoded.empty())
	{
		if (error)
			*error = "The image could not be encoded as PNG.";
		return false;
	}
	file.replaceBitmapData(index, encoded, pngFormat, pixels.width, pixels.height, 0);
	return true;
}

}
