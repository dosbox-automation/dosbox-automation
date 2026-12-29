// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//

#include "lua/lua_api.h"

#include "lua/lua_coroutine.h"
#include "lua/lua_debug_log.h"
#include "lua/text_input.h"

#include "audio/mixer.h"
#include "capture/capture.h"
#include "gui/osd/osd.h"

#include "dos/drive_swap.h"
#include "dos/programs/mount_policy.h"
#include "hardware/input/keyboard.h"
#include "hardware/guest_memory.h"
#include "hardware/input/mouse.h"
#include "hardware/memory.h"
#include "augra/log.h"
#include "ints/int10.h"
#include "misc/logging.h"
#include "utils/string_utils.h"

extern "C" {
#include <lauxlib.h>
#include <lua.h>
}

#include <algorithm>
#include <array>
#include <cassert>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Lua {

static constexpr const char* CoroutineKey = "LuaCoroutine";
static constexpr const char* DebugLogKey  = "LuaDebugLog";

static LuaCoroutine* GetCoroutine(lua_State* L)
{
	lua_getfield(L, LUA_REGISTRYINDEX, CoroutineKey);
	auto* co = static_cast<LuaCoroutine*>(lua_touserdata(L, -1));
	lua_pop(L, 1);
	return co;
}

static DebugLog* GetDebugLog(lua_State* L)
{
	lua_getfield(L, LUA_REGISTRYINDEX, DebugLogKey);
	auto* dl = static_cast<DebugLog*>(lua_touserdata(L, -1));
	lua_pop(L, 1);
	return dl;
}

static uint64_t CurrentFrame(lua_State* L)
{
	auto* co = GetCoroutine(L);
	return co ? co->CurrentFrame() : 0;
}

// -- Key name map (shared with webserver/input.cpp) --

static const std::unordered_map<std::string, KBD_KEYS> key_name_map = {
        {           "KBD_1",            KBD_1},
        {           "KBD_2",            KBD_2},
        {           "KBD_3",            KBD_3},
        {           "KBD_4",            KBD_4},
        {           "KBD_5",            KBD_5},
        {           "KBD_6",            KBD_6},
        {           "KBD_7",            KBD_7},
        {           "KBD_8",            KBD_8},
        {           "KBD_9",            KBD_9},
        {           "KBD_0",            KBD_0},
        {           "KBD_q",            KBD_q},
        {           "KBD_w",            KBD_w},
        {           "KBD_e",            KBD_e},
        {           "KBD_r",            KBD_r},
        {           "KBD_t",            KBD_t},
        {           "KBD_y",            KBD_y},
        {           "KBD_u",            KBD_u},
        {           "KBD_i",            KBD_i},
        {           "KBD_o",            KBD_o},
        {           "KBD_p",            KBD_p},
        {           "KBD_a",            KBD_a},
        {           "KBD_s",            KBD_s},
        {           "KBD_d",            KBD_d},
        {           "KBD_f",            KBD_f},
        {           "KBD_g",            KBD_g},
        {           "KBD_h",            KBD_h},
        {           "KBD_j",            KBD_j},
        {           "KBD_k",            KBD_k},
        {           "KBD_l",            KBD_l},
        {           "KBD_z",            KBD_z},
        {           "KBD_x",            KBD_x},
        {           "KBD_c",            KBD_c},
        {           "KBD_v",            KBD_v},
        {           "KBD_b",            KBD_b},
        {           "KBD_n",            KBD_n},
        {           "KBD_m",            KBD_m},
        {          "KBD_f1",           KBD_f1},
        {          "KBD_f2",           KBD_f2},
        {          "KBD_f3",           KBD_f3},
        {          "KBD_f4",           KBD_f4},
        {          "KBD_f5",           KBD_f5},
        {          "KBD_f6",           KBD_f6},
        {          "KBD_f7",           KBD_f7},
        {          "KBD_f8",           KBD_f8},
        {          "KBD_f9",           KBD_f9},
        {         "KBD_f10",          KBD_f10},
        {         "KBD_f11",          KBD_f11},
        {         "KBD_f12",          KBD_f12},
        {         "KBD_esc",          KBD_esc},
        {         "KBD_tab",          KBD_tab},
        {   "KBD_backspace",    KBD_backspace},
        {       "KBD_enter",        KBD_enter},
        {       "KBD_space",        KBD_space},
        {     "KBD_leftalt",      KBD_leftalt},
        {    "KBD_rightalt",     KBD_rightalt},
        {    "KBD_leftctrl",     KBD_leftctrl},
        {   "KBD_rightctrl",    KBD_rightctrl},
        {     "KBD_leftgui",      KBD_leftgui},
        {    "KBD_rightgui",     KBD_rightgui},
        {   "KBD_leftshift",    KBD_leftshift},
        {  "KBD_rightshift",   KBD_rightshift},
        {    "KBD_capslock",     KBD_capslock},
        {  "KBD_scrolllock",   KBD_scrolllock},
        {     "KBD_numlock",      KBD_numlock},
        {       "KBD_grave",        KBD_grave},
        {       "KBD_minus",        KBD_minus},
        {      "KBD_equals",       KBD_equals},
        {   "KBD_backslash",    KBD_backslash},
        { "KBD_leftbracket",  KBD_leftbracket},
        {"KBD_rightbracket", KBD_rightbracket},
        {   "KBD_semicolon",    KBD_semicolon},
        {       "KBD_quote",        KBD_quote},
        {      "KBD_oem102",       KBD_oem102},
        {      "KBD_period",       KBD_period},
        {       "KBD_comma",        KBD_comma},
        {       "KBD_slash",        KBD_slash},
        {       "KBD_abnt1",        KBD_abnt1},
        { "KBD_printscreen",  KBD_printscreen},
        {       "KBD_pause",        KBD_pause},
        {      "KBD_insert",       KBD_insert},
        {        "KBD_home",         KBD_home},
        {      "KBD_pageup",       KBD_pageup},
        {      "KBD_delete",       KBD_delete},
        {         "KBD_end",          KBD_end},
        {    "KBD_pagedown",     KBD_pagedown},
        {        "KBD_left",         KBD_left},
        {          "KBD_up",           KBD_up},
        {        "KBD_down",         KBD_down},
        {       "KBD_right",        KBD_right},
        {         "KBD_kp1",          KBD_kp1},
        {         "KBD_kp2",          KBD_kp2},
        {         "KBD_kp3",          KBD_kp3},
        {         "KBD_kp4",          KBD_kp4},
        {         "KBD_kp5",          KBD_kp5},
        {         "KBD_kp6",          KBD_kp6},
        {         "KBD_kp7",          KBD_kp7},
        {         "KBD_kp8",          KBD_kp8},
        {         "KBD_kp9",          KBD_kp9},
        {         "KBD_kp0",          KBD_kp0},
        {    "KBD_kpdivide",     KBD_kpdivide},
        {  "KBD_kpmultiply",   KBD_kpmultiply},
        {     "KBD_kpminus",      KBD_kpminus},
        {      "KBD_kpplus",       KBD_kpplus},
        {     "KBD_kpenter",      KBD_kpenter},
        {    "KBD_kpperiod",     KBD_kpperiod},
};

