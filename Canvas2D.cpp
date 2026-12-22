#include "glad/glad.h"
#include "Canvas2D.h"
#include "Shader.h"
#include "common.h"
#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#define GAME_FONT "RobotoCondensed-VariableFont_wght.ttf"

namespace
{
	constexpr unsigned int NAME_FONT_PX[] = { 11, 10, 9 };
	constexpr unsigned int LARGE_FONT_PX = 16;
	constexpr unsigned int TITLE_FONT_PX = 64;
	constexpr unsigned int TITLE_FONT_WEIGHT = 700;
	constexpr unsigned int FONT_WEIGHT = 500;	// Medium: a little heavier than Regular, so small text holds up
	static_assert(sizeof(NAME_FONT_PX) / sizeof(NAME_FONT_PX[0]) == Canvas2D::NAME_FONT_COUNT, "one size per name font");
}

bool RenderTarget::Create(int w, int h)
{
	width = w;
	height = h;

	glGenTextures(1, &texture);
	glBindTexture(GL_TEXTURE_2D, texture);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glBindTexture(GL_TEXTURE_2D, 0);

	glGenFramebuffers(1, &fbo);
	glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
	GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	if (GL_FRAMEBUFFER_COMPLETE != status)
	{
		FileLog(lERROR, "A %dx%d framebuffer is incomplete: 0x%x", width, height, status);
		return false;
	}
	return true;
}

void RenderTarget::Destroy()
{
	if (fbo)
		glDeleteFramebuffers(1, &fbo);
	if (texture)
		glDeleteTextures(1, &texture);
	fbo = texture = 0;
}

void RenderTarget::Bind() const
{
	glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	glViewport(0, 0, width, height);
}

void RenderTarget::BlitTo(int x0, int y0, int x1, int y1) const
{
	glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
	glBlitFramebuffer(0, 0, width, height, x0, y0, x1, y1, GL_COLOR_BUFFER_BIT, GL_LINEAR);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

bool Canvas2D::Init()
{
	shader = new Shader("vertex.vs", "fragment.fs");
	if (!shader->ok)
	{
		problem = shader->problem;
		return false;
	}
	lineShader = new Shader("vertex.vs", "line.fs");
	if (!lineShader->ok)
	{
		problem = lineShader->problem;
		return false;
	}

	// unit quad: positions, then texture coords (the shader uses those to find the border)
	float vertices[] = {
		0.0f, 1.0f, 0.0f,  0.0f, 1.0f,	// top-left
		0.0f, 0.0f, 0.0f,  0.0f, 0.0f,	// bottom-left
		1.0f, 1.0f, 0.0f,  1.0f, 1.0f,	// top-right
		1.0f, 0.0f, 0.0f,  1.0f, 0.0f	// bottom-right
	};
	glGenVertexArrays(1, &vao);
	glGenBuffers(1, &vbo);
	glBindVertexArray(vao);
	glBindBuffer(GL_ARRAY_BUFFER, vbo);
	glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)0);
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)(3 * sizeof(float)));
	glEnableVertexAttribArray(1);
	glBindVertexArray(0);

	if (!text.Init())
	{
		problem = text.problem;
		return false;
	}
	// Without the font everything still draws, just without text (Font logs why).
	for (int i = 0; i < NAME_FONT_COUNT; ++i)
		nameFonts[i].Load(GAME_FONT, NAME_FONT_PX[i], FONT_WEIGHT);
	largeFont.Load(GAME_FONT, LARGE_FONT_PX, FONT_WEIGHT);
	titleFont.Load(GAME_FONT, TITLE_FONT_PX, TITLE_FONT_WEIGHT);
	return true;
}

void Canvas2D::Shutdown()
{
	if (vbo)
		glDeleteBuffers(1, &vbo);
	if (vao)
		glDeleteVertexArrays(1, &vao);
	vbo = vao = 0;
	delete shader;
	shader = nullptr;
	delete lineShader;
	lineShader = nullptr;

	for (Font& f : nameFonts)
		f.Release();
	largeFont.Release();
	titleFont.Release();
	text.Shutdown();
}

void Canvas2D::SetArea(float width, float height)
{
	glm::mat4 proj = glm::ortho(0.0f, width, 0.0f, height, -1.0f, 10.0f);
	shader->use();
	shader->setPointer("ortho", glm::value_ptr(proj));
	lineShader->use();
	lineShader->setPointer("ortho", glm::value_ptr(proj));
	text.SetProjection(proj);
}

