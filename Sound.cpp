#define NOMINMAX
#include <windows.h>
#include <xaudio2.h>
#include "Sound.h"
#include "common.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#pragma comment(lib, "xaudio2.lib")
#pragma comment(lib, "ole32.lib")

namespace
{
	constexpr float TAU = 6.28318531f;
	constexpr float DICE_SETTLE = 0.7f;		// when the dice stop tumbling (Playback::DICE_TUMBLE_TIME)

	// One part of a tone: its pitch and loudness relative to the note. Higher parts die away sooner.
	struct Partial { float ratio, level; };

	const std::vector<Partial> PLAIN		= { { 1.0f, 1.0f } };
	const std::vector<Partial> BELL		= { { 1.0f, 1.0f }, { 2.0f, 0.45f }, { 3.01f, 0.2f }, { 5.4f, 0.08f } };
	const std::vector<Partial> COIN		= { { 1.0f, 1.0f }, { 2.76f, 0.5f }, { 5.4f, 0.25f } };
	const std::vector<Partial> MALLET	= { { 1.0f, 1.0f }, { 4.0f, 0.25f }, { 9.2f, 0.06f } };
	const std::vector<Partial> BRASS	= { { 1.0f, 1.0f }, { 2.0f, 0.7f }, { 3.0f, 0.5f }, { 4.0f, 0.3f }, { 5.0f, 0.18f }, { 6.0f, 0.1f } };
	const std::vector<Partial> WOOD		= { { 1.0f, 1.0f }, { 2.57f, 0.5f }, { 4.2f, 0.25f } };
	const std::vector<Partial> IRON		= { { 1.0f, 1.0f }, { 1.51f, 0.8f }, { 2.27f, 0.7f }, { 2.92f, 0.5f }, { 3.76f, 0.4f }, { 4.83f, 0.3f } };

	struct Note
	{
		float at;				// seconds from the start of the sound
		float pitch;			// Hz
		float level;
		float decay;			// seconds for it to fade to about a third
		float attack = 0.002f;
		float length = 0.0f;	// cut off (with a short fade) after this; 0 lets it ring out
		float glideTo = 0.0f;	// slides to this pitch over its length (or decay)
		float vibrato = 0.0f;	// how far the pitch wobbles, as a fraction of it
	};

	// Sounds are built by adding parts into one of these.
	class Mix
	{
	public:
		explicit Mix(uint32_t s) : seed(s) {}

		// -1 to 1, the same sequence every time.
		float Random()
		{
			seed = seed * 1664525u + 1013904223u;
			return static_cast<float>(seed >> 8) / 8388608.0f - 1.0f;
		}

		void Tone(const Note& n, const std::vector<Partial>& partials)
		{
			const float length = n.length > 0.0f ? n.length : n.decay * 7.0f;
			const float release = std::min(0.03f, length / 4);
			const float slide = n.length > 0.0f ? n.length : n.decay;
			float phase = 0.0f;		// in turns
			for (int i = 0; i < Samples(length); ++i)
			{
				const float t = static_cast<float>(i) / SOUND_RATE;
				float pitch = n.pitch;
				if (n.glideTo > 0.0f)
					pitch *= std::pow(n.glideTo / n.pitch, std::min(1.0f, t / slide));
				pitch *= 1.0f + n.vibrato * std::sin(TAU * 5.5f * t);
				phase += pitch / SOUND_RATE;

				float value = 0.0f;
				for (const Partial& p : partials)
				{
					if (pitch * p.ratio < SOUND_RATE * 0.45f)
						value += p.level * std::sin(TAU * std::fmod(phase * p.ratio, 1.0f)) * std::exp(-t * std::sqrt(p.ratio) / n.decay);
				}
				const float envelope = std::min(1.0f, t / n.attack) * std::min(1.0f, (length - t) / release);
				Add(n.at, i, value * envelope * n.level);
			}
		}

		// Noise around one pitch, sliding to another. A higher `focus` sounds more like a note, a lower one like air.
		void Noise(float at, float length, float level, float decay, float from, float to, float focus, float attack = 0.001f)
		{
			float x1 = 0, x2 = 0, y1 = 0, y2 = 0;
			for (int i = 0; i < Samples(length); ++i)
			{
				const float t = static_cast<float>(i) / SOUND_RATE;
				const float w = TAU * from * std::pow(to / from, t / length) / SOUND_RATE;
				const float alpha = std::sin(w) / (2.0f * focus);
				const float x = Random();
				const float y = (alpha * (x - x2) + 2.0f * std::cos(w) * y1 - (1.0f - alpha) * y2) / (1.0f + alpha);
				x2 = x1; x1 = x;
				y2 = y1; y1 = y;
				const float envelope = std::min(1.0f, t / attack) * std::exp(-t / decay) * std::min(1.0f, (length - t) / 0.005f);
				Add(at, i, y * envelope * level);
			}
		}

