#include "glad/glad.h"
#include "BoardRenderer.h"
#include "Client.h"
#include "Palette.h"
#include "Player.h"
#include "SlotArt.h"
#include <algorithm>
#include <string>
#include <glm/gtc/matrix_transform.hpp>

namespace
{
	constexpr float AREA		= static_cast<float>(BoardRenderer::SIZE);
	constexpr float CORNER		= 138.0f;						// corner squares are CORNER x CORNER
	constexpr float CELL		= 69.0f;						// short edge of a regular square
	constexpr float BOARD		= 2 * CORNER + 9 * CELL;		// 897
	constexpr float BOARD_Y		= AREA - BOARD;					// keeps the board flush with the top of the area
	constexpr float BAND_DEPTH	= 28.0f;						// the color strip on a property
	constexpr float BORDER		= 2.0f;
	constexpr float TEXT_PAD	= 4.0f;							// gap between text and a border
	constexpr float ART_GAP		= 6.0f;							// gap between a square's label and its picture
	constexpr float OWNER_MARK	= 10.0f;						// the owner's color, bottom-right of a property
	constexpr float HOUSE		= 10.0f;						// a house on the color band
	constexpr float HOUSE_GAP	= 3.0f;
	constexpr int HOUSES_PER_ROW = 4;							// more than this wraps to another row
	constexpr float HOTEL_W		= 26.0f;
	constexpr float HOTEL_H		= 14.0f;
	constexpr float TITLE_BASELINE = 429.0f;					// puts the game's name in the middle of the board

	const glm::vec4 BACKGROUND	(0.83f, 0.90f, 0.81f, 1.0f);
	const glm::vec4 SLOT_FILL	(0.83f, 0.90f, 0.81f, 1.0f);
	const glm::vec4 BORDER_COLOR(0.0f, 0.0f, 0.0f, 1.0f);
	const glm::vec4 TEXT_COLOR	(0.0f, 0.0f, 0.0f, 1.0f);
	const glm::vec4 POT_COLOR	(0.08f, 0.45f, 0.22f, 1.0f);	// Free Parking Money's pot, in money green
	const glm::vec4 HOUSE_COLOR	(0.15f, 0.65f, 0.25f, 1.0f);
	const glm::vec4 HOTEL_COLOR	(0.85f, 0.15f, 0.15f, 1.0f);

	struct SlotRect { float x, y, width, height; };

	// Where a slot sits on the board, in board-area pixels (origin bottom-left).
	// Slots run clockwise from Go in the top-left corner:
	// top row (0-9), right column (10-19), bottom row (20-29), left column (30-39).
	SlotRect CalculateSlotRect(uint8_t slot)
	{
		uint8_t index = slot % 10;
		float length = (index == 0) ? CORNER : CELL;					// size in the direction of travel
		float along  = (index == 0) ? 0.0f : CORNER + (index - 1) * CELL;
		float back   = BOARD - along - length;							// same position, measured from the far end

		switch (slot / 10)
		{
		case 0:  return { along,          BOARD_Y + BOARD - CORNER, length, CORNER };	// top, heading right
		case 1:  return { BOARD - CORNER, BOARD_Y + back,           CORNER, length };	// right, heading down
		case 2:  return { back,           BOARD_Y,                  length, CORNER };	// bottom, heading left
		default: return { 0.0f,           BOARD_Y + along,          CORNER, length };	// left, heading up
		}
	}

	// A slot's size in its own "seen from below" space: x across it, y from its outer edge toward the center.
	glm::vec2 SlotLocalSize(uint8_t slot)
	{
		return (slot % 10 == 0) ? glm::vec2(CORNER, CORNER) : glm::vec2(CELL, CORNER);
	}

	// Maps a slot's local space, drawn as if it were on the bottom row and you were sitting below it,
	// onto the board, turned so its inner edge faces the center.
	// The transforms apply bottom to top: center the local box on 0,0, turn it, then move it into place.
	glm::mat4 SlotCanvas(uint8_t slot)
	{
		// Rotation is counterclockwise (y is up). The top row is upside down, and the right column's
		// "up" points left, toward the center.
		static const float angle[4] = { 180.0f, 90.0f, 0.0f, 270.0f };	// top, right, bottom, left
		SlotRect r = CalculateSlotRect(slot);
		glm::vec2 local = SlotLocalSize(slot);

		glm::mat4 m(1.0f);
		m = glm::translate(m, glm::vec3(r.x + r.width / 2, r.y + r.height / 2, 0.0f));
		m = glm::rotate(m, glm::radians(angle[slot / 10]), glm::vec3(0.0f, 0.0f, 1.0f));
		m = glm::translate(m, glm::vec3(-local.x / 2, -local.y / 2, 0.0f));
		return m;
	}
}