static const std::unordered_map<std::string, MouseButtonId> button_name_map = {
        {  "left",   MouseButtonId::Left},
        { "right",  MouseButtonId::Right},
        {"middle", MouseButtonId::Middle},
};

// ================================================================
// Input functions
// ================================================================

// dosbox.key(name, pressed)
static int LuaKey(lua_State* L)
{
	const char* name = luaL_checkstring(L, 1);
	luaL_checktype(L, 2, LUA_TBOOLEAN);
	const bool pressed = lua_toboolean(L, 2);

	auto it = key_name_map.find(name);
	if (it == key_name_map.end()) {
		return luaL_error(L, "unknown key name: %s", name);
	}

	if (pressed) {
		OSD_ShowCommand(std::string("key: ") + name, CurrentFrame(L));
	}

	KEYBOARD_AddKey(it->second, pressed);

	auto* dl = GetDebugLog(L);
	if (dl && dl->IsOpen()) {
		dl->Trace(CurrentFrame(L),
		          "dosbox.key(%s, %s)",
		          name,
		          pressed ? "true" : "false");
	}

	return 0;
}

// dosbox.type(text)
// Async: queues paced keystrokes and yields. Keys drain across frames,
// gated on i8042 buffer headroom. Call wait_for_text after.
static int LuaType(lua_State* L)
{
	const char* text = luaL_checkstring(L, 1);

	OSD_ShowCommand(std::string("type: ") + text, CurrentFrame(L));

	auto* dl = GetDebugLog(L);
	if (dl && dl->IsOpen()) {
		dl->Trace(CurrentFrame(L), "dosbox.type(\"%s\")", text);
	}

	auto* co = GetCoroutine(L);
	if (!co) {
		return luaL_error(L, "type: no coroutine context");
	}

	auto strokes = Lua::TextToStrokes(text);

	// Nothing mappable to send: return without yielding so an empty or
	// all-unsupported string is a no-op rather than a stalled wait.
	if (strokes.empty()) {
		return 0;
	}

	co->QueueTypeInput(std::move(strokes));
	return lua_yield(L, 0);
}

// dosbox.mouse_move(dx, dy)
static int LuaMouseMove(lua_State* L)
{
	const auto dx = static_cast<float>(luaL_checknumber(L, 1));
	const auto dy = static_cast<float>(luaL_checknumber(L, 2));

	MOUSE_InjectMoved(dx, dy);

	auto* dl = GetDebugLog(L);
	if (dl && dl->IsOpen()) {
		dl->Trace(CurrentFrame(L),
		          "dosbox.mouse_move(%.1f, %.1f)",
		          static_cast<double>(dx),
		          static_cast<double>(dy));
	}

	return 0;
}

// dosbox.mouse_click(button)
static int LuaMouseClick(lua_State* L)
{
	const char* name = luaL_checkstring(L, 1);

	auto it = button_name_map.find(name);
	if (it == button_name_map.end()) {
		return luaL_error(L, "unknown mouse button: %s", name);
	}

	MOUSE_InjectButton(it->second, true);
	MOUSE_InjectButton(it->second, false);

	auto* dl = GetDebugLog(L);
	if (dl && dl->IsOpen()) {
		dl->Trace(CurrentFrame(L), "dosbox.mouse_click(%s)", name);
	}

	return 0;
}