		// Something hard hitting something wooden.
		void Knock(float at, float pitch, float level, float decay)
		{
			Tone({ at, pitch, level, decay, 0.0005f }, WOOD);
			Noise(at, 0.02f, level * 0.8f, 0.004f, pitch * 3, pitch * 2, 0.8f, 0.0003f);
		}

		// Repeats what's there so far, quieter each time: a room.
		void Echo(float delay, float level, int times)
		{
			const std::vector<float> dry = samples;
			float gain = level;
			for (int n = 1; n <= times; ++n, gain *= level)
			{
				for (size_t i = 0; i < dry.size(); ++i)
					Add(delay * n, static_cast<int>(i), dry[i] * gain);
			}
		}

		// Sets the loudest point to `peak`, trims silence off the end and fades out what's left of it.
		std::vector<float> Finish(float peak)
		{
			float loudest = 0.0f;
			for (float s : samples)
				loudest = std::max(loudest, std::fabs(s));
			if (loudest <= 0.0f)
				return samples;
			for (float& s : samples)
				s *= peak / loudest;
			while (!samples.empty() && std::fabs(samples.back()) < 0.001f)
				samples.pop_back();
			const size_t fade = std::min(samples.size(), static_cast<size_t>(SOUND_RATE / 100));
			for (size_t i = 0; i < fade; ++i)
				samples[samples.size() - 1 - i] *= static_cast<float>(i) / fade;
			return samples;
		}

	private:
		static int Samples(float seconds) { return static_cast<int>(seconds * SOUND_RATE); }

		void Add(float at, int i, float value)
		{
			const size_t index = static_cast<size_t>(Samples(at) + i);
			if (index >= samples.size())
				samples.resize(index + 1, 0.0f);
			samples[index] += value;
		}

		std::vector<float> samples;
		uint32_t seed;
	};

	void HammerTap(Mix& mix, float at, float level)
	{
		mix.Knock(at, 520.0f, level, 0.025f);
		mix.Tone({ at, 2350.0f, level * 0.25f, 0.04f, 0.0005f }, IRON);
	}
}

