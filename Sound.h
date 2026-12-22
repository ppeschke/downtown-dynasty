#pragma once
#include <cstdint>
#include <vector>

// The game's sounds. They're all made in code (MakeSound), so there are no sound files to ship.
enum class SoundId : uint8_t
{
	DICE,			// a rattle while the dice tumble, then a clack as they settle
	STEP,			// a token steps onto a square
	MONEY_IN,
	MONEY_OUT,
	PURCHASE,		// a property bought: a cash register
	CARD,			// a card drawn
	HOUSE,			// a house built
	HOTEL,			// a hotel built
	JAIL,			// sent to jail: a cell door
	BID,
	TIME_TICK,		// the last seconds of an auction
	GAVEL,			// an auction ends
	MY_TURN,
	TRADE,			// a trade needs our answer
	CHAT,
	BANKRUPT,
	WIN,
	COUNT
};

constexpr int SOUND_RATE = 44100;	// samples a second, mono

// Makes a sound: samples from -1 to 1. It's the same every time.
std::vector<float> MakeSound(SoundId id);
const char* SoundName(SoundId id);

// Plays the sounds, through XAudio2. Sounds overlap. With no sound device it does nothing, and tries again
// now and then in case one is plugged in. Everything here is used only by the window thread.
class SoundPlayer
{
public:
	SoundPlayer();
	~SoundPlayer();

	// Makes the sounds, reads the saved volume and opens the sound device.
	void Init();
	void Shutdown();

	// Plays a sound at playback time `at`, or right away if that's already past. `level` is 0 to 1.
	// The same sound asked for twice at nearly the same moment plays once, at the louder level.
	void Play(SoundId id, float level = 1.0f, double at = 0.0);
	// Starts the sounds that are due. Call once a frame, with playback's time.
	void Update(double now);

	bool Muted() const { return muted; }
	void ToggleMute();
	int Volume() const { return volume; }	// percent
	// Turning it up also unmutes.
	void ChangeVolume(int percent);

private:
	struct Device;
	struct Pending { SoundId id; float level; double at; };

	bool OpenDevice();
	void Start(const Pending& p);
	void ApplyVolume();
	void Save();

	Device* device = nullptr;		// null while there's none
	std::vector<float> samples[static_cast<size_t>(SoundId::COUNT)];
	double lastStart[static_cast<size_t>(SoundId::COUNT)];
	std::vector<Pending> pending;
	double now = 0.0;
	double retryAt = 0.0;			// when to look for a sound device again
	int volume = 80;
	bool muted = false;
	bool unsaved = false;
	double saveAt = 0.0;			// a moment after the last change, so scrolling writes the file once
};
