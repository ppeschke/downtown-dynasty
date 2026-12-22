#include "ChatBox.h"
#include "Sound.h"
#define GLFW_INCLUDE_NONE
#include "GLFW/glfw3.h"
#include "Canvas2D.h"
#include "Client.h"
#include "Palette.h"
#include "Playback.h"
#include "Player.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace
{
	constexpr float CHAT_W		= 760.0f;
	constexpr float CHAT_X		= (1600.0f - CHAT_W) / 2;	// centered across the whole window
	constexpr float CHAT_Y		= 10.0f;					// the bar's bottom edge
	constexpr float BAR_H		= 30.0f;
	constexpr float PAD			= 10.0f;
	constexpr float ROW_H		= 20.0f;					// a line of chat above the bar
	constexpr float ROWS_GAP	= 4.0f;						// between the bar and the lines above it
	constexpr int ROWS_SHOWN	= 8;
	constexpr size_t LINES_KEPT	= 50;
	constexpr double SHOW_TIME	= 10.0;						// a line stays up this long with the bar closed...
	constexpr double FADE_TIME	= 2.0;						// ...the last of it fading out
	constexpr double BLINK_TIME	= 0.5;

	const glm::mat4 IDENTITY(1.0f);
	const glm::vec4 BAR_FILL	(0.0f, 0.0f, 0.0f, 0.92f);
	const glm::vec4 BAR_EDGE	(0.45f, 0.45f, 0.50f, 1.0f);
	const glm::vec4 ROW_FILL	(0.0f, 0.0f, 0.0f, 0.85f);
	const glm::vec4 WHITE		(1.0f, 1.0f, 1.0f, 1.0f);
	const glm::vec4 HINT		(0.55f, 0.55f, 0.60f, 1.0f);

	glm::vec4 Faded(glm::vec4 c, float alpha)
	{
		c.a *= alpha;
		return c;
	}
}

void ChatBox::Open(double now)
{
	open = true;
	openedAt = now;
}

void ChatBox::Close()
{
	open = false;
}

void ChatBox::Cancel()
{
	open = false;
	draft.clear();
}

void ChatBox::HandleKey(const Input::KeyEvent& ev, Client& client)
{
	if (Input::KeyEvent::CHAR == ev.kind)
	{
		// The font only has printable ASCII, and the server would drop anything else anyway.
		if (ev.codepoint >= 32 && ev.codepoint <= 126 && draft.size() < MAX_CHAT_LENGTH)
			draft.push_back(static_cast<char>(ev.codepoint));
		return;
	}

	switch (ev.key)
	{
	case GLFW_KEY_ENTER:
	case GLFW_KEY_KP_ENTER:
		if (!ev.repeat)
		{
			client.SendChat(draft);		// nothing goes if it's empty
			Cancel();
		}
		break;
	case GLFW_KEY_ESCAPE:
		if (!ev.repeat)
			Cancel();
		break;
	case GLFW_KEY_BACKSPACE:			// holding it keeps deleting
		if (!draft.empty())
			draft.pop_back();
		break;
	default:
		break;							// every other key stops here
	}
}

void ChatBox::Receive(Client& client, Playback& playback)
{
	Client::ChatLine incoming;
	while (client.PopChat(incoming))
	{
		Line line{ "Player " + std::to_string(incoming.player + 1), WHITE, incoming.text, playback.now };
		EnterLockWrapper(client.game.lock);
		const Player* p = client.players[incoming.player];
		if (nullptr != p)
		{
			if (!p->name.empty())
				line.name = p->name;
			line.color = PlayerColor(p->color);
		}
		LeaveLockWrapper(client.game.lock);

		playback.AddLog(line.name + ": " + line.text);
		if (incoming.player != client.myIndex)
			playback.sounds.Play(SoundId::CHAT);
		lines.push_back(line);
		while (lines.size() > LINES_KEPT)
			lines.pop_front();
	}
}

bool ChatBox::Contains(glm::vec2 p) const
{
	return open && p.x >= CHAT_X && p.x < CHAT_X + CHAT_W && p.y >= CHAT_Y && p.y < CHAT_Y + BAR_H;
}

void ChatBox::Draw(Canvas2D& draw, double now) const
{
	const Font& font = draw.largeFont;
	const float textW = CHAT_W - 2 * PAD;

	// The lines above the bar, as rows: each line wrapped to the width, the sender's name leading its
	// first row. Newest at the bottom; open, the latest few; closed, only the recent ones, fading.
	struct Row
	{
		const Line* line;
		std::string text;
		bool first;				// starts with the sender's name
		float alpha;
	};
	std::vector<Row> rows;		// built newest first
	for (auto it = lines.rbegin(); it != lines.rend() && rows.size() < ROWS_SHOWN; ++it)
	{
		float alpha = 1.0f;
		if (!open)
		{
			double age = now - it->time;
			if (age >= SHOW_TIME)
				break;			// everything older is gone too
			alpha = static_cast<float>(std::clamp((SHOW_TIME - age) / FADE_TIME, 0.0, 1.0));
		}
		std::vector<std::string> wrapped = font.WrapText(it->name + ": " + it->text, static_cast<int>(textW));
		for (size_t i = wrapped.size(); i-- > 0 && rows.size() < ROWS_SHOWN;)
			rows.push_back({ &*it, wrapped[i], 0 == i, alpha });
	}

	const float baselineInRow = (ROW_H - font.Ascender()) / 2;
	float y = CHAT_Y + BAR_H + ROWS_GAP;
	for (const Row& r : rows)
	{
		draw.DrawRect(IDENTITY, CHAT_X, y, CHAT_W, ROW_H, Faded(ROW_FILL, r.alpha), 0.0f);
		float x = CHAT_X + PAD;
		std::string rest = r.text;
		const std::string label = r.line->name + ":";
		if (r.first && 0 == rest.compare(0, label.size(), label))
		{
			draw.text.DrawString(IDENTITY, font, label, x, y + baselineInRow, Faded(r.line->color, r.alpha));
			x += static_cast<float>(font.MeasureText(label));
			rest = rest.substr(label.size());
		}
		draw.text.DrawString(IDENTITY, font, rest, x, y + baselineInRow, Faded(WHITE, r.alpha));
		y += ROW_H;
	}

	if (!open)
		return;

	// The bar: what's been typed, the end of it if it's too long to fit, and a blinking caret.
	draw.DrawRect(IDENTITY, CHAT_X, CHAT_Y, CHAT_W, BAR_H, BAR_FILL, 1.0f, BAR_EDGE, 4.0f);
	const float baseline = CHAT_Y + (BAR_H - font.Ascender()) / 2;
	const float caretW = 2.0f;
	float x = CHAT_X + PAD;
	if (draft.empty())
	{
		draw.text.DrawString(IDENTITY, font, "Say something... (Enter sends, Esc cancels)", x + caretW + 4.0f, baseline, HINT);
	}
	else
	{
		size_t start = 0;
		while (start < draft.size() && font.MeasureText(draft.substr(start)) > textW - caretW - 2.0f)
			++start;
		std::string shown = draft.substr(start);
		draw.text.DrawString(IDENTITY, font, shown, x, baseline, WHITE);
		x += static_cast<float>(font.MeasureText(shown)) + 1.0f;
	}
	if (std::fmod(now - openedAt, 2 * BLINK_TIME) < BLINK_TIME)
		draw.DrawRect(IDENTITY, x, baseline - font.Descender(), caretW, static_cast<float>(font.Ascender() + font.Descender()), WHITE, 0.0f);
}
