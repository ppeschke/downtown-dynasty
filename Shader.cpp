#define _CRT_SECURE_NO_WARNINGS	//strerror
#include "Shader.h"
#include "common.h"	//ReadTextFile
#include <cerrno>
#include <cstdlib>	//_doserrno
#include <cstring>
#include <chrono>
#include <thread>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

// Reads a shader's source. Something else can hold the file for a moment (a virus scanner, an
// editor saving it), so a failure is retried a few times before it's given up on.
static char* ReadShaderSource(const char* path, const char* kind, std::string& problem)
{
	const int tries = 5;
	for (int i = 1; ; ++i)
	{
		_doserrno = 0;
		char* code = ReadTextFile(path);
		if (code)
			return code;
		int err = errno;
		unsigned long osErr = _doserrno;
		char reason[256];
		snprintf(reason, sizeof(reason), "Could not read %s shader %s: %s (Windows error %lu)", kind, path, strerror(err), osErr);
		if (i == tries)
		{
			FileLog(lERROR, "%s", reason);
			problem = reason;
			return nullptr;
		}
		FileLog(lWARN, "%s; trying again.", reason);
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
	}
}

Shader::Shader(const char* vertexShaderPath, const char* fragmentShaderPath)
	: ID(0), ok(false)
{
	unsigned int vertex, fragment;
	int success;
	char infoLog[512];

	char* vertexCode = ReadShaderSource(vertexShaderPath, "vertex", problem);
	if (nullptr == vertexCode)
		return;
	char* fragmentCode = ReadShaderSource(fragmentShaderPath, "fragment", problem);
	if (nullptr == fragmentCode)
	{
		delete[] vertexCode;
		return;
	}
	ok = true;

	vertex = glCreateShader(GL_VERTEX_SHADER);
	glShaderSource(vertex, 1, &vertexCode, nullptr);
	glCompileShader(vertex);
	glGetShaderiv(vertex, GL_COMPILE_STATUS, &success);
	if (!success)
	{
		glGetShaderInfoLog(vertex, 512, nullptr, infoLog);
		FileLog(lERROR, "Error compiling vertex shader %s: %s", vertexShaderPath, infoLog);
		ok = false;
		problem = std::string("Error compiling vertex shader ") + vertexShaderPath + ": " + infoLog;
	}
	delete[] vertexCode;

	fragment = glCreateShader(GL_FRAGMENT_SHADER);
	glShaderSource(fragment, 1, &fragmentCode, nullptr);
	glCompileShader(fragment);
	glGetShaderiv(fragment, GL_COMPILE_STATUS, &success);
	if (!success)
	{
		glGetShaderInfoLog(fragment, 512, nullptr, infoLog);
		FileLog(lERROR, "Error compiling fragment shader %s: %s", fragmentShaderPath, infoLog);
		if (ok)
			problem = std::string("Error compiling fragment shader ") + fragmentShaderPath + ": " + infoLog;
		ok = false;
	}
	delete[] fragmentCode;

	ID = glCreateProgram();
	glAttachShader(ID, vertex);
	glAttachShader(ID, fragment);
	glLinkProgram(ID);
	glGetProgramiv(ID, GL_LINK_STATUS, &success);
	if (!success)
	{
		glGetProgramInfoLog(ID, 512, nullptr, infoLog);
		FileLog(lERROR, "Error linking shader: %s", infoLog);
		if (ok)
			problem = std::string("Error linking ") + vertexShaderPath + " with " + fragmentShaderPath + ": " + infoLog;
		ok = false;
	}

	glDeleteShader(vertex);
	glDeleteShader(fragment);
	if (!ok)
	{
		glDeleteProgram(ID);
		ID = 0;
	}
}

Shader::~Shader()
{
	glDeleteProgram(ID);
}

void Shader::use()
{
	glUseProgram(ID);
}

GLint Shader::GetLocation(const std::string& name)
{
	GLint location = glGetUniformLocation(ID, name.c_str());
	if (-1 == location)
	{
		FileLog(lERROR, "Error getting location for %s", name.c_str());
	}
	return location;
}

void Shader::setBool(const std::string& name, bool value)
{
	glUniform1i(GetLocation(name), (int)value);
}

void Shader::setInt(const std::string& name, int value)
{
	glUniform1i(GetLocation(name), value);
}

void Shader::setFloat(const std::string& name, float value)
{
	glUniform1f(GetLocation(name), value);
}

void Shader::setVec2(const std::string& name, const glm::vec2& value)
{
	glUniform2fv(GetLocation(name), 1, glm::value_ptr(value));
}

void Shader::setVec4(const std::string& name, const glm::vec4& value)
{
	glUniform4fv(GetLocation(name), 1, glm::value_ptr(value));
}

void Shader::setPointer(const std::string& name, const glm::f32* value)
{
	glUniformMatrix4fv(GetLocation(name), 1, GL_FALSE, value);
}