// The number given to Finish is the sound's loudness next to the others: ones heard all the time are quieter.
std::vector<float> MakeSound(SoundId id)
{
	Mix mix(static_cast<uint32_t>(id) * 7919u + 17u);
	switch (id)
	{
	case SoundId::DICE:
		for (float at = 0.0f; at < DICE_SETTLE - 0.05f; at += 0.055f + 0.025f * mix.Random())
			mix.Knock(at, 1900.0f + 500.0f * mix.Random(), 0.35f + 0.12f * mix.Random(), 0.01f);
		for (float at : { DICE_SETTLE, DICE_SETTLE + 0.075f })
		{
			mix.Knock(at, at > DICE_SETTLE ? 1250.0f : 1050.0f, 0.9f, 0.018f);
			mix.Tone({ at, 190.0f, 0.5f, 0.03f }, PLAIN);	// the table
		}
		return mix.Finish(0.35f);

	case SoundId::STEP:
		mix.Knock(0.0f, 430.0f, 0.7f, 0.016f);
		mix.Tone({ 0.0f, 210.0f, 0.4f, 0.02f }, PLAIN);
		return mix.Finish(0.2f);

	case SoundId::MONEY_IN:
		mix.Tone({ 0.00f, 1046.5f, 0.6f, 0.07f }, COIN);
		mix.Tone({ 0.06f, 1318.5f, 0.7f, 0.07f }, COIN);
		mix.Tone({ 0.12f, 1568.0f, 0.8f, 0.09f }, COIN);
		mix.Tone({ 0.18f, 2093.0f, 0.9f, 0.16f }, COIN);
		return mix.Finish(0.45f);

	case SoundId::MONEY_OUT:
		mix.Tone({ 0.00f, 587.3f, 0.8f, 0.08f }, MALLET);
		mix.Tone({ 0.10f, 466.2f, 0.8f, 0.08f }, MALLET);
		mix.Tone({ 0.20f, 349.2f, 0.9f, 0.14f }, MALLET);
		return mix.Finish(0.45f);

	case SoundId::PURCHASE:
		// "Cha": the keys and the drawer. "Ching": the bell.
		mix.Knock(0.0f, 900.0f, 0.5f, 0.012f);
		mix.Knock(0.045f, 700.0f, 0.5f, 0.015f);
		mix.Noise(0.05f, 0.11f, 0.7f, 0.08f, 1800.0f, 3800.0f, 1.0f, 0.02f);
		mix.Tone({ 0.15f, 2093.0f, 0.6f, 0.30f }, COIN);
		mix.Tone({ 0.15f, 2637.0f, 0.5f, 0.35f }, COIN);
		mix.Tone({ 0.15f, 160.0f, 0.5f, 0.04f }, PLAIN);
		return mix.Finish(0.55f);

	case SoundId::CARD:
		mix.Noise(0.0f, 0.11f, 0.7f, 0.2f, 1200.0f, 5500.0f, 1.2f, 0.06f);
		mix.Noise(0.11f, 0.05f, 1.0f, 0.01f, 3200.0f, 2200.0f, 0.8f);
		mix.Tone({ 0.11f, 320.0f, 0.2f, 0.015f }, WOOD);
		return mix.Finish(0.45f);

	case SoundId::HOUSE:
		HammerTap(mix, 0.0f, 0.7f);
		HammerTap(mix, 0.16f, 0.8f);
		HammerTap(mix, 0.32f, 1.0f);
		return mix.Finish(0.5f);

	case SoundId::HOTEL:
		for (int i = 0; i < 4; ++i)
			HammerTap(mix, i * 0.12f, 0.6f + 0.05f * i);
		mix.Tone({ 0.56f, 130.0f, 1.6f, 0.16f, 0.002f, 0.6f, 55.0f }, PLAIN);
		mix.Noise(0.56f, 0.3f, 0.9f, 0.07f, 500.0f, 200.0f, 0.7f);
		mix.Knock(0.56f, 260.0f, 0.8f, 0.05f);
		return mix.Finish(0.65f);

	case SoundId::JAIL:
		// The door slides, slams, and the lock drops.
		mix.Noise(0.0f, 0.22f, 0.35f, 0.5f, 700.0f, 1500.0f, 3.0f, 0.12f);
		mix.Tone({ 0.22f, 110.0f, 1.2f, 0.12f, 0.001f, 0.5f, 48.0f }, PLAIN);
		mix.Tone({ 0.22f, 187.0f, 0.5f, 0.35f, 0.001f }, IRON);
		mix.Tone({ 0.22f, 433.0f, 0.3f, 0.22f, 0.001f }, IRON);
		mix.Noise(0.22f, 0.15f, 1.0f, 0.03f, 1600.0f, 500.0f, 0.6f);
		mix.Tone({ 0.46f, 1240.0f, 0.3f, 0.035f, 0.0005f }, IRON);
		mix.Echo(0.11f, 0.3f, 3);
		return mix.Finish(0.7f);

	case SoundId::BID:
		mix.Knock(0.0f, 1150.0f, 0.8f, 0.018f);
		return mix.Finish(0.4f);

	case SoundId::TIME_TICK:
		mix.Knock(0.0f, 2300.0f, 0.8f, 0.008f);
		return mix.Finish(0.35f);

	case SoundId::GAVEL:
		for (float at : { 0.0f, 0.2f })
		{
			mix.Knock(at, 340.0f, 1.0f, 0.045f);
			mix.Tone({ at, 120.0f, 0.7f, 0.05f }, PLAIN);
		}
		mix.Echo(0.07f, 0.28f, 3);
		return mix.Finish(0.65f);

	case SoundId::MY_TURN:
		mix.Tone({ 0.00f, 784.0f, 0.8f, 0.10f, 0.004f }, BELL);
		mix.Tone({ 0.15f, 1046.5f, 0.9f, 0.14f, 0.004f }, BELL);
		return mix.Finish(0.5f);

	case SoundId::TRADE:
		mix.Tone({ 0.00f, 659.3f, 0.8f, 0.12f }, MALLET);
		mix.Tone({ 0.11f, 880.0f, 0.8f, 0.12f }, MALLET);
		mix.Tone({ 0.22f, 659.3f, 0.8f, 0.12f }, MALLET);
		mix.Tone({ 0.33f, 987.8f, 0.9f, 0.25f }, MALLET);
		return mix.Finish(0.5f);

	case SoundId::CHAT:
		mix.Tone({ 0.0f, 420.0f, 0.8f, 0.05f, 0.003f, 0.09f, 950.0f }, PLAIN);
		return mix.Finish(0.35f);

	case SoundId::BANKRUPT:
		mix.Tone({ 0.00f, 293.7f, 0.8f, 0.8f, 0.03f, 0.26f }, BRASS);
		mix.Tone({ 0.28f, 277.2f, 0.8f, 0.8f, 0.03f, 0.26f }, BRASS);
		mix.Tone({ 0.56f, 261.6f, 0.8f, 0.8f, 0.03f, 0.26f }, BRASS);
		mix.Tone({ 0.84f, 246.9f, 0.9f, 0.7f, 0.03f, 1.0f, 233.1f, 0.02f }, BRASS);
		return mix.Finish(0.35f);

	case SoundId::WIN:
		mix.Tone({ 0.00f, 392.0f, 0.7f, 0.8f, 0.015f, 0.12f }, BRASS);
		mix.Tone({ 0.13f, 523.3f, 0.7f, 0.8f, 0.015f, 0.12f }, BRASS);
		mix.Tone({ 0.26f, 659.3f, 0.7f, 0.8f, 0.015f, 0.12f }, BRASS);
		mix.Tone({ 0.39f, 784.0f, 0.8f, 0.8f, 0.015f, 0.28f }, BRASS);
		mix.Tone({ 0.68f, 659.3f, 0.7f, 0.8f, 0.015f, 0.12f }, BRASS);
		for (float pitch : { 392.0f, 523.3f, 659.3f, 784.0f, 1046.5f })
			mix.Tone({ 0.82f, pitch, 0.45f, 0.9f, 0.015f, 1.4f }, BRASS);
		mix.Tone({ 0.82f, 2093.0f, 0.25f, 0.5f }, BELL);
		mix.Echo(0.09f, 0.2f, 2);
		return mix.Finish(0.65f);

	default:
		return {};
	}
}

