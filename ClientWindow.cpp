#include <Windows.h>
#include <algorithm>
#include "glad/glad.h"
#include "GLFW/glfw3.h"
#define GLFW_EXPOSE_NATIVE_WIN32
#include "GLFW/glfw3native.h"
#include <dwmapi.h>
#include "BoardRenderer.h"
#include "Canvas2D.h"
#include "PlayerPanel.h"
#include "Overlay.h"
#include "Input.h"
#include "Playback.h"
#include "Sound.h"
#include "Client.h"
#include "ClientWindow.h"
#include "common.h"

#pragma comment(lib, "opengl32.lib")
#pragma comment(lib, "glfw3.lib")
#pragma comment(lib, "dwmapi.lib")

#define WINDOW_WIDTH 1600
#define WINDOW_HEIGHT 900

// What GLFW's callbacks reach through the window's user pointer.
struct WindowContext
{
	Playback& playback;
	Input input;
};

LRESULT CALLBACK WindowProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
	switch (uMsg)
	{
	case WM_DESTROY:
		PostQuitMessage(0);
		return 0;
	case WM_CLOSE:
		DestroyWindow(hWnd);
		return 0;
	default:
		return DefWindowProc(hWnd, uMsg, wParam, lParam);
	}
}

// Centers the window in the primary monitor's work area (the part the taskbar doesn't cover), so
// it's all on screen: Windows' own placement can cascade it down far enough for the taskbar to hide
// the bottom. What gets centered is the frame you can see: on Windows 10 and 11 a window's rectangle
// also includes an invisible resize border, which DWM can tell us the size of.
void CenterOnPrimaryMonitor(GLFWwindow* window)
{
	GLFWmonitor* monitor = glfwGetPrimaryMonitor();
	if (nullptr == monitor)
		return;
	int areaX = 0, areaY = 0, areaW = 0, areaH = 0;
	glfwGetMonitorWorkarea(monitor, &areaX, &areaY, &areaW, &areaH);

	// The visible frame's size, and how far its top-left sits from the client area's top-left.
	int frameLeft = 0, frameTop = 0, frameRight = 0, frameBottom = 0;
	glfwGetWindowFrameSize(window, &frameLeft, &frameTop, &frameRight, &frameBottom);
	HWND hwnd = glfwGetWin32Window(window);
	RECT outer{}, visible{};
	if (GetWindowRect(hwnd, &outer)
		&& SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &visible, sizeof(visible))))
	{
		// Trim the invisible border off each side of GLFW's frame.
		frameLeft -= visible.left - outer.left;
		frameTop -= visible.top - outer.top;
		frameRight -= outer.right - visible.right;
		frameBottom -= outer.bottom - visible.bottom;
	}
	const int visibleW = frameLeft + WINDOW_WIDTH + frameRight;
	const int visibleH = frameTop + WINDOW_HEIGHT + frameBottom;

	// Centered, but never off the top-left of the work area if it's too small to hold the window.
	int left = (std::max)(areaX, areaX + (areaW - visibleW) / 2);
	int top = (std::max)(areaY, areaY + (areaH - visibleH) / 2);
	glfwSetWindowPos(window, left + frameLeft, top + frameTop);	// GLFW positions the client area
}

void HideConsole()
{
	ShowWindow(GetConsoleWindow(), SW_HIDE);
}

// The window couldn't start. Say why (the console may be hidden, so in a message box), then end the
// program: without the window, a client would sit connected, holding its seat, with nothing on screen.
static void StartupFailed(const std::string& why)
{
	char folder[MAX_PATH] = "?";
	GetCurrentDirectoryA(MAX_PATH, folder);
	FileLog(lERROR, "The window couldn't start: %s", why.c_str());
	std::string text = "Downtown Dynasty couldn't start.\n\n" + why
		+ "\n\nIt looks for its shaders and font in the folder it was started in:\n" + folder
		+ "\n\nddclient.log there has more.";
	MessageBoxA(nullptr, text.c_str(), "Downtown Dynasty", MB_OK | MB_ICONERROR);
	AbortGame();
}

