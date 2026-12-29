// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
// PIT channel 2 in mode 0 behind its gate (ada-0eia). Intel 8254 data sheet,
// "Mode 0": GATE = 0 disables counting and has no effect on OUT.

#include "hardware/timer.h"

#include "cpu/cpu.h"
#include "dosbox_test_fixture.h"
#include "hardware/pic.h"
#include "hardware/port.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>

void TIMER_SetGate2(bool);
bool TIMER_GetOutput2();

namespace {

constexpr io_port_t Counter2    = 0x42;
constexpr io_port_t ControlWord = 0x43;

constexpr uint8_t Channel2Mode0    = 0xb0; // low byte, then high byte
constexpr uint8_t Channel2Mode0Bcd = 0xb1;
constexpr uint8_t LatchChannel2    = 0x80;

class TimerGateTest : public DOSBoxTestFixture {
protected:
	void SetUp() override
	{
		DOSBoxTestFixture::SetUp();
		saved_ticks      = PIC_Ticks;
		saved_cycles     = CPU_Cycles;
		saved_cycle_left = CPU_CycleLeft;
		saved_cycle_max  = CPU_CycleMax;

		// No cycles in flight: port accesses then take no time.
		CPU_Cycles   = 0;
		CPU_CycleMax = 100'000'000;
		now_ms       = std::ceil(PIC_Ticks + 1.0);
		ApplyTime();
		TIMER_SetGate2(false);
	}

	void TearDown() override
	{
		TIMER_SetGate2(false);
		PIC_Ticks     = saved_ticks;
		CPU_Cycles    = saved_cycles;
		CPU_CycleLeft = saved_cycle_left;
		CPU_CycleMax  = saved_cycle_max;
		DOSBoxTestFixture::TearDown();
	}

	void RunPitTicks(const double pit_ticks)
	{
		now_ms += pit_ticks / PIT_TICK_RATE_KHZ;
		ApplyTime();
	}

	static void Load(const uint8_t control_word, const uint16_t count)
	{
		IO_WriteB(ControlWord, control_word);
		IO_WriteB(Counter2, count & 0xff);
		IO_WriteB(Counter2, count >> 8);
	}

	static int LatchAndRead()
	{
		IO_WriteB(ControlWord, LatchChannel2);
		const int low  = IO_ReadB(Counter2);
		const int high = IO_ReadB(Counter2);
		return low | (high << 8);
	}

private:
	void ApplyTime()
	{
		const auto whole_ms = std::floor(now_ms);
		PIC_Ticks           = static_cast<uint32_t>(whole_ms);
		CPU_CycleLeft       = CPU_CycleMax -
		                static_cast<int>(std::lround(
		                        (now_ms - whole_ms) * CPU_CycleMax));
	}