glm::vec2 BoardRenderer::SlotCenter(uint8_t slot)
{
	SlotRect r = CalculateSlotRect(slot % 40);
	return glm::vec2(r.x + r.width / 2, r.y + r.height / 2);
}

glm::vec4 BoardRenderer::SlotBounds(uint8_t slot)
{
	SlotRect r = CalculateSlotRect(slot % 40);
	return glm::vec4(r.x, r.y, r.width, r.height);
}

glm::vec2 BoardRenderer::SlotInward(uint8_t slot)
{
	static const glm::vec2 inward[4] = { { 0.0f, -1.0f }, { -1.0f, 0.0f }, { 0.0f, 1.0f }, { 1.0f, 0.0f } };
	return inward[(slot % 40) / 10];
}

int BoardRenderer::SlotAt(glm::vec2 point)
{
	for (uint8_t slot = 0; slot < 40; ++slot)
	{
		SlotRect r = CalculateSlotRect(slot);
		if (point.x >= r.x && point.x < r.x + r.width && point.y >= r.y && point.y < r.y + r.height)
			return slot;
	}
	return -1;
}

bool BoardRenderer::Init(Canvas2D& canvas)
{
	draw = &canvas;
	backgroundDrawn = false;
	return target.Create(SIZE, SIZE);
}

void BoardRenderer::Shutdown()
{
	target.Destroy();
	draw = nullptr;
}