// ================================================================
// Memory functions
// ================================================================

static uint32_t ResolveAddress(lua_State* L, int seg_idx, int off_idx)
{
	const auto seg = static_cast<uint16_t>(luaL_checkinteger(L, seg_idx));
	const auto off = static_cast<uint16_t>(luaL_checkinteger(L, off_idx));
	return PhysicalMake(seg, off);
}

// lua_pushfstring knows no %x, and luaL_error leaves by longjmp past C++
// destructors: the hex text lives on the Lua stack, not in a local.
static const char* PushHex(lua_State* L, const PhysPt address)
{
	const auto hex = format_str("0x%x", address);
	return lua_pushlstring(L, hex.data(), hex.size());
}

static int RaiseNotMapped(lua_State* L, const PhysPt address)
{
	return luaL_error(L,
	                  "guest page tables do not map address %s",
	                  PushHex(L, address));
}

static void CheckMemBound(lua_State* L, const uint32_t addr, const size_t len)
{
	const uint64_t end = static_cast<uint64_t>(addr) + len;
	if (end > GuestMemory::AddressLimit()) {
		luaL_error(L,
		           "memory access out of range: %s + %d",
		           PushHex(L, addr),
		           static_cast<int>(len));
	}
}

// Reads into a Lua-owned buffer: an error leaves by longjmp, and nothing of
// ours is left to destroy.
static void PushGuestBytes(lua_State* L, const uint32_t addr, const size_t len)
{
	luaL_Buffer buffer = {};
	auto* bytes = reinterpret_cast<uint8_t*>(luaL_buffinitsize(L, &buffer, len));
	if (const auto read = GuestMemory::Read(addr, {bytes, len}); !read) {
		RaiseNotMapped(L, read.error());
	}
	luaL_pushresultsize(&buffer, len);
}

static uint32_t ReadGuestLittleEndian(lua_State* L, const uint32_t addr,
                                      const size_t len)
{
	std::array<uint8_t, 2> bytes = {};
	assert(len <= bytes.size());
	if (const auto read = GuestMemory::Read(addr, {bytes.data(), len}); !read) {
		RaiseNotMapped(L, read.error());
	}
	return bytes[0] | (len > 1 ? static_cast<uint32_t>(bytes[1]) << 8 : 0u);
}

// dosbox.mem_read(seg, off, len) -> string
static int LuaMemRead(lua_State* L)
{
	const auto addr = ResolveAddress(L, 1, 2);
	const auto len  = static_cast<size_t>(luaL_checkinteger(L, 3));

	if (len == 0 || len > 1024 * 1024) {
		return luaL_error(L, "mem_read: length must be 1..1048576");
	}

	CheckMemBound(L, addr, len);
	PushGuestBytes(L, addr, len);

	auto* dl = GetDebugLog(L);
	if (dl && dl->IsOpen()) {
		dl->Trace(CurrentFrame(L),
		          "dosbox.mem_read(0x%04x, 0x%04x, %d)",
		          static_cast<int>(lua_tointeger(L, 1)),
		          static_cast<int>(lua_tointeger(L, 2)),
		          static_cast<int>(len));
	}

	return 1;
}

// dosbox.mem_write(seg, off, data)
static int LuaMemWrite(lua_State* L)
{
	const auto addr  = ResolveAddress(L, 1, 2);
	size_t len       = 0;
	const char* data = luaL_checklstring(L, 3, &len);

	if (len == 0 || len > 1024 * 1024) {
		return luaL_error(L, "mem_write: data must be 1..1048576 bytes");
	}

	CheckMemBound(L, addr, len);
	const auto bytes = std::span(reinterpret_cast<const uint8_t*>(data), len);
	if (const auto written = GuestMemory::Write(addr, bytes); !written) {
		return RaiseNotMapped(L, written.error());
	}

	auto* dl = GetDebugLog(L);
	if (dl && dl->IsOpen()) {
		dl->Trace(CurrentFrame(L),
		          "dosbox.mem_write(0x%04x, 0x%04x, %d bytes)",
		          static_cast<int>(lua_tointeger(L, 1)),
		          static_cast<int>(lua_tointeger(L, 2)),
		          static_cast<int>(len));
	}

	return 0;
}

// dosbox.mem_read_byte(seg, off) -> integer
static int LuaMemReadByte(lua_State* L)
{
	const auto addr = ResolveAddress(L, 1, 2);
	CheckMemBound(L, addr, 1);
	lua_pushinteger(L, ReadGuestLittleEndian(L, addr, 1));
	return 1;
}

// dosbox.mem_read_word(seg, off) -> integer
static int LuaMemReadWord(lua_State* L)
{
	const auto addr = ResolveAddress(L, 1, 2);
	CheckMemBound(L, addr, 2);
	lua_pushinteger(L, ReadGuestLittleEndian(L, addr, 2));
	return 1;
}

// ================================================================
// Screen reading
// ================================================================

static bool IsTextMode()
{
	return INT10_IsTextMode(*CurMode);
}

