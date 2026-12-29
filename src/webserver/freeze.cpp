// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//

#include "private/freeze.h"
#include "webserver.h"

#include "hardware/guest_memory.h"
#include "hardware/memory.h"

#include "nlohmann/json.hpp"

#include <charconv>
#include <cstdint>
#include <limits>
#include <optional>
#include <string_view>
#include <system_error>

using json = nlohmann::json;
using httplib::Request, httplib::Response;

namespace Webserver {

FreezeRegistry& FreezeRegistry::Instance()
{
	static FreezeRegistry instance;
	return instance;
}

bool FreezeRegistry::Add(const uint32_t address, const uint32_t value,
                         const int width)
{
	if (width != 1 && width != 2 && width != 4) {
		return false;
	}

	std::lock_guard<std::mutex> lock(mtx);

	for (auto& e : entries) {
		if (e.address == address) {
			e.value = value;
			e.width = width;
			return true;
		}
	}

	if (static_cast<int>(entries.size()) >= MaxEntries) {
		return false;
	}

	entries.push_back({address, value, width});
	return true;
}

bool FreezeRegistry::Remove(const uint32_t address)
{
	std::lock_guard<std::mutex> lock(mtx);
	for (auto it = entries.begin(); it != entries.end(); ++it) {
		if (it->address == address) {
			entries.erase(it);
			return true;
		}
	}
	return false;
}

void FreezeRegistry::Clear()
{
	std::lock_guard<std::mutex> lock(mtx);
	entries.clear();
}

std::vector<FreezeEntry> FreezeRegistry::List() const
{
	std::lock_guard<std::mutex> lock(mtx);
	return entries;
}

void ApplyFreezes()
{
	auto& reg = FreezeRegistry::Instance();
	const auto entries = reg.List();
	for (const auto& e : entries) {
		uint8_t buf[4] = {};
		for (int i = 0; i < e.width; ++i) {
			buf[i] = static_cast<uint8_t>((e.value >> (8 * i)) & 0xFF);
		}
		// The write skips a page the guest has not mapped; the entry stays.
		(void)GuestMemory::Write(e.address,
		                         std::span<const uint8_t>(buf, e.width));
	}
}

// get<uint32_t>() truncates a float and wraps a negative or larger number.
static std::optional<uint32_t> json_uint32(const json& j)
{
	if (!j.is_number_unsigned()) {
		return {};
	}
	const auto number = j.get<uint64_t>();
	if (number > std::numeric_limits<uint32_t>::max()) {
		return {};
	}
	return static_cast<uint32_t>(number);
}

void FreezeHandlers::Post(const Request& req, Response& res)
{
	const auto j = json::parse(req.body);

	const auto address = j.is_object() ? json_uint32(j.at("address"))
	                                   : std::nullopt;
	const auto value = j.is_object() ? json_uint32(j.at("value")) : std::nullopt;
	const auto width_arg = j.is_object() && j.contains("width")
	                             ? json_uint32(j.at("width"))
	                             : std::optional<uint32_t>(1);
	if (!address || !value) {
		res.status = 400;
		json err;
		err["error"] = "address and value must be unsigned 32-bit integers";
		send_json(res, err);
		return;
	}
	const int width = width_arg && *width_arg <= 4
	                        ? static_cast<int>(*width_arg)
	                        : 0;

	if (width != 1 && width != 2 && width != 4) {
		res.status = 400;
		json err;
		err["error"] = "width must be 1, 2, or 4";
		send_json(res, err);
		return;
	}

	const uint64_t mem_total = static_cast<uint64_t>(MEM_TotalPages()) *
	                           MemPageSize;
	if (uint64_t{*address} + static_cast<uint64_t>(width) > mem_total) {
		res.status = 400;
		json err;
		err["error"] = "address out of range";
		send_json(res, err);
		return;
	}

	if (!FreezeRegistry::Instance().Add(*address, *value, width)) {
		res.status = 409;
		json err;
		err["error"] = "freeze limit reached (" +
		               std::to_string(FreezeRegistry::MaxEntries) + ")";
		send_json(res, err);
		return;
	}

	json result;
	result["status"]  = "ok";
	result["address"] = *address;
	result["value"]   = *value;
	result["width"]   = width;
	send_json(res, result);
}

void FreezeHandlers::Get(const Request&, Response& res)
{
	const auto entries = FreezeRegistry::Instance().List();
	json j = json::array();
	for (const auto& e : entries) {
		json entry;
		entry["address"] = e.address;
		entry["value"]   = e.value;
		entry["width"]   = e.width;
		j.push_back(entry);
	}
	json result;
	result["freezes"] = j;
	result["count"]   = entries.size();
	send_json(res, result);
}

// Decimal or 0x hexadecimal, the whole text, 32 bits.
static std::optional<uint32_t> parse_address(const std::string_view text)
{
	const bool is_hex = text.starts_with("0x") || text.starts_with("0X");
	const auto digits = is_hex ? text.substr(2) : text;

	uint32_t address = 0;

	const auto [end, error] = std::from_chars(digits.data(),
	                                          digits.data() + digits.size(),
	                                          address,
	                                          is_hex ? 16 : 10);
	if (error != std::errc() || end != digits.data() + digits.size()) {
		return {};
	}
	return address;
}

void FreezeHandlers::Delete(const Request& req, Response& res)
{
	std::optional<uint32_t> address = {};

	// Only a request without query and body clears all. httplib drops empty
	// query keys ("?=5") and keeps a form out of the body, so ask the target.
	const bool has_query = req.target.find('?') != std::string::npos;
	const bool has_body = !req.body.empty() || req.is_multipart_form_data();
	if (has_query) {
		const auto is_only_address = req.params.size() == 1 &&
		                             req.has_param("address");
		if (is_only_address && !has_body) {
			address = parse_address(req.get_param_value("address"));
		}
	} else if (has_body && !req.is_multipart_form_data()) {
		const auto j = json::parse(req.body);
		if (j.is_object() && j.size() == 1 && j.contains("address")) {
			address = json_uint32(j.at("address"));
		}
	}
	if (!address && (has_query || has_body)) {
		res.status = 400;
		json err;
		err["error"] =
		        "Name one freeze as ?address=N (decimal or "
		        "0x hex) or as {\"address\": N} in the body";
		send_json(res, err);
		return;
	}

	if (!address) {
		FreezeRegistry::Instance().Clear();
		json result;
		result["status"] = "cleared";
		send_json(res, result);
		return;
	}

	if (!FreezeRegistry::Instance().Remove(*address)) {
		res.status = 404;
		json err;
		err["error"] = "no freeze at that address";
		send_json(res, err);
		return;
	}
	json result;
	result["status"]  = "removed";
	result["address"] = *address;
	send_json(res, result);
}

} // namespace Webserver