unsigned int WindowThread(void* param)
{
	Client* client = static_cast<Client*>(param);

	glfwInit();
	glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
	glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
	glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
	glfwWindowHint(GLFW_RESIZABLE, GLFW_FALSE);	// the layout is a fixed 1600x900
	glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);	// shown once it's in place, so it doesn't jump

	GLFWwindow* window = glfwCreateWindow(WINDOW_WIDTH, WINDOW_HEIGHT, "Downtown Dynasty", NULL, NULL);
	if (nullptr == window)
	{
		glfwTerminate();
		StartupFailed("The game window couldn't be created (it needs OpenGL 3.3).");
		return 1;
	}

	CenterOnPrimaryMonitor(window);
	glfwShowWindow(window);

	glfwMakeContextCurrent(window);
	glfwSwapInterval(1);	// wait for vsync instead of redrawing as fast as possible

	if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress))
	{
		glfwDestroyWindow(window);
		glfwTerminate();
		StartupFailed("OpenGL couldn't be loaded (GLAD failed to initialize).");
		return 1;
	}

	Canvas2D canvas;
	BoardRenderer board;
	PlayerPanel panel;
	auto shutdown = [&]()
	{
		panel.Shutdown();
		board.Shutdown();
		canvas.Shutdown();
	};
	bool canvasOk = canvas.Init();
	if (!canvasOk || !board.Init(canvas) || !panel.Init(canvas))
	{
		std::string why = (!canvasOk ? canvas.problem : "The board or player panel couldn't be set up.");
		shutdown();
		glfwDestroyWindow(window);
		glfwTerminate();
		StartupFailed(why);
		return 1;
	}

	SoundPlayer sounds;
	sounds.Init();
	Playback playback(*client, sounds);
	Overlay overlay;
	WindowContext context{ playback, Input{} };
	glfwSetWindowUserPointer(window, &context);

	// The keyboard: keys and typed characters are queued in order, and the overlay hands each one
	// to whatever is on top (the chat box, the card, then the game).
	glfwSetKeyCallback(window, [](GLFWwindow* w, int key, int, int action, int mods)
	{
		if (GLFW_PRESS != action && GLFW_REPEAT != action)
			return;
		Input& input = static_cast<WindowContext*>(glfwGetWindowUserPointer(w))->input;
		input.keys.push_back({ Input::KeyEvent::KEY, key, GLFW_REPEAT == action, 0, 0 != (mods & GLFW_MOD_CONTROL) });
	});
	glfwSetCharCallback(window, [](GLFWwindow* w, unsigned int codepoint)
	{
		Input& input = static_cast<WindowContext*>(glfwGetWindowUserPointer(w))->input;
		input.keys.push_back({ Input::KeyEvent::CHAR, 0, false, codepoint });
	});
	// The mouse, converted from window coordinates (origin top-left) to the layout (origin bottom-left).
	glfwSetCursorPosCallback(window, [](GLFWwindow* w, double x, double y)
	{
		int width, height;
		glfwGetWindowSize(w, &width, &height);
		if (width <= 0 || height <= 0)
			return;
		Input& input = static_cast<WindowContext*>(glfwGetWindowUserPointer(w))->input;
		input.mouse = glm::vec2(static_cast<float>(x) * WINDOW_WIDTH / width,
			WINDOW_HEIGHT - static_cast<float>(y) * WINDOW_HEIGHT / height);
		input.inside = true;
	});
	glfwSetCursorEnterCallback(window, [](GLFWwindow* w, int entered)
	{
		static_cast<WindowContext*>(glfwGetWindowUserPointer(w))->input.inside = (GLFW_TRUE == entered);
	});
	glfwSetMouseButtonCallback(window, [](GLFWwindow* w, int button, int action, int)
	{
		Input& input = static_cast<WindowContext*>(glfwGetWindowUserPointer(w))->input;
		if (GLFW_MOUSE_BUTTON_LEFT == button)
		{
			if (GLFW_PRESS == action)
			{
				input.down = true;
				input.pressed = true;
			}
			else if (GLFW_RELEASE == action)
			{
				input.down = false;
				input.released = true;
			}
		}
		else if (GLFW_MOUSE_BUTTON_RIGHT == button)	// selling in build mode
		{
			if (GLFW_PRESS == action)
			{
				input.rightDown = true;
				input.rightPressed = true;
			}
			else if (GLFW_RELEASE == action)
			{
				input.rightDown = false;
				input.rightReleased = true;
			}
		}
	});

	glfwSetScrollCallback(window, [](GLFWwindow* w, double, double y)
	{
		static_cast<WindowContext*>(glfwGetWindowUserPointer(w))->input.scroll += static_cast<float>(y);
	});

	// The hand over anything clickable.
	GLFWcursor* handCursor = glfwCreateStandardCursor(GLFW_HAND_CURSOR);
	bool showingHand = false;

	while (!glfwWindowShouldClose(window) && !WaitForQuit(0))
	{
		glfwPollEvents();
		context.input.shift = GLFW_PRESS == glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) || GLFW_PRESS == glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT);

		playback.Update(glfwGetTime());
		overlay.HandleInput(*client, playback, context.input, panel);
		context.input.EndFrame();
		sounds.Update(glfwGetTime());
		if (overlay.QuitRequested())	// Escape, when nothing above the game used it
			glfwSetWindowShouldClose(window, true);
		if (overlay.OverClickable() != showingHand)
		{
			showingHand = overlay.OverClickable();
			glfwSetCursor(window, showingHand ? handCursor : nullptr);
		}

		board.Update(*client);
		panel.Update(*client, playback);

		// The layout is in a fixed 1600x900 space (the board on the left, the panel on the right),
		// stretched to the framebuffer (which can differ from the window's size under display scaling).
		int fbWidth, fbHeight;
		glfwGetFramebufferSize(window, &fbWidth, &fbHeight);
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		glViewport(0, 0, fbWidth, fbHeight);
		glClearColor(0.2f, 0.3f, 0.3f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT);

		int split = fbWidth * BoardRenderer::SIZE / WINDOW_WIDTH;
		board.Present(0, 0, split, fbHeight * BoardRenderer::SIZE / WINDOW_HEIGHT);
		panel.Present(split, 0, fbWidth, fbHeight * PlayerPanel::HEIGHT / WINDOW_HEIGHT);

		// Tokens, dice, money and cards are drawn fresh on top every frame.
		overlay.Draw(canvas, *client, playback, context.input);

		glfwSwapBuffers(window);
	}

	// A finished game has no seat to come back to. Not before now: a crash on the stats screen can still rejoin.
	if (playback.gameOver)
		client->ForgetSession();

	sounds.Shutdown();
	shutdown();
	if (handCursor)
		glfwDestroyCursor(handCursor);
	glfwDestroyWindow(window);
	glfwTerminate();

	// Closing the window ends the program.
	AbortGame();
	return 0;
}