Expected<std::string, PhysPt> ReadScreenText()
{
	if (!IsTextMode()) {
		return {};
	}

	constexpr PhysPt BiosDataArea  = BIOSMEM_SEG << 4;
	std::array<uint8_t, 0x100> bda = {};
	if (const auto read = GuestMemory::Read(BiosDataArea, bda); !read) {
		return MakeUnexpected(read.error());
	}
	const auto bda_word = [&](const size_t offset) {
		return bda[offset] | (bda[offset + 1] << 8);
	};

	// Live BIOS data area, not mode-table defaults: the guest can flip
	// display page or change column count at runtime.
	// Mirrors ReadCharAttr M_TEXT case (src/ints/int10_char.cpp).
	const int cols = bda_word(BIOSMEM_NB_COLS);
	const int rows = CurMode->theight;
	if (cols <= 0 || rows <= 0) {
		return {};
	}

	const uint8_t page = bda[BIOSMEM_CURRENT_PAGE];
	const auto page_size = static_cast<uint32_t>(bda_word(BIOSMEM_PAGE_SIZE));
	const PhysPt page_base = CurMode->pstart +
	                         static_cast<uint32_t>(page) * page_size;

	const auto cells = static_cast<size_t>(rows) * static_cast<size_t>(cols) * 2;
	std::vector<uint8_t> buffer(cells);
	if (const auto read = GuestMemory::Read(page_base, buffer); !read) {
		return MakeUnexpected(read.error());
	}

	std::string result;
	result.reserve(static_cast<size_t>((cols + 1) * rows));

	for (int row = 0; row < rows; ++row) {
		for (int col = 0; col < cols; ++col) {
			const auto cell = static_cast<size_t>(row * cols + col) * 2;
			result += static_cast<char>(buffer[cell]);
		}
		result += '\n';
	}

	return result;
}

// dosbox.screen_text() -> string
static int LuaScreenText(lua_State* L)
{
	PhysPt not_mapped_at = 0;
	{
		const auto text = ReadScreenText();
		if (text) {
			lua_pushlstring(L, text->data(), text->size());

			auto* dl = GetDebugLog(L);
			if (dl && dl->IsOpen()) {
				dl->Trace(CurrentFrame(L),
				          "dosbox.screen_text() -> %d bytes",
				          static_cast<int>(text->size()));
			}
			return 1;
		}
		not_mapped_at = text.error();
	}
	return RaiseNotMapped(L, not_mapped_at);
}

bool MatchSubstring(const std::string& haystack, const std::string& needle,
                    bool ignorecase)
{
	if (ignorecase) {
		auto lower_haystack = haystack;
		auto lower_needle   = needle;
		std::transform(lower_haystack.begin(),
		               lower_haystack.end(),
		               lower_haystack.begin(),
		               [](unsigned char c) {
			               return static_cast<char>(std::tolower(c));
		               });
		std::transform(lower_needle.begin(),
		               lower_needle.end(),
		               lower_needle.begin(),
		               [](unsigned char c) {
			               return static_cast<char>(std::tolower(c));
		               });
		return lower_haystack.find(lower_needle) != std::string::npos;
	}
	return haystack.find(needle) != std::string::npos;
}

// dosbox.screen_match(pattern [, {ignorecase=true}]) -> bool
static int LuaScreenMatch(lua_State* L)
{
	const char* pattern = luaL_checkstring(L, 1);
	bool ignorecase     = false;

	if (lua_istable(L, 2)) {
		lua_getfield(L, 2, "ignorecase");
		if (lua_isboolean(L, -1)) {
			ignorecase = lua_toboolean(L, -1);
		}
		lua_pop(L, 1);
	}

	bool match                          = false;
	std::optional<PhysPt> not_mapped_at = {};
	{
		const auto text = ReadScreenText();
		if (!text) {
			not_mapped_at = text.error();
		} else {
			match = MatchSubstring(*text, pattern, ignorecase);
		}
	}
	if (not_mapped_at) {
		return RaiseNotMapped(L, *not_mapped_at);
	}
	lua_pushboolean(L, match);

	auto* dl = GetDebugLog(L);
	if (dl && dl->IsOpen()) {
		dl->Trace(CurrentFrame(L),
		          "dosbox.screen_match('%s'%s) -> %s",
		          pattern,
		          ignorecase ? ", ignorecase" : "",
		          match ? "true" : "false");
	}

	return 1;
}

// dosbox.is_text_mode() -> bool
static int LuaIsTextMode(lua_State* L)
{
	const bool text_mode = IsTextMode();
	lua_pushboolean(L, text_mode);

	auto* dl = GetDebugLog(L);
	if (dl && dl->IsOpen()) {
		dl->Trace(CurrentFrame(L),
		          "dosbox.is_text_mode() -> %s",
		          text_mode ? "true" : "false");
	}

	return 1;
}

