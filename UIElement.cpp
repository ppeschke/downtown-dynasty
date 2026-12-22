#include "UIElement.h"

Tween::Tween(UIElementComponent uiec, uint32_t startTime, uint32_t endTime, float startValue, float endValue)
{
	element = uiec;
	begin = startTime;
	end = endTime;
	bValue = startValue;
	evalue = endValue;
}

void Tween::Apply(uint32_t t, UIElement* uie)
{
	float tPercent;
	float value;

	if (t > end)
		t = end;

	tPercent = (t - begin) / static_cast<float>(end - begin);
	tPercent = Ease(tPercent);
	value = (evalue - bValue) * tPercent + bValue;
	uie->elements[element] = value;
}

float Tween::Ease(float t)
{
	return 3 * t * t - 2 * t * t * t;
}

UIElement::UIElement()
{
}

void UIElement::RunAnimations(uint32_t t)
{
	for (list<Tween*>::iterator i = tweens.begin(); i != tweens.end(); )
	{
		if (t >= (*i)->begin)
		{
			(*i)->Apply(t, this);
			if (t >= (*i)->end)
			{
				i = tweens.erase(i);
				continue;
			}
		}
		++i;
	}
}