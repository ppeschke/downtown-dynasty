#include "glad/glad.h"
#include "Font.h"
#include "common.h"
#include <cstring>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H
// freetype.lib is linked by vcpkg (see vcpkg.json)

namespace
{
	constexpr int ATLAS_SIZE = 512;
	constexpr int PADDING = 1;	// empty pixels between glyphs, so sampling never picks up a neighbor

	// Sets the 'wght' axis of a variable font. Other axes stay at their defaults.
	void SetWeight(FT_Library ft, FT_Face face, const char* path, unsigned int weight)
	{
		if (0 == weight || !FT_HAS_MULTIPLE_MASTERS(face))
			return;

		FT_MM_Var* mm = nullptr;
		if (FT_Get_MM_Var(face, &mm))
			return;

		std::vector<FT_Fixed> coords(mm->num_axis);
		bool found = false;
		for (FT_UInt i = 0; i < mm->num_axis; ++i)
		{
			const FT_Var_Axis& axis = mm->axis[i];
			coords[i] = axis.def;
			if (FT_MAKE_TAG('w', 'g', 'h', 't') == axis.tag)
			{
				// design coordinates are 16.16 fixed point
				FT_Fixed w = static_cast<FT_Fixed>(weight) << 16;
				coords[i] = (w < axis.minimum) ? axis.minimum : (w > axis.maximum ? axis.maximum : w);
				found = true;
			}
		}
		if (found)
			FT_Set_Var_Design_Coordinates(face, mm->num_axis, coords.data());
		else
			FileLog(lWARN, "%s has no weight axis; using its default weight.", path);

		FT_Done_MM_Var(ft, mm);
	}
}

Font::Font()
	: glyphs{}, texture(0), lineHeight(0), ascender(0), descender(0)
{
}

Font::~Font()
{
	// The texture can only be freed with the GL context current, so the owner must call Release().
}

bool Font::Load(const char* path, unsigned int pixelSize, unsigned int weight)
{
	Release();

	FT_Library ft;
	if (FT_Init_FreeType(&ft))
	{
		FileLog(lERROR, "FreeType failed to initialize.");
		return false;
	}

	FT_Face face;
	FT_Error err = FT_New_Face(ft, path, 0, &face);
	if (err)
	{
		FileLog(lERROR, "FreeType could not load %s (error %d).", path, err);
		FT_Done_FreeType(ft);
		return false;
	}
	SetWeight(ft, face, path, weight);
	FT_Set_Pixel_Sizes(face, 0, pixelSize);

	// FreeType metrics are in 1/64ths of a pixel
	lineHeight = static_cast<int>(face->size->metrics.height >> 6);
	ascender = static_cast<int>(face->size->metrics.ascender >> 6);
	descender = static_cast<int>(-(face->size->metrics.descender >> 6));

	// Pack the glyphs into rows ("shelves"), top to bottom, in a CPU-side buffer.
	std::vector<unsigned char> pixels(ATLAS_SIZE * ATLAS_SIZE, 0);
	int penX = PADDING, penY = PADDING, rowHeight = 0;
	bool ok = true;

	for (int c = FIRST_CHAR; c <= LAST_CHAR; ++c)
	{
		Glyph& g = glyphs[c - FIRST_CHAR];
		g = {};
		if (FT_Load_Char(face, c, FT_LOAD_RENDER))
		{
			FileLog(lWARN, "%s has no glyph for '%c'.", path, c);
			continue;
		}

		FT_GlyphSlot slot = face->glyph;
		int w = static_cast<int>(slot->bitmap.width);
		int h = static_cast<int>(slot->bitmap.rows);
		g.width = w;
		g.height = h;
		g.bearingX = slot->bitmap_left;
		g.bearingY = slot->bitmap_top;
		g.advance = static_cast<int>(slot->advance.x >> 6);

		if (w == 0 || h == 0)
			continue;	// e.g. space: nothing to draw, only an advance

		if (penX + w + PADDING > ATLAS_SIZE)
		{
			penX = PADDING;
			penY += rowHeight + PADDING;
			rowHeight = 0;
		}
		if (penY + h + PADDING > ATLAS_SIZE)
		{
			FileLog(lERROR, "Glyph atlas for %s at %upx is full.", path, pixelSize);
			ok = false;
			break;
		}

		// FT_LOAD_RENDER gives 8-bit grayscale. pitch is the stride of a bitmap row.
		for (int row = 0; row < h; ++row)
			memcpy(&pixels[(penY + row) * ATLAS_SIZE + penX], slot->bitmap.buffer + row * slot->bitmap.pitch, w);

		g.u0 = static_cast<float>(penX) / ATLAS_SIZE;
		g.v0 = static_cast<float>(penY) / ATLAS_SIZE;
		g.u1 = static_cast<float>(penX + w) / ATLAS_SIZE;
		g.v1 = static_cast<float>(penY + h) / ATLAS_SIZE;

		penX += w + PADDING;
		if (h > rowHeight)
			rowHeight = h;
	}

	FT_Done_Face(face);
	FT_Done_FreeType(ft);
	if (!ok)
		return false;

	glGenTextures(1, &texture);
	glBindTexture(GL_TEXTURE_2D, texture);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);	// rows are 1-byte aligned, not 4
	glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, ATLAS_SIZE, ATLAS_SIZE, 0, GL_RED, GL_UNSIGNED_BYTE, pixels.data());
	glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
	// Glyphs are drawn at exactly their rasterised size on whole pixels, so there's nothing to filter.
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glBindTexture(GL_TEXTURE_2D, 0);

	return true;
}

void Font::Release()
{
	if (texture)
		glDeleteTextures(1, &texture);
	texture = 0;
}

const Glyph* Font::GetGlyph(char c) const
{
	if (c < FIRST_CHAR || c > LAST_CHAR)
		return nullptr;
	return &glyphs[c - FIRST_CHAR];
}

int Font::MeasureText(const std::string& text) const
{
	int width = 0;
	for (char c : text)
	{
		if (const Glyph* g = GetGlyph(c))
			width += g->advance;
	}
	return width;
}

std::vector<std::string> Font::WrapText(const std::string& text, int maxWidth) const
{
	std::vector<std::string> lines;
	std::string line;
	size_t start = 0;
	while (start <= text.size())
	{
		size_t end = text.find(' ', start);
		if (std::string::npos == end)
			end = text.size();
		std::string word = text.substr(start, end - start);
		start = end + 1;
		if (word.empty())
			continue;

		std::string candidate = line.empty() ? word : line + " " + word;
		if (!line.empty() && MeasureText(candidate) > maxWidth)
		{
			lines.push_back(line);
			line = word;
		}
		else
		{
			line = candidate;
		}
	}
	if (!line.empty())
		lines.push_back(line);
	return lines;
}
