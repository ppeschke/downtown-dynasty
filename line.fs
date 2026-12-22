#version 330 core
// One straight line with round ends, antialiased. Drawn over a box (from vertex.vs) that
// covers the line plus its half-width; pointA, pointB are in that box's pixels.
// Round ends mean lines that share an end point join cleanly at any angle.
in vec2 TexCoords;
out vec4 FragColor;

uniform vec2 boxSizePx;
uniform vec2 pointA;
uniform vec2 pointB;
uniform float halfWidthPx;
uniform vec4 lineColor;

void main()
{
    vec2 p = TexCoords * boxSizePx;
    vec2 pa = p - pointA;
    vec2 ba = pointB - pointA;
    float h = clamp(dot(pa, ba) / max(dot(ba, ba), 1e-6), 0.0, 1.0);
    float dist = length(pa - ba * h) - halfWidthPx;
    float coverage = 1.0 - smoothstep(-0.5, 0.5, dist);
    if (coverage <= 0.0)
        discard;
    FragColor = vec4(lineColor.rgb, lineColor.a * coverage);
}
