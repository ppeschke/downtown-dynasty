#include "glad/glad.h"
#include "TextRenderer.h"
#include "Font.h"
#include "Shader.h"
#include <cmath>
#include <glm/gtc/type_ptr.hpp>

TextRenderer::TextRenderer()
	: shader(nullptr), vao(0), vbo(0)
{
}

TextRenderer::~TextRenderer()
{
	// GL objects can only be freed with the context current, so the owner must call Shutdown().
}

bool TextRenderer::Init()
{
	shader = new Shader("text.vs", "text.fs");
	if (!shader->ok)
	{
		problem = shader->problem;
		return false;
	}
	shader->use();
	shader->setInt("atlas", 0);	// the atlas is always bound to texture unit 0

	glGenVertexArrays(1, &vao);
	glGenBuffers(1, &vbo);
	glBindVertexArray(vao);
	glBindBuffer(GL_ARRAY_BUFFER, vbo);
	// position (x, y), then atlas coordinates (u, v)
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)(2 * sizeof(float)));
	glEnableVertexAttribArray(1);
	glBindVertexArray(0);
	return true;
}

void TextRenderer::Shutdown()
{
	if (vbo)
		glDeleteBuffers(1, &vbo);
	if (vao)
		glDeleteVertexArrays(1, &vao);
	vbo = vao = 0;
	delete shader;
	shader = nullptr;
}

void TextRenderer::SetProjection(const glm::mat4& ortho)
{
	shader->use();
	shader->setPointer("ortho", glm::value_ptr(ortho));
}

void TextRenderer::DrawString(const glm::mat4& canvas, const Font& font, const std::string& text,
	float x, float baselineY, const glm::vec4& color, Align align)
{
	if (!font.IsLoaded() || text.empty())
		return;

	float width = static_cast<float>(font.MeasureText(text));
	float penX = x;
	if (CENTER == align)
		penX -= width / 2;
	else if (RIGHT == align)
		penX -= width;
	// Whole pixels, so glyphs land exactly on the framebuffer's pixel grid and stay sharp.
	penX = std::round(penX);
	float baseline = std::round(baselineY);

	// Two triangles per glyph. y is up, so a glyph's top edge is at baseline + bearingY
	// and samples the top row of its bitmap (v0).
	vertices.clear();
	for (char c : text)
	{
		const Glyph* g = font.GetGlyph(c);
		if (nullptr == g)
			continue;
		if (g->width > 0 && g->height > 0)
		{
			float x0 = penX + g->bearingX;
			float x1 = x0 + g->width;
			float y1 = baseline + g->bearingY;
			float y0 = y1 - g->height;
			float quad[] = {
				x0, y1, g->u0, g->v0,
				x0, y0, g->u0, g->v1,
				x1, y1, g->u1, g->v0,
				x1, y1, g->u1, g->v0,
				x0, y0, g->u0, g->v1,
				x1, y0, g->u1, g->v1,
			};
			vertices.insert(vertices.end(), std::begin(quad), std::end(quad));
		}
		penX += g->advance;
	}
	if (vertices.empty())
		return;

	shader->use();
	shader->setPointer("movement", glm::value_ptr(canvas));
	shader->setVec4("textColor", color);

	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, font.Texture());
	glBindVertexArray(vao);
	glBindBuffer(GL_ARRAY_BUFFER, vbo);
	glBufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(float), vertices.data(), GL_DYNAMIC_DRAW);

	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(vertices.size() / 4));
	glDisable(GL_BLEND);

	glBindVertexArray(0);
}

float TextRenderer::DrawStringBlock(const glm::mat4& canvas, const Font& font, const std::string& text,
	float centerX, float topY, float maxWidth, const glm::vec4& color)
{
	if (!font.IsLoaded())
		return 0.0f;

	std::vector<std::string> lines = font.WrapText(text, static_cast<int>(maxWidth));
	float baseline = topY - font.Ascender();
	for (const std::string& line : lines)
	{
		DrawString(canvas, font, line, centerX, baseline, color, CENTER);
		baseline -= font.LineHeight();
	}
	return static_cast<float>(lines.size() * font.LineHeight());
}