const char* SoundName(SoundId id)
{
	static const char* names[] = { "Dice", "Step", "MoneyIn", "MoneyOut", "Purchase", "Card", "House", "Hotel", "Jail",
		"Bid", "TimeTick", "Gavel", "MyTurn", "Trade", "Chat", "Bankrupt", "Win" };
	static_assert(sizeof(names) / sizeof(names[0]) == static_cast<size_t>(SoundId::COUNT), "one name per sound");
	return id < SoundId::COUNT ? names[static_cast<size_t>(id)] : "?";
}

// Where the volume is kept: the percentage, then "muted" if it is. Relative to the working directory.
#define SOUND_FILE "Sound.txt"

namespace
{
	constexpr int VOICES			= 24;		// sounds at once; more than this are dropped
	constexpr double SAME_MOMENT	= 0.04;		// the same sound twice within this long plays once
	constexpr double RETRY_TIME		= 10.0;
	constexpr double SAVE_DELAY		= 1.0;
}

struct SoundPlayer::Device : IXAudio2EngineCallback
{
	IXAudio2* engine = nullptr;
	IXAudio2MasteringVoice* master = nullptr;
	IXAudio2SourceVoice* voices[VOICES] = {};
	std::atomic<bool> lost{ false };	// set on XAudio2's own thread

	~Device()
	{
		if (nullptr != engine)
			engine->StopEngine();
		for (IXAudio2SourceVoice* v : voices)
		{
			if (nullptr != v)
				v->DestroyVoice();
		}
		if (nullptr != master)
			master->DestroyVoice();
		if (nullptr != engine)
			engine->Release();
	}

	void STDMETHODCALLTYPE OnProcessingPassStart() override {}
	void STDMETHODCALLTYPE OnProcessingPassEnd() override {}
	void STDMETHODCALLTYPE OnCriticalError(HRESULT) override { lost = true; }
};

SoundPlayer::SoundPlayer()
{
	std::fill(std::begin(lastStart), std::end(lastStart), -1.0);
}

SoundPlayer::~SoundPlayer()
{
	Shutdown();
}

void SoundPlayer::Init()
{
	for (size_t i = 0; i < static_cast<size_t>(SoundId::COUNT); ++i)
		samples[i] = MakeSound(static_cast<SoundId>(i));

	if (char* text = ReadTextFile(SOUND_FILE))
	{
		volume = std::clamp(atoi(text), 0, 100);
		muted = (nullptr != strstr(text, "muted"));
		delete[] text;
	}

	if (!OpenDevice())
		FileLog(lWARN, "No sound device could be opened, so the game is silent for now.");
}