// dosbox.wait_for_text(pattern, timeout [, {ignorecase=true}])
// Yields until pattern appears or timeout (in frames) expires.
// Returns true if found, false on timeout.
static int LuaWaitForText(lua_State* L)
{
	const char* pattern = luaL_checkstring(L, 1);
	const auto timeout  = static_cast<int64_t>(luaL_checkinteger(L, 2));
	bool ignorecase     = false;

	// Persistent overlay - stays until the wait resolves (cleared in
	// CheckWaitForText) rather than expiring after 90 frames.
	{
		OSD::TextOverlay overlay;
		overlay.text     = std::string("wait: ") + pattern;
		overlay.color    = OSD::ColorGreen();
		overlay.position = OSD::Position::TopLeft;
		overlay.size     = OSD::FontSize::Medium;
		overlay.tag      = "lua-cmd";
		OSD::OsdManager::Instance().ShowText(std::move(overlay));
	}

	if (timeout < 0) {
		return luaL_error(L, "wait_for_text: timeout must be non-negative");
	}

	if (lua_istable(L, 3)) {
		lua_getfield(L, 3, "ignorecase");
		if (lua_isboolean(L, -1)) {
			ignorecase = lua_toboolean(L, -1);
		}
		lua_pop(L, 1);
	}

	auto* dl = GetDebugLog(L);
	if (dl && dl->IsOpen()) {
		dl->Trace(CurrentFrame(L),
		          "dosbox.wait_for_text('%s', %lld%s)",
		          pattern,
		          static_cast<long long>(timeout),
		          ignorecase ? ", ignorecase" : "");
	}

	// Check immediately before yielding. Scope the screen-text buffer so it
	// is destroyed before the yield below: lua_yield leaves this frame by a
	// non-local exit (longjmp, since Lua is built as C). glibc longjmp
	// skips C++ destructors, so a live local here would leak; MSVC longjmp
	// unwinds but can double-free it. Keeping the yielding frame free of
	// live destructibles is correct on both (aug-zj8l).
	{
		const auto text = ReadScreenText().value_or(std::string{});
		if (MatchSubstring(text, pattern, ignorecase)) {
			OSD_ClearCommand();
			lua_pushboolean(L, true);

			if (dl && dl->IsOpen()) {
				dl->Trace(CurrentFrame(L),
				          "dosbox.wait_for_text -> true (immediate)");
			}

			return 1;
		}
	}

	// Store the wait parameters for the coroutine to poll.
	// We use upvalues on a continuation function.
	auto* co = GetCoroutine(L);
	if (!co) {
		return luaL_error(L, "wait_for_text: no coroutine context");
	}

	co->SetWaitForText(pattern,
	                   ignorecase,
	                   co->CurrentFrame() + static_cast<uint64_t>(timeout));

	return lua_yield(L, 0);
}

// ================================================================
// Drive management
// ================================================================

// dosbox.drive_swap(drive, image_path)
// Runs on the emulation thread, so the swap is complete when this call
// returns; no yield involved. Relative paths resolve against the conf
// anchor and the configured image roots.
static int LuaDriveSwap(lua_State* L)
{
	const char* drive = luaL_checkstring(L, 1);
	const char* image = luaL_checkstring(L, 2);

	if (drive[0] == '\0' || drive[1] != '\0' ||
	    !std::isalpha(static_cast<unsigned char>(drive[0]))) {
		return luaL_error(L, "drive_swap: drive must be a single letter");
	}

	OSD_ShowCommand(std::string("drive_swap: ") + image, CurrentFrame(L));

	auto* dl = GetDebugLog(L);
	if (dl && dl->IsOpen()) {
		dl->Trace(CurrentFrame(L), "dosbox.drive_swap(%s, \"%s\")", drive, image);
	}

	// lua_error leaves this frame by longjmp (aug-zj8l): copy the message
	// into Lua-managed memory and let the scope destroy the result before
	// raising, so no live destructible remains in the frame.
	{
		const auto result = DriveSwap::Swap(drive[0],
		                                    std::filesystem::path(image),
		                                    MountPolicy::IsLocked(),
		                                    MountPolicy::ConfAnchor(),
		                                    MountPolicy::AllowedImageRoots());
		if (result.ok) {
			return 0;
		}
		lua_pushfstring(L, "drive_swap: %s", result.error.c_str());
	}
	return lua_error(L);
}

// dosbox.mount_lock()
static int LuaMountLock(lua_State* L)
{
	MountPolicy::Lock();

	auto* dl = GetDebugLog(L);
	if (dl && dl->IsOpen()) {
		dl->Trace(CurrentFrame(L), "dosbox.mount_lock()");
	}

	return 0;
}

// ================================================================
// OSD
// ================================================================

static OSD::Color ParseColor(const char* name)
{
	if (!name) {
		return OSD::ColorWhite();
	}
	if (std::string(name) == "green") {
		return OSD::ColorGreen();
	}
	if (std::string(name) == "yellow") {
		return OSD::ColorYellow();
	}
	if (std::string(name) == "red") {
		return OSD::ColorRed();
	}
	if (std::string(name) == "cyan") {
		return OSD::ColorCyan();
	}
	if (std::string(name) == "white") {
		return OSD::ColorWhite();
	}
	return OSD::ColorWhite();
}

