// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//

#ifndef DOSBOX_WEBSERVER_REQUEST_JSON_H
#define DOSBOX_WEBSERVER_REQUEST_JSON_H

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string_view>

#include "nlohmann/json.hpp"

// Checked reads of request bodies. nlohmann's get<uint32_t>() and value()
// turn 16.9 into 16 and wrap -4294967280 into 16 (ada-nezj).
namespace Webserver::RequestJson {

class FieldError : public std::invalid_argument {
public:
	using std::invalid_argument::invalid_argument;
};

// Refuses a key that appears twice in one object; nlohmann keeps the last.
nlohmann::json ParseBody(std::string_view body);

uint32_t RequireUint32(const nlohmann::json& body, std::string_view key);
std::optional<uint32_t> OptionalUint32(const nlohmann::json& body,
                                       std::string_view key);

std::optional<uint64_t> OptionalUint64(const nlohmann::json& body,
                                       std::string_view key);

int64_t RequireInteger(const nlohmann::json& body, std::string_view key,
                       int64_t min, int64_t max);
int64_t IntegerOr(const nlohmann::json& body, std::string_view key,
                  int64_t fallback, int64_t min, int64_t max);

double RequireNumber(const nlohmann::json& body, std::string_view key,
                     double min, double max);
double NumberOr(const nlohmann::json& body, std::string_view key,
                double fallback, double min, double max);

bool FitsWidth(uint32_t value, int width_bytes);

} // namespace Webserver::RequestJson

#endif
