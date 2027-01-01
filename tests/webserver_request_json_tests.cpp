// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//

#include "webserver/private/request_json.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <string>

using namespace Webserver::RequestJson;
using json = nlohmann::json;

namespace {

json Body(const std::string& text)
{
	return json::parse(text);
}

TEST(RequestJson, AnUnsignedIntegerIsRead)
{
	EXPECT_EQ(RequireUint32(Body(R"({"v": 4294967295})"), "v"), 4294967295u);
	EXPECT_EQ(RequireUint32(Body(R"({"v": 0})"), "v"), 0u);
}

TEST(RequestJson, AFractionANegativeAndAnOverflowAreRefused)
{
	for (const char* text : {R"({"v": 16.9})",
	                         R"({"v": -4294967280})",
	                         R"({"v": 4294967312})",
	                         R"({"v": "16"})",
	                         R"({"v": true})",
	                         R"({"v": null})"}) {
		EXPECT_THROW(RequireUint32(Body(text), "v"), FieldError) << text;
	}
}

TEST(RequestJson, TheMessageNamesTheField)
{
	try {
		RequireUint32(Body(R"({"port": 1.5})"), "port");
		FAIL() << "no FieldError";
	} catch (const FieldError& e) {
		EXPECT_NE(std::string(e.what()).find("'port'"), std::string::npos)
		        << e.what();
	}
}

TEST(RequestJson, AMissingRequiredFieldIsRefused)
{
	EXPECT_THROW(RequireUint32(Body(R"({})"), "v"), FieldError);
	EXPECT_THROW(RequireInteger(Body(R"({})"), "v", 0, 10), FieldError);
	EXPECT_THROW(RequireNumber(Body(R"({})"), "v", 0, 10), FieldError);
}

TEST(RequestJson, ABodyThatIsNoObjectIsRefused)
{
	EXPECT_THROW(RequireUint32(Body(R"([1, 2])"), "v"), FieldError);
	EXPECT_THROW(OptionalUint32(Body(R"(5)"), "v"), FieldError);
}

TEST(RequestJson, AnOptionalFieldMayBeAbsentButNotWrong)
{
	EXPECT_EQ(OptionalUint32(Body(R"({})"), "v"), std::nullopt);
	EXPECT_EQ(OptionalUint32(Body(R"({"v": 7})"), "v"), 7u);
	EXPECT_THROW(OptionalUint32(Body(R"({"v": 7.5})"), "v"), FieldError);
	EXPECT_EQ(OptionalUint64(Body(R"({"v": 18446744073709551615})"), "v"),
	          std::numeric_limits<uint64_t>::max());
	EXPECT_THROW(OptionalUint64(Body(R"({"v": -1})"), "v"), FieldError);
}

TEST(RequestJson, AnIntegerOutsideItsRangeIsRefused)
{
	EXPECT_EQ(RequireInteger(Body(R"({"v": -5})"), "v", -10, 10), -5);
	EXPECT_THROW(RequireInteger(Body(R"({"v": -11})"), "v", -10, 10), FieldError);
	EXPECT_THROW(RequireInteger(Body(R"({"v": -1})"), "v", 50, 2000000),
	             FieldError);
	EXPECT_THROW(RequireInteger(Body(R"({"v": 11})"), "v", -10, 10), FieldError);
	EXPECT_THROW(RequireInteger(Body(R"({"v": 4294967796})"), "v", 50, 2000000),
	             FieldError);
	EXPECT_THROW(RequireInteger(Body(R"({"v": 2.5})"), "v", 0, 10), FieldError);
	EXPECT_EQ(IntegerOr(Body(R"({})"), "v", 1, 1, 4), 1);
	EXPECT_THROW(IntegerOr(Body(R"({"v": 2.9})"), "v", 1, 1, 4), FieldError);
}

TEST(RequestJson, ANumberMustBeFiniteAndInItsRange)
{
	EXPECT_DOUBLE_EQ(RequireNumber(Body(R"({"v": 2.5})"), "v", 0, 10), 2.5);
	EXPECT_DOUBLE_EQ(RequireNumber(Body(R"({"v": 3})"), "v", 0, 10), 3.0);
	EXPECT_THROW(RequireNumber(Body(R"({"v": 1e300})"), "v", 0, 10), FieldError);
	EXPECT_THROW(RequireNumber(Body(R"({"v": -0.5})"), "v", 0, 10), FieldError);
	EXPECT_THROW(RequireNumber(Body(R"({"v": "1"})"), "v", 0, 10), FieldError);
	EXPECT_DOUBLE_EQ(NumberOr(Body(R"({})"), "v", 30.0, 0.001, 1000), 30.0);
	EXPECT_THROW(NumberOr(Body(R"({"v": 0})"), "v", 30.0, 0.001, 1000),
	             FieldError);
}

TEST(RequestJson, ADuplicateKeyIsRefusedAtAnyDepth)
{
	EXPECT_THROW(ParseBody(R"({"address": 1, "address": 2})"), FieldError);
	EXPECT_THROW(ParseBody(R"({"events": [{"t": 1, "t": 2}]})"), FieldError);
	EXPECT_NO_THROW(ParseBody(R"({"a": {"x": 1}, "b": {"x": 2}})"));
	EXPECT_NO_THROW(ParseBody(R"([{"x": 1}, {"x": 2}])"));
	EXPECT_THROW(ParseBody(R"({"": 1, "": 2})"), FieldError);
}

TEST(RequestJson, AMalformedBodyStaysAParseError)
{
	EXPECT_THROW(ParseBody(R"({"a": )"), json::parse_error);
}

TEST(RequestJson, AValueFitsItsWidth)
{
	EXPECT_TRUE(FitsWidth(0xFF, 1));
	EXPECT_FALSE(FitsWidth(0x100, 1));
	EXPECT_TRUE(FitsWidth(0xFFFF, 2));
	EXPECT_FALSE(FitsWidth(0x10000, 2));
	EXPECT_TRUE(FitsWidth(0xFFFFFFFF, 4));
}

TEST(RequestJson, TheLimitsReadAsPlainNumbers)
{
	try {
		RequireNumber(Body(R"({"v": 1e300})"), "v", 0.0, 86400000.0);
		FAIL() << "no FieldError";
	} catch (const FieldError& e) {
		EXPECT_NE(std::string(e.what()).find("0..86400000"), std::string::npos)
		        << e.what();
	}
}

} // namespace
