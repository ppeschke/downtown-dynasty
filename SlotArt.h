#pragma once
#include <glm/glm.hpp>
#include "Slot.h"
#include "Property.h"

class Canvas2D;

// Line drawings for the squares that aren't properties: Go, Jail, Free Parking, Go To Jail,
// Chance and Community Chest. A picture is chosen by the square's type, never its position,
// and fitted to whatever box it's given (a 138x138 corner or a 69-wide square alike),
// keeping its proportions, so a shuffled board still gets the right pictures at a sensible size.
//
// Drawings are in the square's local space (see BoardRenderer): y up, the inner edge at the top,
// and the direction the tokens travel is -x on every square.

// Whether a square of this type has a picture.
bool HasSlotArt(SlotType type);

// Draws the picture for `type` fitted inside the box (x, y, w, h), centered. Does nothing if it has none.
void DrawSlotArt(Canvas2D& draw, const glm::mat4& canvas, SlotType type, float x, float y, float w, float h);

// The same for a property's own picture (a train on a railroad, say), which the server chooses.
void DrawPropertyIcon(Canvas2D& draw, const glm::mat4& canvas, PropertyIcon icon, float x, float y, float w, float h);