	double now_ms        = 0.0;
	uint32_t saved_ticks = 0;
	int saved_cycles     = 0;
	int saved_cycle_left = 0;
	int saved_cycle_max  = 0;
};

TEST_F(TimerGateTest, CountsDownWhileTheGateIsOpen)
{
	TIMER_SetGate2(true);
	Load(Channel2Mode0, 1000);
	RunPitTicks(400);
	EXPECT_EQ(LatchAndRead(), 600);
	EXPECT_FALSE(TIMER_GetOutput2());
}

// The state of the M.U.D.S. core: 16 loaded, stopped at 3, then latched more
// than 3 ticks after the gate opened again.
TEST_F(TimerGateTest, PausedCountRunsThroughZeroAfterTheGateReopens)
{
	TIMER_SetGate2(true);
	Load(Channel2Mode0, 16);
	RunPitTicks(13);
	TIMER_SetGate2(false);
	RunPitTicks(500);
	TIMER_SetGate2(true);
	EXPECT_EQ(LatchAndRead(), 3);

	RunPitTicks(2);
	EXPECT_EQ(LatchAndRead(), 1);
	EXPECT_FALSE(TIMER_GetOutput2());

	RunPitTicks(4);
	EXPECT_TRUE(TIMER_GetOutput2());
	EXPECT_GE(LatchAndRead(), 0xfff0);
}

TEST_F(TimerGateTest, SecondPauseKeepsTheTimeOfTheFirst)
{
	TIMER_SetGate2(true);
	Load(Channel2Mode0, 1000);
	for (int pause = 0; pause < 3; ++pause) {
		RunPitTicks(100);
		TIMER_SetGate2(false);
		RunPitTicks(5000);
		TIMER_SetGate2(true);
	}
	EXPECT_EQ(LatchAndRead(), 700);
	RunPitTicks(690);
	EXPECT_FALSE(TIMER_GetOutput2());
	RunPitTicks(20);
	EXPECT_TRUE(TIMER_GetOutput2());
}

TEST_F(TimerGateTest, OutputStaysLowWhileTheGateIsClosed)
{
	TIMER_SetGate2(true);
	Load(Channel2Mode0, 100);
	RunPitTicks(50);
	TIMER_SetGate2(false);
	RunPitTicks(1000);
	EXPECT_FALSE(TIMER_GetOutput2());
	EXPECT_EQ(LatchAndRead(), 50);
}

TEST_F(TimerGateTest, OutputStaysHighThroughAPauseAfterTerminalCount)
{
	TIMER_SetGate2(true);
	Load(Channel2Mode0, 100);
	RunPitTicks(150);
	ASSERT_TRUE(TIMER_GetOutput2());
	TIMER_SetGate2(false);
	EXPECT_TRUE(TIMER_GetOutput2());
	RunPitTicks(1000);
	TIMER_SetGate2(true);
	EXPECT_TRUE(TIMER_GetOutput2());
}

TEST_F(TimerGateTest, CountLoadedBehindAClosedGateStartsWhenItOpens)
{
	TIMER_SetGate2(true);
	Load(Channel2Mode0, 1000);
	RunPitTicks(900);
	TIMER_SetGate2(false);

	Load(Channel2Mode0, 200);
	RunPitTicks(5000);
	EXPECT_FALSE(TIMER_GetOutput2());
	TIMER_SetGate2(true);
	RunPitTicks(150);
	EXPECT_EQ(LatchAndRead(), 50);
	EXPECT_FALSE(TIMER_GetOutput2());
	RunPitTicks(60);
	EXPECT_TRUE(TIMER_GetOutput2());
}

// A count written without a new control word restarts the counter as well.
TEST_F(TimerGateTest, NewCountAloneBehindAClosedGateForgetsThePause)
{
	TIMER_SetGate2(true);
	Load(Channel2Mode0, 1000);
	RunPitTicks(900);
	TIMER_SetGate2(false);
	IO_WriteB(Counter2, 200);
	IO_WriteB(Counter2, 0);
	TIMER_SetGate2(true);
	RunPitTicks(150);
	EXPECT_EQ(LatchAndRead(), 50);
}

// Between a control word and its count the old count runs on.
TEST_F(TimerGateTest, PauseBeforeTheCountIsWrittenIsNotCountedTwice)
{
	TIMER_SetGate2(true);
	Load(Channel2Mode0, 1000);
	RunPitTicks(100);
	IO_WriteB(ControlWord, Channel2Mode0);
	RunPitTicks(50);
	TIMER_SetGate2(false);
	RunPitTicks(5000);
	TIMER_SetGate2(true);
	EXPECT_EQ(LatchAndRead(), 850);
}

TEST_F(TimerGateTest, ControlWordBehindAClosedGateForgetsThePause)
{
	TIMER_SetGate2(true);
	Load(Channel2Mode0, 1000);
	RunPitTicks(100);
	TIMER_SetGate2(false);
	IO_WriteB(ControlWord, Channel2Mode0);
	TIMER_SetGate2(true);
	EXPECT_EQ(LatchAndRead(), 900);
}

// 0xffff was folded to 0 and 0x10000 to 1.
TEST_F(TimerGateTest, LatchKeepsTheTopOfTheRange)
{
	TIMER_SetGate2(true);
	Load(Channel2Mode0, 0xffff);
	EXPECT_EQ(LatchAndRead(), 0xffff);
	Load(Channel2Mode0, 0);
	EXPECT_EQ(LatchAndRead(), 0);
	RunPitTicks(1);
	EXPECT_EQ(LatchAndRead(), 0xffff);
}

// The last half tick before the free-running counter wraps rounded to -1.
TEST_F(TimerGateTest, LatchWrapsAtTheEndOfAFreeRunningRound)
{
	TIMER_SetGate2(true);
	Load(Channel2Mode0, 100);
	RunPitTicks(100 + 65535.75);
	EXPECT_EQ(LatchAndRead(), 0xffff);
}

TEST_F(TimerGateTest, BcdLatchWrapsAtTheEndOfAFreeRunningRound)
{
	TIMER_SetGate2(true);
	Load(Channel2Mode0Bcd, 0x0100);
	RunPitTicks(50);
	EXPECT_EQ(LatchAndRead(), 0x0050);
	RunPitTicks(50 + 9999.75);
	EXPECT_EQ(LatchAndRead(), 0x9999);
}

} // namespace
