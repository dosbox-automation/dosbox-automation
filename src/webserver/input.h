// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//

#ifndef DOSBOX_WEBSERVER_INPUT_H
#define DOSBOX_WEBSERVER_INPUT_H

#include "bridge.h"
#include "http/http.h"

#include <string>
#include <string_view>
#include <vector>

namespace Webserver {

struct InputEvent {
	double t_ms    = 0;
	uint64_t frame = 0;
	enum class Type {
		Key,
		MouseMove,
		MouseButton,
		MouseWheel,
		Delay
	} type = Type::Key;

	// Key params
	int key      = 0;
	bool pressed = false;

	// Mouse move params
	float x_rel = 0, y_rel = 0;
	float x_abs = 0, y_abs = 0;

	// Mouse button params
	std::string button = {};

	// Mouse wheel params
	float wheel_delta = 0;
};

class InputSequenceCommand : public Command {
public:
	InputSequenceCommand(std::vector<InputEvent> events, bool has_frame_data);
	void Execute() override;
	static void Post(const httplib::Request& req, httplib::Response& res);

private:
	void ExecuteFrameBased();
	void ExecutePicBased();

	std::vector<InputEvent> events = {};
	bool has_frame_data            = false;
};

// Expand text into timed key press/release events on the US layout,
// paced at `cps` characters per second. Shifted characters wrap the
// base key in a shift down/up pair. Exposed for testing.
std::vector<InputEvent> ExpandTextToEvents(std::string_view text, double cps);

class InputTypeCommand : public Command {
public:
	InputTypeCommand(std::vector<InputEvent> events)
	        : events(std::move(events))
	{}
	void Execute() override;
	static void Post(const httplib::Request& req, httplib::Response& res);

private:
	std::vector<InputEvent> events = {};
};

class StartRecordingCommand : public Command {
public:
	void Execute() override;
};

namespace InputRecording {
void StartOnEmulationThread();
void Pause();
bool Stop(std::vector<InputEvent>& out_events);
bool IsRecording();
bool IsPaused();
size_t EventCount();
double DurationMs();

void OnKeyEvent(int key, bool pressed);
void OnMouseMove(float x_rel, float y_rel, float x_abs, float y_abs);
void OnMouseButton(const std::string& button, bool pressed);
void OnMouseWheel(float delta);

void InstallHooks();
} // namespace InputRecording

struct RecordingHandlers {
	static void PostStart(const httplib::Request&, httplib::Response& res);
	static void PostPause(const httplib::Request&, httplib::Response& res);
	static void PostStop(const httplib::Request&, httplib::Response& res);
	static void GetStatus(const httplib::Request&, httplib::Response& res);
};

void ReplayDispatchFrame(uint64_t current_frame);

} // namespace Webserver

#endif // DOSBOX_WEBSERVER_INPUT_H
