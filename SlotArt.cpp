#include "SlotArt.h"
#include "Canvas2D.h"
#include "LineArt.h"
#include "Palette.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace
{
	const glm::vec4 INK(0.10f, 0.11f, 0.12f, 1.0f);

	// Go: a hollow arrow pointing the way the tokens travel (-x).
	void DrawGo(Canvas2D& d, const glm::mat4& c, float x, float y, float w, float h)
	{
		Pen pen(d, c, x, y, w, h, { 100, 52 }, INK);
		pen.Poly({ {2, 26}, {38, 50}, {38, 37}, {98, 37}, {98, 15}, {38, 15}, {38, 2} }, true);
	}

	// Jail: a barred window with an arched top (the arch keeps it reading as a window even when the square is turned).
	void DrawJail(Canvas2D& d, const glm::mat4& c, float x, float y, float w, float h)
	{
		constexpr float LEFT = 2, RIGHT = 68, BOTTOM = 2, SPRING = 50;	// SPRING: where the arch starts
		constexpr float CX = (LEFT + RIGHT) / 2, R = (RIGHT - LEFT) / 2;
		Pen pen(d, c, x, y, w, h, { 70, SPRING + R + 2 }, INK);

		// Frame: sides, sill, and the arch.
		pen.Poly({ {LEFT, SPRING}, {LEFT, BOTTOM}, {RIGHT, BOTTOM}, {RIGHT, SPRING} });
		pen.Arc(CX, SPRING, R, R, 180, 0);
		// Bars, each running up to meet the arch.
		for (float bx : { 15.0f, 28.0f, 42.0f, 55.0f })
		{
			float dx = bx - CX;
			pen.Line(bx, BOTTOM, bx, SPRING + std::sqrt(R * R - dx * dx));
		}
		// Crossbar.
		pen.Line(LEFT, 30, RIGHT, 30);
	}

	// Free Parking: a car from the side.
	void DrawFreeParking(Canvas2D& d, const glm::mat4& c, float x, float y, float w, float h)
	{
		Pen pen(d, c, x, y, w, h, { 100, 50 }, INK);
		// Body, front to back, with arches over the wheels.
		pen.Poly({ {14, 12}, {3, 12}, {3, 24}, {24, 28}, {35, 45}, {67, 45}, {80, 28}, {97, 25}, {97, 12}, {86, 12} });
		pen.Arc(74, 12, 12, 12, 0, 180);
		pen.Line(62, 12, 38, 12);
		pen.Arc(26, 12, 12, 12, 0, 180);
		// Windows.
		pen.Line(24, 28, 80, 28);
		pen.Line(51, 45, 51, 28);
		// Wheels.
		pen.Ring(26, 12, 6.0f);
		pen.Ring(74, 12, 6.0f);
	}

	// Go To Jail: a pair of handcuffs.
	void DrawGoToJail(Canvas2D& d, const glm::mat4& c, float x, float y, float w, float h)
	{
		Pen pen(d, c, x, y, w, h, { 100, 48 }, INK);
		pen.Ring(21, 22, 17);
		pen.Ring(79, 22, 17);
		// The lock block on each cuff, toward the chain.
		pen.Poly({ {32, 36}, {40, 44}, {46, 38}, {38, 30} }, true);
		pen.Poly({ {68, 36}, {60, 44}, {54, 38}, {62, 30} }, true);
		// The chain.
		pen.Ring(47, 40, 3.5f);
		pen.Ring(53, 40, 3.5f);
	}

	// Chance: a question mark.
	void DrawChance(Canvas2D& d, const glm::mat4& c, float x, float y, float w, float h)
	{
		Pen pen(d, c, x, y, w, h, { 48, 88 }, CardColor(sCHANCE));
		pen.width = std::max(3.0f, 6.0f * pen.scale);	// a bolder stroke than the other pictures
		pen.Arc(24, 64, 17, 17, 165, -50);
		pen.Poly({ {24 + 17 * 0.643f, 64 - 17 * 0.766f}, {24, 40}, {24, 28} });
		pen.Dot(24, 10, 5.5f);
	}

	// Community Chest: a chest with a rounded lid, straps and a latch.
	void DrawCommunityChest(Canvas2D& d, const glm::mat4& c, float x, float y, float w, float h)
	{
		Pen pen(d, c, x, y, w, h, { 100, 74 }, CardColor(sCOMMUNITY_CHEST));
		// Body.
		pen.Poly({ {4, 2}, {96, 2}, {96, 44}, {4, 44} }, true);
		// Lid.
		pen.Line(4, 44, 4, 54);
		pen.Line(96, 44, 96, 54);
		pen.Arc(50, 54, 46, 18, 180, 0);
		// Straps, on the body and over the lid.
		pen.Line(22, 2, 22, 44);
		pen.Line(78, 2, 78, 44);
		pen.Line(22, 44, 22, 54 + 18 * 0.796f);
		pen.Line(78, 44, 78, 54 + 18 * 0.796f);
		// Latch with a keyhole.
		pen.Poly({ {42, 28}, {58, 28}, {58, 48}, {42, 48} }, true);
		pen.Dot(50, 37, 2.5f);
	}
}

