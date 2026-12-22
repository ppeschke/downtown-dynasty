#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec2 aTexCoords;

out vec2 TexCoords;

uniform mat4 ortho;
uniform mat4 movement;

void main()
{
    TexCoords = aTexCoords;
    gl_Position = ortho * movement * vec4(aPos, 1.0);
}