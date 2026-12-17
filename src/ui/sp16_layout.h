// Where things are on the SP-16 page (780 x 285 physical pixels). The page and its tests (tests/sp16.cpp) both use
// these, so a test touches what the player would touch.
#pragma once

namespace psychic::sp16::layout
{
constexpr int width = 780, height = 285;

// Header: the masthead (at 1:1) with the orbiting eye, three tabs, and the clock and Run on the right.
constexpr int headerH = 48, mastX = 8, mastY = 4;
constexpr int tabX = 244, tabY = 9, tabW = 96, tabH = 30, tabPitch = 102, tabCount = 3;
constexpr int runX = 700, runY = 9, runW = 72, runH = 30;

// Contact sheet: the saved and live prints, the selected cell's readout, the punch card, and the nine buttons.
constexpr int labelY = 52, filmY = 70, filmH = 68, filmW = 298, savedX = 8, liveX = 312;
constexpr int frameX = 5, framePitch = 36, frameW = 32, frameH = 28, frameY0 = 76;
constexpr int readX = 616, readY = 52, readW = 156, readH = 84;
constexpr int sheetY = 140, sheetH = 98, sheetX = 8, sheetW = 764;
constexpr int columnX0 = 80, columnPitch = 86, columnW = 82, laneY0 = 166, lanePitch = 36, laneH = 32;
constexpr int punchX = 8, punchY = 5, punchW = 16, punchH = 22; // in a cell; a tap within punchW + 12 toggles the gate
constexpr int buttonX0 = 8, buttonY = 245, buttonPitch = 85, buttonW = 81, buttonH = 36, buttonCount = 9;

// A bank: its chips, then six control cards (encoders 1-3 on top, 4-6 below).
constexpr int chipX0 = 8, chipY = 54, chipH = 26, chipSpan = 770, chipGap = 6;
constexpr int slotX0 = 8, slotPitchX = 258, slotW = 248, slotY0 = 90, slotPitchY = 97, slotH = 89;
constexpr int bitX = 12, bitY = 40, bitPitch = 28, bitSize = 22; // the eight bits on a Bits card

constexpr int column (int k) { return columnX0 + columnPitch * k; }
constexpr int lane (int l) { return laneY0 + lanePitch * l; }
constexpr int chipPitch (int count) { return chipSpan / count; }
constexpr int slotX (int slot) { return slotX0 + slotPitchX * (slot % 3); }
constexpr int slotY (int slot) { return slotY0 + slotPitchY * (slot / 3); }
} // namespace psychic::sp16::layout
