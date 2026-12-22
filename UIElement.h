#pragma once

#include <list>
using namespace std;

enum UIElementComponent
{
	eX,
	eY,
	eWidth,
	eHeight,
	eRed,
	eGreen,
	eBlue,
	eAlpha,
	eRotation,
	eLASTVALUE
};

class UIElement;

class Tween
{
public:
	uint32_t begin, end;
	float bValue, evalue;
	UIElementComponent element;

	Tween(UIElementComponent uiec, uint32_t startTime, uint32_t endTime, float startValue, float endValue);
	void Apply(uint32_t t, UIElement* u);
	float Ease(float t);
};

class UIElement
{
public:
	float elements[eLASTVALUE];
	list<Tween*> tweens;
	bool active;
	list <UIElement*> children;

	UIElement();
	void RunAnimations(uint32_t t);
};