// dosbox.osd(text [, opts])
static int LuaOsd(lua_State* L)
{
	const char* text = luaL_checkstring(L, 1);

	OSD::TextOverlay overlay;
	overlay.text     = text;
	overlay.tag      = "lua-osd";
	overlay.position = OSD::Position::BottomCenter;

	if (lua_istable(L, 2)) {
		lua_getfield(L, 2, "color");
		if (lua_isstring(L, -1)) {
			overlay.color = ParseColor(lua_tostring(L, -1));
		}
		lua_pop(L, 1);

		lua_getfield(L, 2, "size");
		if (lua_isstring(L, -1)) {
			const std::string sz = lua_tostring(L, -1);
			if (sz == "small") {
				overlay.size = OSD::FontSize::Small;
			} else if (sz == "large") {
				overlay.size = OSD::FontSize::Large;
			}
		}
		lua_pop(L, 1);

		lua_getfield(L, 2, "x");
		if (lua_isinteger(L, -1)) {
			overlay.custom_x = static_cast<int>(lua_tointeger(L, -1));
			overlay.position = OSD::Position::Custom;
		}
		lua_pop(L, 1);

		lua_getfield(L, 2, "y");
		if (lua_isinteger(L, -1)) {
			overlay.custom_y = static_cast<int>(lua_tointeger(L, -1));
			overlay.position = OSD::Position::Custom;
		} else if (lua_isstring(L, -1)) {
			const std::string pos = lua_tostring(L, -1);
			if (pos == "bottom") {
				overlay.position = OSD::Position::BottomCenter;
			} else if (pos == "top") {
				overlay.position = OSD::Position::TopLeft;
			}
		}
		lua_pop(L, 1);

		lua_getfield(L, 2, "duration");
		if (lua_isinteger(L, -1)) {
			auto* co          = GetCoroutine(L);
			const auto frames = lua_tointeger(L, -1);
			if (co && frames > 0) {
				overlay.expire_frame = static_cast<int64_t>(
				        co->CurrentFrame() +
				        static_cast<uint64_t>(frames));
			}
		}
		lua_pop(L, 1);
	}

	OSD::OsdManager::Instance().ShowText(overlay);

	auto* dl = GetDebugLog(L);
	if (dl && dl->IsOpen()) {
		dl->Trace(CurrentFrame(L), "dosbox.osd(\"%s\")", text);
	}

	return 0;
}

// dosbox.osd_clear()
static int LuaOsdClear(lua_State* L)
{
	OSD::OsdManager::Instance().ClearByTag("lua-osd");

	auto* dl = GetDebugLog(L);
	if (dl && dl->IsOpen()) {
		dl->Trace(CurrentFrame(L), "dosbox.osd_clear()");
	}

	return 0;
}

// ================================================================
// Logging
// ================================================================

// dosbox.log(msg)
static int LuaLog(lua_State* L)
{
	const char* msg = luaL_checkstring(L, 1);
	augra::log_info("lua", "%s", msg);

	auto* dl = GetDebugLog(L);
	if (dl && dl->IsOpen()) {
		dl->Trace(CurrentFrame(L), "dosbox.log(\"%s\")", msg);
	}

	return 0;
}

// dosbox.debugmsg(msg)
static int LuaDebugMsg(lua_State* L)
{
	const char* msg = luaL_checkstring(L, 1);

	auto* dl = GetDebugLog(L);
	if (dl && dl->IsOpen()) {
		dl->TraceMessage(CurrentFrame(L), msg);
	}

	return 0;
}

// dosbox.abort(msg)
static int LuaAbort(lua_State* L)
{
	const char* msg = luaL_checkstring(L, 1);

	auto* dl = GetDebugLog(L);
	if (dl && dl->IsOpen()) {
		dl->Trace(CurrentFrame(L), "dosbox.abort(\"%s\")", msg);
	}

	return luaL_error(L, "%s", msg);
}

// ================================================================
// Audio mixer
// ================================================================

// dosbox.mixer_info() -> table
static int LuaMixerInfo(lua_State* L)
{
	lua_newtable(L);

	const auto master = MIXER_GetMasterVolume();
	lua_newtable(L);
	lua_pushnumber(L, static_cast<double>(master.left));
	lua_setfield(L, -2, "left");
	lua_pushnumber(L, static_cast<double>(master.right));
	lua_setfield(L, -2, "right");
	lua_setfield(L, -2, "master_volume");

	lua_pushboolean(L, MIXER_IsManuallyMuted());
	lua_setfield(L, -2, "muted");

	lua_pushinteger(L, MIXER_GetSampleRate());
	lua_setfield(L, -2, "sample_rate");

	lua_newtable(L);
	int idx = 1;
	for (const auto& [name, ch] : MIXER_GetChannels()) {
		lua_newtable(L);

		lua_pushstring(L, ch->GetName().c_str());
		lua_setfield(L, -2, "name");

		const auto uv = ch->GetUserVolume();
		lua_newtable(L);
		lua_pushnumber(L, static_cast<double>(uv.left));
		lua_setfield(L, -2, "left");
		lua_pushnumber(L, static_cast<double>(uv.right));
		lua_setfield(L, -2, "right");
		lua_setfield(L, -2, "user_volume");

		const auto av = ch->GetAppVolume();
		lua_newtable(L);
		lua_pushnumber(L, static_cast<double>(av.left));
		lua_setfield(L, -2, "left");
		lua_pushnumber(L, static_cast<double>(av.right));
		lua_setfield(L, -2, "right");
		lua_setfield(L, -2, "app_volume");

		lua_pushboolean(L, ch->is_enabled.load());
		lua_setfield(L, -2, "enabled");

		lua_pushinteger(L, ch->GetSampleRate());
		lua_setfield(L, -2, "sample_rate");

		lua_rawseti(L, -2, idx++);
	}
	lua_setfield(L, -2, "channels");

	auto* dl = GetDebugLog(L);
	if (dl && dl->IsOpen()) {
		dl->Trace(CurrentFrame(L), "dosbox.mixer_info()");
	}

	return 1;
}