void BoardRenderer::Update(Client& client)
{
	uint64_t dirty = client.dirtySlots.exchange(0);
	if (0 == dirty && backgroundDrawn)
		return;

	target.Bind();
	draw->SetArea(AREA, AREA);

	if (!backgroundDrawn)
	{
		draw->DrawRect(glm::mat4(1.0f), 0.0f, 0.0f, AREA, AREA, BACKGROUND, 0.0f);
		draw->text.DrawString(glm::mat4(1.0f), draw->titleFont, "Downtown Dynasty", BOARD / 2, TITLE_BASELINE,
			TEXT_COLOR, TextRenderer::CENTER);
		backgroundDrawn = true;
		dirty = Client::ALL_SLOTS;
	}

	// A slot changed between exchange() and here gets drawn now and again next frame. That's harmless.
	EnterLockWrapper(client.game.lock);
	for (uint8_t slot = 0; slot < 40; ++slot)
	{
		if (dirty & (1ull << slot))
			DrawSlot(client, slot);
	}
	LeaveLockWrapper(client.game.lock);

	glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void BoardRenderer::Present(int x0, int y0, int x1, int y1)
{
	target.BlitTo(x0, y0, x1, y1);
}

// Everything here is drawn in the slot's local space (see SlotCanvas): the slot is local.x wide,
// local.y deep, and its inner edge (the one facing the center of the board) is at the top.
void BoardRenderer::DrawSlot(Client& client, uint8_t slot)
{
	Slot& s = client.game.board.slots[slot];
	glm::mat4 canvas = SlotCanvas(slot);
	glm::vec2 local = SlotLocalSize(slot);
	TextRenderer& text = draw->text;

	draw->DrawRect(canvas, 0.0f, 0.0f, local.x, local.y, SLOT_FILL, BORDER, BORDER_COLOR);

	// Nothing more until the board has arrived from the server.
	if (sNONE == s.type)
		return;

	Property* property = (sPROPERTY == s.type ? s.property : nullptr);
	glm::vec4 band;
	bool hasBand = (nullptr != property && PropertyBandColor(property->color, band));
	if (hasBand)
		draw->DrawRect(canvas, 0.0f, local.y - BAND_DEPTH, local.x, BAND_DEPTH, band, BORDER, BORDER_COLOR);

	const float inset = BORDER + TEXT_PAD;
	const float textWidth = local.x - 2 * inset;
	const float centerX = local.x / 2;

	if (nullptr != property)
	{
		// Name from the inner edge down (under the color band if there is one), price along the outer edge.
		float top = hasBand ? local.y - BAND_DEPTH - TEXT_PAD : local.y - inset;
		const Font& nameFont = draw->FitNameFont(property->name, textWidth);
		text.DrawStringBlock(canvas, nameFont, property->name, centerX, top, textWidth, TEXT_COLOR);
		const Font& priceFont = draw->nameFonts[0];
		text.DrawString(canvas, priceFont, "$" + std::to_string(property->value),
			centerX, inset + priceFont.Descender(), TEXT_COLOR, TextRenderer::CENTER);

		// Houses (green squares, in rows across the color band) or a hotel (one red block in the middle of it).
		if (hasBand && property->houseLevel > 0)
		{
			const float bandBottom = local.y - BAND_DEPTH;
			if (property->houseLevel >= HOTEL_LEVEL)
			{
				draw->DrawRect(canvas, centerX - HOTEL_W / 2, bandBottom + (BAND_DEPTH - HOTEL_H) / 2, HOTEL_W, HOTEL_H,
					HOTEL_COLOR, 1.0f, BORDER_COLOR);
			}
			else
			{
				const int count = property->houseLevel;
				const int rows = (count + HOUSES_PER_ROW - 1) / HOUSES_PER_ROW;
				const float step = HOUSE + HOUSE_GAP;
				for (int i = 0; i < count; ++i)
				{
					int rowIndex = i / HOUSES_PER_ROW;
					int inRow = std::min(HOUSES_PER_ROW, count - rowIndex * HOUSES_PER_ROW);
					int col = i % HOUSES_PER_ROW;
					float x = centerX + (col - (inRow - 1) / 2.0f) * step - HOUSE / 2;
					float y = bandBottom + BAND_DEPTH / 2 + ((rows - 1) / 2.0f - rowIndex) * step - HOUSE / 2;
					draw->DrawRect(canvas, x, y, HOUSE, HOUSE, HOUSE_COLOR, 1.0f, BORDER_COLOR);
				}
			}
		}

		// Who owns it: a small square of their color in the bottom-right corner (faded if it's mortgaged).
		if (nullptr != property->owner)
		{
			glm::vec4 c = PlayerColor(property->owner->color);
			draw->DrawRect(canvas, local.x - inset - OWNER_MARK, inset, OWNER_MARK, OWNER_MARK,
				property->mortgaged ? Muted(c) : c, 1.0f, BORDER_COLOR);
		}

		// The property's picture (a train, a bulb...), in the space between the name and the price.
		if (piNONE != property->icon && nameFont.IsLoaded() && priceFont.IsLoaded())
		{
			float nameHeight = static_cast<float>(nameFont.WrapText(property->name, static_cast<int>(textWidth)).size() * nameFont.LineHeight());
			float artTop = top - nameHeight - ART_GAP;
			float artBottom = inset + priceFont.LineHeight() + ART_GAP;
			DrawPropertyIcon(*draw, canvas, property->icon, inset, artBottom, textWidth, artTop - artBottom);
		}
	}
	else
	{
		// Everything else: Go, Jail, Chance, the taxes... The layout follows the square's size and the picture
		// follows its type, so a board that puts Go in a regular square, or Chance in a corner, still looks right.
		const bool corner = (local.x >= local.y);
		const bool art = HasSlotArt(s.type);
		std::string label = s.GetString();
		const Font& font = corner ? draw->largeFont : draw->FitNameFont(label, textWidth);
		float labelHeight = font.IsLoaded()
			? static_cast<float>(font.WrapText(label, static_cast<int>(textWidth)).size() * font.LineHeight()) : 0.0f;

		if (corner && !art)
		{
			// A corner with nothing to draw: the label in the middle.
			text.DrawStringBlock(canvas, font, label, centerX, (local.y + labelHeight) / 2, textWidth, TEXT_COLOR);
		}
		else
		{
			// The label along the inner edge, and the picture (if any) in the space left below it.
			float top = local.y - inset;
			text.DrawStringBlock(canvas, font, label, centerX, top, textWidth, TEXT_COLOR);
			if (art)
			{
				float artTop = top - labelHeight - ART_GAP;
				float artBottom = inset;
				// Free Parking Money: the pot along the outer edge, under the car.
				const Font& potFont = corner ? draw->largeFont : draw->nameFonts[0];
				if (sFREE_PARKING == s.type && client.game.board.showPot && potFont.IsLoaded())
				{
					text.DrawString(canvas, potFont, "$" + std::to_string(client.game.board.FreeParkingMoney),
						centerX, inset + potFont.Descender(), POT_COLOR, TextRenderer::CENTER);
					artBottom = inset + potFont.LineHeight() + ART_GAP;
				}
				DrawSlotArt(*draw, canvas, s.type, inset, artBottom, textWidth, artTop - artBottom);
			}
		}

		// A square that isn't a street but can be owned (Warden's Jail): its owner's mark, as on a street.
		if (nullptr != s.property && nullptr != s.property->owner)
		{
			glm::vec4 c = PlayerColor(s.property->owner->color);
			draw->DrawRect(canvas, local.x - inset - OWNER_MARK, inset, OWNER_MARK, OWNER_MARK,
				s.property->mortgaged ? Muted(c) : c, 1.0f, BORDER_COLOR);
		}
	}
}
