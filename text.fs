#version 330 core

out vec4 FragColor;
in vec2 UV;

uniform sampler2D atlas;
uniform vec4 textColor;

void main()
{
	// the atlas holds coverage in its red channel
	FragColor = vec4(textColor.rgb, textColor.a * texture(atlas, UV).r);
}
