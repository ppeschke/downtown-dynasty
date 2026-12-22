#pragma once
#include <string>
#include <vector>

// One glyph's place in the atlas and how to position it, in whole pixels.
struct Glyph
{
	float u0, v0, u1, v1;	// atlas coordinates; v0 is the top row of the bitmap
	int width, height;		// bitmap size
	int bearingX;			// from the pen position to the bitmap's left edge
	int bearingY;			// from the baseline up to the bitmap's top edge
	int advance;			// how far to move the pen afterwards
};

// A font rasterised at one pixel size into a single-channel atlas texture
// (printable ASCII only). Load and Release need the GL context.
class Font
{
public:
	Font();
	~Font();

	// weight picks a point on a variable font's weight axis (400 = Regular, 500 = Medium, 700 = Bold).
	// 0, or a font without a weight axis, uses the font's default.
	bool Load(const char* path, unsigned int pixelSize, unsigned int weight = 0);
	void Release();
	bool IsLoaded() const { return 0 != texture; }

	const Glyph* GetGlyph(char c) const;	// nullptr for characters outside the atlas
	int MeasureText(const std::string& text) const;
	// Breaks text at spaces into lines no wider than maxWidth. A single word
	// that is wider than maxWidth gets a line to itself.
	std::vector<std::string> WrapText(const std::string& text, int maxWidth) const;

	int LineHeight() const { return lineHeight; }
	int Ascender() const { return ascender; }	// baseline to the top of the tallest glyphs
	int Descender() const { return descender; }	// baseline down to the bottom of the lowest glyphs (positive)
	unsigned int Texture() const { return texture; }

private:
	static constexpr char FIRST_CHAR = 32;
	static constexpr char LAST_CHAR = 126;

	Glyph glyphs[LAST_CHAR - FIRST_CHAR + 1];
	unsigned int texture;
	int lineHeight;
	int ascender;
	int descender;
};
