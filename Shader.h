#pragma once

#include <glad/glad.h>

#include <string>
#include <glm/fwd.hpp>

class Shader
{
public:
	unsigned int ID;
	// False if a source file couldn't be read, or the program didn't compile or link; problem says why
	// (and the log has it too). A shader that failed has no program (ID 0) and draws nothing.
	bool ok;
	std::string problem;
	Shader(const char* vertexShaderPath, const char* fragmentShaderPath);
	~Shader();
	void use();
	GLint GetLocation(const std::string& name);
	void setBool(const std::string& name, bool value);
	void setInt(const std::string& name, int value);
	void setFloat(const std::string& name, float value);
	void setVec2(const std::string& name, const glm::vec2& value);
	void setVec4(const std::string& name, const glm::vec4& value);
	void setPointer(const std::string& name, const glm::f32* value);
};