namespace
{
	// A steam locomotive from the side, heading the way the tokens travel (-x).
	void DrawTrain(Canvas2D& d, const glm::mat4& c, float x, float y, float w, float h)
	{
		Pen pen(d, c, x, y, w, h, { 100, 62 }, INK);
		// Rail.
		pen.Line(0, 2, 100, 2);
		// Wheels, joined by the coupling rod.
		for (float wx : { 22.0f, 46.0f, 76.0f })
			pen.Ring(wx, 11, 7.5f);
		pen.Line(22, 11, 76, 11);
		// Cowcatcher at the front.
		pen.Poly({ {9, 22}, {2, 5}, {13, 5} });
		// Boiler and running board.
		pen.Poly({ {62, 44}, {9, 44}, {9, 22}, {96, 22} });
		// Smokestack and dome.
		pen.Poly({ {16, 44}, {13, 57}, {27, 57}, {24, 44} });
		pen.Arc(42, 44, 6, 6, 0, 180);
		// Cab with a window and an overhanging roof.
		pen.Poly({ {62, 22}, {62, 57}, {96, 57}, {96, 22} });
		pen.Line(58, 60, 100, 60);
		pen.Poly({ {70, 36}, {88, 36}, {88, 50}, {70, 50} }, true);
	}

	// A light bulb.
	void DrawLightBulb(Canvas2D& d, const glm::mat4& c, float x, float y, float w, float h)
	{
		Pen pen(d, c, x, y, w, h, { 50, 84 }, INK);
		// Glass, narrowing into the neck.
		pen.Arc(25, 58, 22, 22, -50, 230);
		pen.Line(25 + 22 * 0.643f, 58 - 22 * 0.766f, 34, 28);
		pen.Line(25 - 22 * 0.643f, 58 - 22 * 0.766f, 16, 28);
		// Filament.
		pen.Poly({ {20, 30}, {20, 50}, {22.5f, 56}, {25, 50}, {27.5f, 56}, {30, 50}, {30, 30} });
		// Threaded base and contact.
		pen.Poly({ {16, 28}, {34, 28}, {34, 12}, {16, 12} }, true);
		pen.Line(16, 23, 34, 23);
		pen.Line(16, 17, 34, 17);
		pen.Poly({ {19, 12}, {22, 5}, {28, 5}, {31, 12} });
	}

	// A tap on a wall pipe, with a drop falling from it.
	void DrawWaterTap(Canvas2D& d, const glm::mat4& c, float x, float y, float w, float h)
	{
		Pen pen(d, c, x, y, w, h, { 82, 70 }, INK);
		// Wall flange and the pipe into it.
		pen.Poly({ {72, 38}, {79, 38}, {79, 64}, {72, 64} }, true);
		pen.Line(40, 58, 72, 58);
		pen.Line(40, 44, 72, 44);
		// Spout curving down: outer and inner curves, and its open end.
		pen.Arc(40, 38, 20, 20, 90, 180);
		pen.Arc(40, 38, 6, 6, 90, 180);
		pen.Line(20, 38, 34, 38);
		// Handle.
		pen.Line(55, 58, 55, 66);
		pen.Line(45, 66, 65, 66);
		// The drop: a point on top, rounded below.
		pen.Line(27, 31, 27 + 6 * 0.866f, 18 + 6 * 0.5f);
		pen.Line(27, 31, 27 - 6 * 0.866f, 18 + 6 * 0.5f);
		pen.Arc(27, 18, 6, 6, 30, -210);
	}
}

void DrawPropertyIcon(Canvas2D& draw, const glm::mat4& canvas, PropertyIcon icon, float x, float y, float w, float h)
{
	if (w <= 0.0f || h <= 0.0f)
		return;
	switch (icon)
	{
	case piTRAIN:		DrawTrain(draw, canvas, x, y, w, h); break;
	case piLIGHT_BULB:	DrawLightBulb(draw, canvas, x, y, w, h); break;
	case piWATER_TAP:	DrawWaterTap(draw, canvas, x, y, w, h); break;
	default:			break;
	}
}