void Canvas2D::DrawLine(const glm::mat4& canvas, glm::vec2 a, glm::vec2 b, float width, const glm::vec4& color)
{
	// The box the line is drawn over: the line's bounds, grown by half its width plus a pixel for the soft edge.
	float pad = width / 2 + 1.0f;
	glm::vec2 lo = glm::min(a, b) - pad;
	glm::vec2 size = glm::max(a, b) + pad - lo;

	lineShader->use();
	glm::mat4 movement = glm::translate(canvas, glm::vec3(lo, 0.0f));
	movement = glm::scale(movement, glm::vec3(size, 1.0f));
	lineShader->setPointer("movement", glm::value_ptr(movement));
	lineShader->setVec2("boxSizePx", size);
	lineShader->setVec2("pointA", a - lo);
	lineShader->setVec2("pointB", b - lo);
	lineShader->setFloat("halfWidthPx", width / 2);
	lineShader->setVec4("lineColor", color);

	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glBindVertexArray(vao);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	glBindVertexArray(0);
	glDisable(GL_BLEND);
}

void Canvas2D::DrawPolyline(const glm::mat4& canvas, const std::vector<glm::vec2>& points, float width,
	const glm::vec4& color, bool closed)
{
	for (size_t i = 1; i < points.size(); ++i)
		DrawLine(canvas, points[i - 1], points[i], width, color);
	if (closed && points.size() > 2)
		DrawLine(canvas, points.back(), points.front(), width, color);
}

void Canvas2D::DrawArc(const glm::mat4& canvas, glm::vec2 center, glm::vec2 radius, float startDeg, float endDeg,
	float width, const glm::vec4& color)
{
	// Short enough segments that the curve looks smooth at any size we draw.
	float span = endDeg - startDeg;
	int segments = std::max(6, static_cast<int>(std::abs(span) / 8.0f));
	std::vector<glm::vec2> points;
	points.reserve(segments + 1);
	for (int i = 0; i <= segments; ++i)
	{
		float a = glm::radians(startDeg + span * i / segments);
		points.push_back(center + radius * glm::vec2(std::cos(a), std::sin(a)));
	}
	DrawPolyline(canvas, points, width, color);
}

void Canvas2D::DrawCircle(const glm::mat4& canvas, float cx, float cy, float diameter, const glm::vec4& fill,
	float borderWidth, const glm::vec4& borderColor)
{
	DrawRect(canvas, cx - diameter / 2, cy - diameter / 2, diameter, diameter, fill, borderWidth, borderColor, diameter / 2);
}

void Canvas2D::DrawRect(const glm::mat4& canvas, float x, float y, float w, float h, const glm::vec4& fill,
	float borderWidth, const glm::vec4& borderColor, float cornerRadius)
{
	shader->use();	// text drawing switches to its own shader

	glm::mat4 movement = glm::translate(canvas, glm::vec3(x, y, 0.0f));
	movement = glm::scale(movement, glm::vec3(w, h, 1.0f));

	shader->setPointer("movement", glm::value_ptr(movement));
	shader->setVec4("fillColor", fill);
	shader->setVec4("borderColor", borderColor);
	shader->setFloat("borderWidthPx", borderWidth);
	shader->setVec2("boxSizePx", glm::vec2(w, h));
	shader->setFloat("cornerRadiusPx", cornerRadius);

	// Rounded corners fade out at the edge, so they need blending too.
	bool blend = (cornerRadius > 0.0f) || (fill.a < 1.0f) || (borderWidth > 0.0f && borderColor.a < 1.0f);
	if (blend)
	{
		glEnable(GL_BLEND);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	}
	glBindVertexArray(vao);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	glBindVertexArray(0);
	if (blend)
		glDisable(GL_BLEND);
}

const Font& Canvas2D::FitNameFont(const std::string& label, float maxWidth) const
{
	const Font* smallest = &nameFonts[0];
	for (const Font& font : nameFonts)
	{
		if (!font.IsLoaded())
			continue;
		smallest = &font;

		bool fits = true;
		size_t start = 0;
		while (fits && start < label.size())
		{
			size_t end = label.find(' ', start);
			if (std::string::npos == end)
				end = label.size();
			fits = font.MeasureText(label.substr(start, end - start)) <= maxWidth;
			start = end + 1;
		}
		if (fits)
			return font;
	}
	return *smallest;
}