void SoundPlayer::Shutdown()
{
	if (unsaved)
		Save();
	delete device;
	device = nullptr;
	pending.clear();
}

bool SoundPlayer::OpenDevice()
{
	retryAt = now + RETRY_TIME;
	Device* d = new Device();
	HRESULT hr = XAudio2Create(&d->engine);
	if (SUCCEEDED(hr))
		hr = d->engine->RegisterForCallbacks(d);
	if (SUCCEEDED(hr))
		hr = d->engine->CreateMasteringVoice(&d->master);

	WAVEFORMATEX format = {};
	format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
	format.nChannels = 1;
	format.nSamplesPerSec = SOUND_RATE;
	format.wBitsPerSample = 32;
	format.nBlockAlign = sizeof(float);
	format.nAvgBytesPerSec = SOUND_RATE * sizeof(float);
	for (int i = 0; i < VOICES && SUCCEEDED(hr); ++i)
		hr = d->engine->CreateSourceVoice(&d->voices[i], &format);
	if (FAILED(hr))
	{
		delete d;
		return false;
	}
	device = d;
	ApplyVolume();
	return true;
}

void SoundPlayer::Play(SoundId id, float level, double at)
{
	at = std::max(at, now);
	if (std::fabs(at - lastStart[static_cast<size_t>(id)]) < SAME_MOMENT)
		return;
	for (Pending& p : pending)
	{
		if (p.id == id && std::fabs(p.at - at) < SAME_MOMENT)
		{
			p.level = std::max(p.level, level);
			return;
		}
	}
	pending.push_back({ id, level, at });
}

void SoundPlayer::Update(double time)
{
	now = time;
	if (nullptr != device && device->lost)
	{
		FileLog(lWARN, "The sound device was lost.");
		delete device;
		device = nullptr;
		retryAt = now + 1.0;
	}
	if (nullptr == device && now >= retryAt && OpenDevice())
		FileLog(lINFO, "Opened a sound device.");
	if (unsaved && now >= saveAt)
		Save();

	for (size_t i = 0; i < pending.size();)
	{
		if (pending[i].at > now)
		{
			++i;
			continue;
		}
		Start(pending[i]);
		pending.erase(pending.begin() + i);
	}
}

void SoundPlayer::Start(const Pending& p)
{
	const size_t index = static_cast<size_t>(p.id);
	lastStart[index] = p.at;
	if (nullptr == device || muted)
		return;
	for (IXAudio2SourceVoice* v : device->voices)
	{
		XAUDIO2_VOICE_STATE state;
		v->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
		if (0 != state.BuffersQueued)
			continue;

		XAUDIO2_BUFFER buffer = {};
		buffer.Flags = XAUDIO2_END_OF_STREAM;
		buffer.AudioBytes = static_cast<UINT32>(samples[index].size() * sizeof(float));
		buffer.pAudioData = reinterpret_cast<const BYTE*>(samples[index].data());
		// Each step is a little higher or lower than the last, so a long move doesn't sound like a machine.
		v->SetFrequencyRatio(SoundId::STEP == p.id ? 0.94f + 0.12f * static_cast<float>(rand()) / RAND_MAX : 1.0f);
		v->SetVolume(p.level);
		if (SUCCEEDED(v->SubmitSourceBuffer(&buffer)))
			v->Start();
		return;
	}
}

void SoundPlayer::ToggleMute()
{
	muted = !muted;
	unsaved = true;
	saveAt = now + SAVE_DELAY;
	ApplyVolume();
}

void SoundPlayer::ChangeVolume(int percent)
{
	volume = std::clamp(volume + percent, 0, 100);
	if (percent > 0)
		muted = false;
	unsaved = true;
	saveAt = now + SAVE_DELAY;
	ApplyVolume();
}

void SoundPlayer::ApplyVolume()
{
	// Squared, because that's closer to how loud each step sounds.
	const float v = volume / 100.0f;
	if (nullptr != device)
		device->master->SetVolume(muted ? 0.0f : v * v);
}

void SoundPlayer::Save()
{
	unsaved = false;
	const std::string text = std::to_string(volume) + (muted ? " muted" : "");
	if (!WriteTextFile(SOUND_FILE, text.c_str(), static_cast<uint32_t>(text.size())))
		FileLog(lWARN, "Couldn't save the volume to %s.", SOUND_FILE);
}