#pragma once
#include <string>
#include <vector>
#include <glm/glm.hpp>

class Font;
class Shader;

// Draws strings with a Font's atlas, one draw call per string. Positions are in the
// coordinate space given by `canvas` (the same canvases BoardRenderer::DrawRect uses),
// so text comes out facing whichever way that space is turned.
// Every method must be called on the thread that owns the GL context.
class TextRenderer
{
public:
	enum Align { LEFT, CENTER, RIGHT };

	TextRenderer();
	~TextRenderer();

	// False if the text shader didn't load; problem says why.
	bool Init();
	std::string problem;
	void Shutdown();
	void SetProjection(const glm::mat4& ortho);

	// x is the left edge, center or right edge depending on align. baselineY is the baseline.
	void DrawString(const glm::mat4& canvas, const Font& font, const std::string& text,
		float x, float baselineY, const glm::vec4& color, Align align = LEFT);

	// Wraps text to maxWidth and draws the lines centered on centerX, working down from topY
	// (the top of the first line). Returns the height of the block.
	float DrawStringBlock(const glm::mat4& canvas, const Font& font, const std::string& text,
		float centerX, float topY, float maxWidth, const glm::vec4& color);

private:
	Shader* shader;
	unsigned int vao;
	unsigned int vbo;
	std::vector<float> vertices;	// reused between calls to avoid reallocating
};