// dosbox.mixer_volume(left, right)
static int LuaMixerVolume(lua_State* L)
{
	AudioFrame vol;
	vol.left  = static_cast<float>(luaL_checknumber(L, 1));
	vol.right = static_cast<float>(luaL_checknumber(L, 2));

	if (vol.left < 0.0f || vol.right < 0.0f) {
		return luaL_error(L, "mixer_volume: values must be non-negative");
	}

	MIXER_SetMasterVolume(vol);

	auto* dl = GetDebugLog(L);
	if (dl && dl->IsOpen()) {
		dl->Trace(CurrentFrame(L),
		          "dosbox.mixer_volume(%.2f, %.2f)",
		          static_cast<double>(vol.left),
		          static_cast<double>(vol.right));
	}

	return 0;
}

// dosbox.mixer_channel_volume(name, left, right)
static int LuaMixerChannelVolume(lua_State* L)
{
	const char* name = luaL_checkstring(L, 1);
	AudioFrame vol;
	vol.left  = static_cast<float>(luaL_checknumber(L, 2));
	vol.right = static_cast<float>(luaL_checknumber(L, 3));

	if (vol.left < 0.0f || vol.right < 0.0f) {
		return luaL_error(L, "mixer_channel_volume: values must be non-negative");
	}

	auto ch = MIXER_FindChannel(name);
	if (!ch) {
		return luaL_error(L, "mixer_channel_volume: channel not found: %s", name);
	}

	ch->SetUserVolume(vol);

	auto* dl = GetDebugLog(L);
	if (dl && dl->IsOpen()) {
		dl->Trace(CurrentFrame(L),
		          "dosbox.mixer_channel_volume(\"%s\", %.2f, %.2f)",
		          name,
		          static_cast<double>(vol.left),
		          static_cast<double>(vol.right));
	}

	return 0;
}

// dosbox.mixer_mute()
static int LuaMixerMute(lua_State* L)
{
	MIXER_SetManualMute(true);

	auto* dl = GetDebugLog(L);
	if (dl && dl->IsOpen()) {
		dl->Trace(CurrentFrame(L), "dosbox.mixer_mute()");
	}

	return 0;
}

// dosbox.mixer_unmute()
static int LuaMixerUnmute(lua_State* L)
{
	MIXER_SetManualMute(false);

	auto* dl = GetDebugLog(L);
	if (dl && dl->IsOpen()) {
		dl->Trace(CurrentFrame(L), "dosbox.mixer_unmute()");
	}

	return 0;
}

// ================================================================
// Capture
// ================================================================

// dosbox.capture_start([mode]) - start ZMBV video recording; mode is
// "raw" (default, native-resolution framebuffer) or "rendered"
// (post-shader output as shown on screen)
static int LuaCaptureStart(lua_State* L)
{
	auto mode = VideoCaptureMode::Raw;

	const char* mode_str = luaL_optstring(L, 1, "raw");
	if (strcmp(mode_str, "rendered") == 0) {
		mode = VideoCaptureMode::Rendered;
	} else if (strcmp(mode_str, "raw") != 0) {
		return luaL_error(L, "capture_start: mode must be 'raw' or 'rendered'");
	}

	if (!CAPTURE_StartVideoCapture(mode)) {
		return luaL_error(L, "capture_start: already capturing video");
	}
	OSD_ShowCommand("capture_start", CurrentFrame(L));

	auto* dl = GetDebugLog(L);
	if (dl && dl->IsOpen()) {
		dl->Trace(CurrentFrame(L), "dosbox.capture_start(\"%s\")", mode_str);
	}
	return 0;
}

// dosbox.capture_stop() - stop ZMBV video recording
static int LuaCaptureStop(lua_State* L)
{
	OSD_ShowCommand("capture_stop", CurrentFrame(L));
	CAPTURE_StopVideoCapture();

	auto* dl = GetDebugLog(L);
	if (dl && dl->IsOpen()) {
		dl->Trace(CurrentFrame(L), "dosbox.capture_stop()");
	}
	return 0;
}

// This function keeps every C++ object of the start: Lua is built as C, and
// the caller's luaL_error longjmps past destructors.
static AudioCaptureStart StartAudioCapture(lua_State* L, const char* requested)
{
	auto file = std::string();
	if (requested && *requested) {
		const auto outcome = CAPTURE_StartAudioCaptureAt(requested, file);
		if (outcome != AudioCaptureStart::Started) {
			return outcome;
		}
	} else if (!CAPTURE_StartAudioCapture()) {
		return AudioCaptureStart::AlreadyCapturing;
	}
	OSD_ShowCommand("audio_capture_start", CurrentFrame(L));

	auto* dl = GetDebugLog(L);
	if (dl && dl->IsOpen()) {
		if (file.empty()) {
			dl->Trace(CurrentFrame(L), "dosbox.audio_capture_start()");
		} else {
			dl->Trace(CurrentFrame(L),
			          "dosbox.audio_capture_start(\"%s\")",
			          file.c_str());
		}
	}
	return AudioCaptureStart::Started;
}

