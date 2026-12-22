#pragma once
#include <cstdint>
#include <glm/glm.hpp>
#include "Property.h"
#include "Slot.h"

// Colors that mean something in the game, shared by the board and the player panel.

// The color strip on a street. Railroads and utilities have none.
inline bool PropertyBandColor(Color c, glm::vec4& out)
{
	switch (c)
	{
	case cPURPLE:		out = glm::vec4(0.47f, 0.25f, 0.55f, 1.0f); return true;
	case cLIGHT_BLUE:	out = glm::vec4(0.67f, 0.85f, 0.95f, 1.0f); return true;
	case cFUSCIA:		out = glm::vec4(0.85f, 0.22f, 0.59f, 1.0f); return true;
	case cORANGE:		out = glm::vec4(0.97f, 0.58f, 0.12f, 1.0f); return true;
	case cRED:			out = glm::vec4(0.93f, 0.11f, 0.14f, 1.0f); return true;
	case cYELLOW:		out = glm::vec4(1.00f, 0.95f, 0.00f, 1.0f); return true;
	case cGREEN:		out = glm::vec4(0.12f, 0.70f, 0.35f, 1.0f); return true;
	case cBLUE:			out = glm::vec4(0.00f, 0.45f, 0.73f, 1.0f); return true;
	default:			return false;
	}
}

// A property's color wherever it stands for the whole property (such as the panel's ownership strip).
inline glm::vec4 PropertyColor(Color c)
{
	glm::vec4 out;
	if (PropertyBandColor(c, out))
		return out;
	if (cUTILITY == c)
		return glm::vec4(0.78f, 0.78f, 0.70f, 1.0f);
	if (cJAIL == c)
		return glm::vec4(0.25f, 0.26f, 0.28f, 1.0f);	// Warden's Jail: iron
	return glm::vec4(0.45f, 0.47f, 0.50f, 1.0f);	// railroads, and anything new
}

// The same color, faded toward gray: a mortgaged property.
inline glm::vec4 Muted(const glm::vec4& c)
{
	return glm::vec4(glm::mix(glm::vec3(c), glm::vec3(0.35f, 0.37f, 0.40f), 0.65f), c.a);
}

// Player colors, by Player::color: the bright set people choose from (HUMAN_COLOR_FIRST), then the
// muted set AI players draw from (AI_COLOR_FIRST). NO_PLAYER_COLOR, or anything unknown, is a neutral gray.
inline glm::vec4 PlayerColor(uint8_t index)
{
	static const glm::vec4 colors[] = {
		// people
		{ 0.96f, 0.55f, 0.20f, 1.0f },	// orange
		{ 0.20f, 0.78f, 0.70f, 1.0f },	// teal
		{ 0.62f, 0.50f, 0.96f, 1.0f },	// violet
		{ 0.95f, 0.42f, 0.62f, 1.0f },	// pink
		{ 0.95f, 0.85f, 0.25f, 1.0f },	// yellow
		{ 0.38f, 0.66f, 0.96f, 1.0f },	// blue
		{ 0.56f, 0.85f, 0.36f, 1.0f },	// green
		{ 0.90f, 0.32f, 0.32f, 1.0f },	// red
		// AI players
		{ 0.45f, 0.52f, 0.68f, 1.0f },	// slate blue
		{ 0.58f, 0.68f, 0.55f, 1.0f },	// sage
		{ 0.76f, 0.56f, 0.58f, 1.0f },	// dusty rose
		{ 0.78f, 0.68f, 0.40f, 1.0f },	// mustard
		{ 0.72f, 0.48f, 0.38f, 1.0f },	// terracotta
		{ 0.58f, 0.45f, 0.60f, 1.0f },	// plum
		{ 0.42f, 0.62f, 0.62f, 1.0f },	// gray teal
		{ 0.55f, 0.56f, 0.36f, 1.0f },	// olive
	};
	if (index >= sizeof(colors) / sizeof(colors[0]))
		return glm::vec4(0.60f, 0.62f, 0.66f, 1.0f);
	return colors[index];
}

// A held card's tile, by the pile it came from.
inline glm::vec4 CardColor(SlotType deck)
{
	if (sCHANCE == deck)
		return glm::vec4(0.93f, 0.55f, 0.18f, 1.0f);
	if (sCOMMUNITY_CHEST == deck)
		return glm::vec4(0.25f, 0.55f, 0.85f, 1.0f);
	return glm::vec4(0.55f, 0.58f, 0.62f, 1.0f);
}
