// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//

#include "private/request_json.h"

#include "utils/string_utils.h"

#include <cmath>
#include <limits>
#include <string>
#include <unordered_set>
#include <vector>

using json = nlohmann::json;

namespace Webserver::RequestJson {

namespace {

[[noreturn]] void Refuse(const std::string_view key, const std::string_view what)
{
	throw FieldError("'" + std::string(key) + "' must be " + std::string(what));
}

const json* Field(const json& body, const std::string_view key)
{
	if (!body.is_object()) {
		throw FieldError("the request body must be a JSON object");
	}
	const auto it = body.find(key);
	return it == body.end() ? nullptr : &*it;
}

const json& RequiredField(const json& body, const std::string_view key)
{
	const auto* field = Field(body, key);
	if (!field) {
		Refuse(key, "given");
	}
	return *field;
}

uint32_t ToUint32(const json& value, const std::string_view key)
{
	if (!value.is_number_unsigned() ||
	    value.get<uint64_t>() > std::numeric_limits<uint32_t>::max()) {
		Refuse(key, "an unsigned 32-bit integer");
	}
	return static_cast<uint32_t>(value.get<uint64_t>());
}

int64_t ToInteger(const json& value, const std::string_view key,
                  const int64_t min, const int64_t max)
{
	const auto range = std::to_string(min) + ".." + std::to_string(max);
	if (value.is_number_unsigned()) {
		const auto number = value.get<uint64_t>();
		if (max < 0 || number > static_cast<uint64_t>(max)) {
			Refuse(key, "an integer in " + range);
		}
		const auto in_range = static_cast<int64_t>(number);
		if (in_range < min) {
			Refuse(key, "an integer in " + range);
		}
		return in_range;
	}
	if (!value.is_number_integer()) {
		Refuse(key, "an integer in " + range);
	}
	const auto number = value.get<int64_t>();
	if (number < min || number > max) {
		Refuse(key, "an integer in " + range);
	}
	return number;
}

double ToNumber(const json& value, const std::string_view key, const double min,
                const double max)
{
	if (!value.is_number()) {
		Refuse(key, "a number");
	}
	const auto number = value.get<double>();
	if (!std::isfinite(number) || number < min || number > max) {
		Refuse(key, format_str("a number in %.15g..%.15g", min, max));
	}
	return number;
}

class DuplicateKeyFinder final : public nlohmann::json_sax<json> {
public:
	std::optional<std::string> duplicate = {};

	bool null() override
	{
		return true;
	}
	bool boolean(bool) override
	{
		return true;
	}
	bool number_integer(number_integer_t) override
	{
		return true;
	}
	bool number_unsigned(number_unsigned_t) override
	{
		return true;
	}
	bool number_float(number_float_t, const string_t&) override
	{
		return true;
	}
	bool string(string_t&) override
	{
		return true;
	}
	bool binary(binary_t&) override
	{
		return true;
	}
	bool start_object(std::size_t) override
	{
		open_objects.emplace_back();
		return true;
	}
	bool key(string_t& name) override
	{
		if (!open_objects.back().insert(name).second && !duplicate) {
			duplicate = name;
		}
		return true;
	}
	bool end_object() override
	{
		open_objects.pop_back();
		return true;
	}
	bool start_array(std::size_t) override
	{
		return true;
	}
	bool end_array() override
	{
		return true;
	}
	bool parse_error(std::size_t, const std::string&,
	                 const nlohmann::detail::exception&) override
	{
		return false;
	}

private:
	std::vector<std::unordered_set<std::string>> open_objects = {};
};

} // namespace

json ParseBody(const std::string_view body)
{
	// A separate SAX pass builds nothing; the callback parser took over ten
	// seconds for the 32000 events /input/sequence allows (debug build).
	DuplicateKeyFinder finder = {};
	if (json::sax_parse(body, &finder) && finder.duplicate) {
		throw FieldError("'" + *finder.duplicate +
		                 "' appears twice in one object");
	}
	return json::parse(body);
}

uint32_t RequireUint32(const json& body, const std::string_view key)
{
	return ToUint32(RequiredField(body, key), key);
}

std::optional<uint32_t> OptionalUint32(const json& body, const std::string_view key)
{
	const auto* field = Field(body, key);
	if (!field) {
		return std::nullopt;
	}
	return ToUint32(*field, key);
}

std::optional<uint64_t> OptionalUint64(const json& body, const std::string_view key)
{
	const auto* field = Field(body, key);
	if (!field) {
		return std::nullopt;
	}
	if (!field->is_number_unsigned()) {
		Refuse(key, "an unsigned integer");
	}
	return field->get<uint64_t>();
}

int64_t RequireInteger(const json& body, const std::string_view key,
                       const int64_t min, const int64_t max)
{
	return ToInteger(RequiredField(body, key), key, min, max);
}

int64_t IntegerOr(const json& body, const std::string_view key,
                  const int64_t fallback, const int64_t min, const int64_t max)
{
	const auto* field = Field(body, key);
	return field ? ToInteger(*field, key, min, max) : fallback;
}

double RequireNumber(const json& body, const std::string_view key,
                     const double min, const double max)
{
	return ToNumber(RequiredField(body, key), key, min, max);
}

double NumberOr(const json& body, const std::string_view key,
                const double fallback, const double min, const double max)
{
	const auto* field = Field(body, key);
	return field ? ToNumber(*field, key, min, max) : fallback;
}

bool FitsWidth(const uint32_t value, const int width_bytes)
{
	if (width_bytes >= 4) {
		return true;
	}
	return value < (uint32_t{1} << (8 * width_bytes));
}

} // namespace Webserver::RequestJson
