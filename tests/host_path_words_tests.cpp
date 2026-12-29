// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
#include "shell/host_path_words.h"

#include "dosbox_test_fixture.h"

#include <gtest/gtest.h>

#include <string>

namespace {

constexpr uint16_t CodePage = 437;

// Three Katakana each, so both become the same three fallback characters.
const std::string Game  = "\xe3\x82\xb2\xe3\x83\xbc\xe3\x83\xa0";
const std::string Drama = "\xe3\x83\x89\xe3\x83\xa9\xe3\x83\x9e";
const std::string Pawel = "Pawe\xc5\x82"; // l with stroke, not in 437

class HostPathWordsTest : public DOSBoxTestFixture {
protected:
	void SetUp() override
	{
		DOSBoxTestFixture::SetUp();
		HostPathWords::Clear();
	}
	void TearDown() override
	{
		HostPathWords::Clear();
		DOSBoxTestFixture::TearDown();
	}

	// What MOUNT gets as its path: the quoted word, %% read as %.
	static std::string QuotedWord(const std::string& dos_line)
	{
		const auto start = dos_line.find('"') + 1;
		auto word = dos_line.substr(start, dos_line.find('"', start) - start);
		for (auto i = word.find("%%"); i != std::string::npos;
		     i      = word.find("%%", i + 1)) {
			word.erase(i, 1);
		}
		return word;
	}

	static std::string Back(const std::string& dos_word)
	{
		return HostPathWords::OriginalOf(dos_word).value_or("(none)");
	}
};

TEST_F(HostPathWordsTest, AQuotedPathComesBack)
{
	const auto path = "/home/" + Game + "/my games/x.zip";
	const auto line = HostPathWords::LineToDos("@Z:\\MOUNT.COM C \"" +
	                                                   path + "\" -run X",
	                                           CodePage);
	EXPECT_EQ(Back(QuotedWord(line)), path);
	EXPECT_TRUE(line.starts_with("@Z:\\MOUNT.COM C \""));
	EXPECT_TRUE(line.ends_with("\" -run X"));
}

TEST_F(HostPathWordsTest, AnUnquotedPathComesBack)
{
	const auto path = "/home/" + Pawel;
	const auto line = HostPathWords::LineToDos("mount c " + path + " -t dir",
	                                           CodePage);
	const auto word = line.substr(8, line.find(" -t dir") - 8);
	EXPECT_EQ(Back(word), path);
}

TEST_F(HostPathWordsTest, TwoPathsThatLookTheSameStayApart)
{
	const auto one = HostPathWords::LineToDos("mount c \"/a/" + Game + "\"",
	                                          CodePage);
	const auto two = HostPathWords::LineToDos("mount d \"/a/" + Drama + "\"",
	                                          CodePage);
	EXPECT_NE(QuotedWord(one), QuotedWord(two));
	EXPECT_EQ(Back(QuotedWord(one)), "/a/" + Game);
	EXPECT_EQ(Back(QuotedWord(two)), "/a/" + Drama);
}

TEST_F(HostPathWordsTest, TheSamePathKeepsItsText)
{
	const auto line = "mount d \"/a/" + Drama + "\"";
	HostPathWords::LineToDos("mount c \"/a/" + Game + "\"", CodePage);
	const auto first = HostPathWords::LineToDos(line, CodePage);
	EXPECT_EQ(HostPathWords::LineToDos(line, CodePage), first);
}

TEST_F(HostPathWordsTest, APercentInThePathIsReadAsTheBatchFileReadsIt)
{
	const auto line = HostPathWords::LineToDos("mount c \"/100%%/" + Game + "\"",
	                                           CodePage);
	EXPECT_NE(line.find("/100%%/"), std::string::npos);
	EXPECT_EQ(Back(QuotedWord(line)), "/100%/" + Game);
}

TEST_F(HostPathWordsTest, APathTheCodePageHasIsLeftAlone)
{
	const auto line = HostPathWords::LineToDos("mount c \"/home/f\xc3\xbcr\"",
	                                           CodePage);
	EXPECT_EQ(line, "mount c \"/home/f\x81r\"");
	EXPECT_EQ(Back("/home/f\x81r"), "(none)");
}

TEST_F(HostPathWordsTest, OnlyCommandsThatTakeAHostPathAreTouched)
{
	for (const std::string command :
	     {"echo ", "@echo ", "rem mount ", "mountain "}) {
		HostPathWords::Clear();
		const auto one = HostPathWords::LineToDos(command + Game, CodePage);
		const auto two = HostPathWords::LineToDos(command + Drama, CodePage);
		EXPECT_EQ(one, two) << command;
		EXPECT_EQ(Back(one.substr(command.size())), "(none)") << command;
	}
	for (const std::string command :
	     {"MOUNT C ", "@mount.com c ", "IMGMOUNT d ", "@Z:\\BOOT.COM ", "  boot "}) {
		HostPathWords::Clear();
		const auto line = HostPathWords::LineToDos(command + Game, CodePage);
		EXPECT_EQ(Back(line.substr(command.size())), Game) << command;
	}
}

TEST_F(HostPathWordsTest, AnOpenQuoteRunsToTheEndOfTheLine)
{
	const auto line = HostPathWords::LineToDos("mount c \"/a b/" + Game, CodePage);
	EXPECT_EQ(Back(line.substr(line.find('"') + 1)), "/a b/" + Game);
}

} // namespace
