#version 330 core

out vec4 FragColor;
in vec2 TexCoords;

uniform vec4 fillColor;
uniform vec4 borderColor;
uniform vec2 boxSizePx;
uniform float borderWidthPx;
uniform float cornerRadiusPx;	// 0 for a square box; half the box's size for a circle

void main()
{
	vec2 pixelCoords = TexCoords * boxSizePx;

	if (cornerRadiusPx <= 0.0)
	{
		bool isBorder =
			(pixelCoords.x < borderWidthPx) ||
			(pixelCoords.x > (boxSizePx.x - borderWidthPx)) ||
			(pixelCoords.y < borderWidthPx) ||
			(pixelCoords.y > (boxSizePx.y - borderWidthPx));
		FragColor = isBorder ? borderColor : fillColor;
		return;
	}

	// Rounded box: signed distance to its edge (negative inside), smoothed over a pixel so the edge is antialiased.
	vec2 halfSize = boxSizePx * 0.5;
	vec2 q = abs(pixelCoords - halfSize) - (halfSize - vec2(cornerRadiusPx));
	float dist = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - cornerRadiusPx;

	float shape = 1.0 - smoothstep(-0.5, 0.5, dist);
	float inside = 1.0 - smoothstep(-0.5, 0.5, dist + borderWidthPx);
	vec4 color = mix(borderColor, fillColor, inside);
	FragColor = vec4(color.rgb, color.a * shape);
}