namespace
{
	// Income Tax: a tax form, with a folded corner, a few lines of writing, and the amount owed in a box.
	void DrawIncomeTax(Canvas2D& d, const glm::mat4& c, float x, float y, float w, float h)
	{
		Pen pen(d, c, x, y, w, h, { 50, 64 }, INK);
		// The sheet, its top-right corner folded over.
		pen.Poly({ {2, 2}, {2, 62}, {36, 62}, {48, 50}, {48, 2} }, true);
		pen.Poly({ {36, 62}, {36, 50}, {48, 50} });
		// Writing.
		pen.Line(9, 54, 29, 54);
		pen.Line(9, 46, 41, 46);
		pen.Line(9, 38, 34, 38);
		// "$" in a box: two half-turns make the S, with a stroke through it.
		pen.RoundBox(12, 4, 38, 32, 3);
		pen.Arc(25, 22, 5, 5, 20, 270);
		pen.Arc(25, 12, 5, 5, 90, -160);
		pen.Line(25, 6, 25, 30);
	}

	// Vacant Lot: an empty "for sale" sign on two posts, standing in a few tufts of grass.
	void DrawVacantLot(Canvas2D& d, const glm::mat4& c, float x, float y, float w, float h)
	{
		Pen pen(d, c, x, y, w, h, { 90, 64 }, INK);
		// The ground.
		pen.Line(2, 4, 88, 4);
		// Posts, and the sign between them with a blank line for the price.
		pen.Line(22, 4, 22, 34);
		pen.Line(68, 4, 68, 34);
		pen.Poly({ {12, 34}, {78, 34}, {78, 62}, {12, 62} }, true);
		pen.Line(24, 50, 66, 50);
		pen.Line(32, 42, 58, 42);
		// Grass.
		for (float gx : { 8.0f, 42.0f, 80.0f })
		{
			pen.Line(gx, 4, gx - 3, 12);
			pen.Line(gx + 3, 4, gx + 3, 13);
			pen.Line(gx + 6, 4, gx + 9, 12);
		}
	}

	// Luxury Tax: a diamond ring.
	void DrawLuxuryTax(Canvas2D& d, const glm::mat4& c, float x, float y, float w, float h)
	{
		Pen pen(d, c, x, y, w, h, { 60, 64 }, INK);
		pen.Ring(30, 26, 18);
		// The diamond, its point resting on the band: the pavilion, the girdle, then the crown.
		pen.Poly({ {18, 54}, {30, 44}, {42, 54} });
		pen.Line(18, 54, 42, 54);
		pen.Poly({ {18, 54}, {24, 61}, {36, 61}, {42, 54} });
		pen.Line(30, 54, 30, 44);
	}
}

bool HasSlotArt(SlotType type)
{
	switch (type)
	{
	case sINCOME_TAX:
	case sLUXURY_TAX:
	case sGO:
	case sJAIL:
	case sFREE_PARKING:
	case sGO_TO_JAIL:
	case sCHANCE:
	case sCOMMUNITY_CHEST:
	case sVACANT_LOT:
		return true;
	default:
		return false;
	}
}

void DrawSlotArt(Canvas2D& draw, const glm::mat4& canvas, SlotType type, float x, float y, float w, float h)
{
	if (w <= 0.0f || h <= 0.0f)
		return;
	switch (type)
	{
	case sGO:				DrawGo(draw, canvas, x, y, w, h); break;
	case sJAIL:				DrawJail(draw, canvas, x, y, w, h); break;
	case sFREE_PARKING:		DrawFreeParking(draw, canvas, x, y, w, h); break;
	case sGO_TO_JAIL:		DrawGoToJail(draw, canvas, x, y, w, h); break;
	case sCHANCE:			DrawChance(draw, canvas, x, y, w, h); break;
	case sCOMMUNITY_CHEST:	DrawCommunityChest(draw, canvas, x, y, w, h); break;
	case sINCOME_TAX:		DrawIncomeTax(draw, canvas, x, y, w, h); break;
	case sLUXURY_TAX:		DrawLuxuryTax(draw, canvas, x, y, w, h); break;
	case sVACANT_LOT:		DrawVacantLot(draw, canvas, x, y, w, h); break;
	default:				break;
	}
}