// dosbox.audio_capture_start([path])
static int LuaAudioCaptureStart(lua_State* L)
{
	const char* requested = nullptr;
	if (lua_gettop(L) >= 1 && !lua_isnil(L, 1)) {
		requested = luaL_checkstring(L, 1);
	}
	switch (StartAudioCapture(L, requested)) {
	case AudioCaptureStart::PathRefused:
		return luaL_error(L, "audio_capture_start: path must name a new file in the capture folder");
	case AudioCaptureStart::AlreadyCapturing:
		return luaL_error(L, "audio_capture_start: already capturing audio");
	case AudioCaptureStart::Started: break;
	}
	return 0;
}

// dosbox.audio_capture_stop()
static int LuaAudioCaptureStop(lua_State* L)
{
	OSD_ShowCommand("audio_capture_stop", CurrentFrame(L));
	CAPTURE_StopAudioCapture();

	auto* dl = GetDebugLog(L);
	if (dl && dl->IsOpen()) {
		dl->Trace(CurrentFrame(L), "dosbox.audio_capture_stop()");
	}
	return 0;
}

// ================================================================
// Registration
// ================================================================

void RegisterDosboxApi(lua_State* L, DebugLog* debug_log)
{
	// Store pointers for the C callbacks.
	lua_pushlightuserdata(L, debug_log);
	lua_setfield(L, LUA_REGISTRYINDEX, DebugLogKey);

	// The dosbox table must already exist (created by
	// LuaCoroutine::RegisterApi).
	lua_getglobal(L, "dosbox");
	if (lua_isnil(L, -1)) {
		lua_pop(L, 1);
		return;
	}

	// Input
	lua_pushcfunction(L, LuaKey);
	lua_setfield(L, -2, "key");
	lua_pushcfunction(L, LuaType);
	lua_setfield(L, -2, "type");
	lua_pushcfunction(L, LuaMouseMove);
	lua_setfield(L, -2, "mouse_move");
	lua_pushcfunction(L, LuaMouseClick);
	lua_setfield(L, -2, "mouse_click");

	// Memory
	lua_pushcfunction(L, LuaMemRead);
	lua_setfield(L, -2, "mem_read");
	lua_pushcfunction(L, LuaMemWrite);
	lua_setfield(L, -2, "mem_write");
	lua_pushcfunction(L, LuaMemReadByte);
	lua_setfield(L, -2, "mem_read_byte");
	lua_pushcfunction(L, LuaMemReadWord);
	lua_setfield(L, -2, "mem_read_word");

	// Screen
	lua_pushcfunction(L, LuaScreenText);
	lua_setfield(L, -2, "screen_text");
	lua_pushcfunction(L, LuaScreenMatch);
	lua_setfield(L, -2, "screen_match");
	lua_pushcfunction(L, LuaWaitForText);
	lua_setfield(L, -2, "wait_for_text");
	lua_pushcfunction(L, LuaIsTextMode);
	lua_setfield(L, -2, "is_text_mode");

	// Drive management
	lua_pushcfunction(L, LuaDriveSwap);
	lua_setfield(L, -2, "drive_swap");
	lua_pushcfunction(L, LuaMountLock);
	lua_setfield(L, -2, "mount_lock");

	// OSD
	lua_pushcfunction(L, LuaOsd);
	lua_setfield(L, -2, "osd");
	lua_pushcfunction(L, LuaOsdClear);
	lua_setfield(L, -2, "osd_clear");

	// Capture
	lua_pushcfunction(L, LuaCaptureStart);
	lua_setfield(L, -2, "capture_start");
	lua_pushcfunction(L, LuaCaptureStop);
	lua_setfield(L, -2, "capture_stop");
	lua_pushcfunction(L, LuaAudioCaptureStart);
	lua_setfield(L, -2, "audio_capture_start");
	lua_pushcfunction(L, LuaAudioCaptureStop);
	lua_setfield(L, -2, "audio_capture_stop");

	// Mixer
	lua_pushcfunction(L, LuaMixerInfo);
	lua_setfield(L, -2, "mixer_info");
	lua_pushcfunction(L, LuaMixerVolume);
	lua_setfield(L, -2, "mixer_volume");
	lua_pushcfunction(L, LuaMixerChannelVolume);
	lua_setfield(L, -2, "mixer_channel_volume");
	lua_pushcfunction(L, LuaMixerMute);
	lua_setfield(L, -2, "mixer_mute");
	lua_pushcfunction(L, LuaMixerUnmute);
	lua_setfield(L, -2, "mixer_unmute");

	// Output table
	lua_newtable(L);
	lua_setfield(L, -2, "output");

	// Logging
	lua_pushcfunction(L, LuaLog);
	lua_setfield(L, -2, "log");
	lua_pushcfunction(L, LuaDebugMsg);
	lua_setfield(L, -2, "debugmsg");
	lua_pushcfunction(L, LuaAbort);
	lua_setfield(L, -2, "abort");

	lua_pop(L, 1); // pop dosbox table
}

} // namespace Lua
