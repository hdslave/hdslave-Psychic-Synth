// Physical pixels shared by the SP-16 page and its touch tests.
#pragma once

namespace psychic::sp16::layout
{
constexpr int width = 780, height = 285;
constexpr int headerH = 46, mastX = 8, mastY = 5; // center the visible ink, including the eye, on the tab row
constexpr int tabX = 231, tabY = 6, tabW = 79, tabH = 34, tabPitch = 83, tabCount = 3;
constexpr int flowX = tabX + tabPitch * tabCount, clockX = flowX + tabPitch, runX = 694, runY = 6, runW = 78, runH = 34;

// FLOW is an overlay. Its blocks are shortcuts back into the same twelve banks.
constexpr int flowY = 50, flowPitch = 67, flowH = 60, flowAudio = 185, flowBottom = 253;
constexpr int flowPitchX = 222, flowShapeX = 395, flowEgX = 560;
constexpr int flowFxX = 169, flowBlendX = 492, flowOutX = 634;

// Two voltage plots. One column includes its gate pad and half the segment to each neighbour.
constexpr int columnX0 = 48, columnPitch = 72, laneY0 = 50, lanePitch = 96, laneH = 90;
constexpr int zeroY = 30, excursion = 22, gateY = 62, gateH = laneH - gateY;
constexpr int readX = 632, readY = laneY0, readW = 140, compareY = 120, modeY = 198, modeH = 38;
constexpr int buttonX0 = 6, buttonY = 243, buttonPitch = 86, buttonW = 80, buttonH = 37, buttonCount = 9;

// SP-16 Classic places readouts at (92 + 219 * slot) logical pixels. The plug-in body
// begins at 16, with 1.6 logical pixels per panel pixel. Put dividers halfway between them.
constexpr int chipX0 = 8, chipY = 49, chipH = 31, chipSpan = 770, chipGap = 6;
constexpr int slotY0 = 86, slotH = 194, faderY = slotY0 + 89, faderTravel = 90;
constexpr int slotCentre (int s) { return ((92 + 219 * s - 16) * 5 + 4) / 8; }
constexpr int divider (int s) { return s == 0 ? 0 : s == 6 ? width : (slotCentre (s - 1) + slotCentre (s) + 1) / 2; }
constexpr int slotX (int s) { return divider (s) + 3; }
constexpr int slotW (int s) { return divider (s + 1) - divider (s) - 6; }
// Only the hit rectangles reach the outer edges. Keep all six plots and
// their text centered over the fader, even when its strip is asymmetric.
constexpr int plotW = 88;
static_assert (slotCentre (0) - plotW / 2 >= slotX (0) &&
               slotCentre (5) + plotW / 2 <= slotX (5) + slotW (5));
constexpr int bitW = 48, bitH = 29;
constexpr int bitX (int s, int k) { return slotCentre (s) - 51 + (k % 2) * 54; }
constexpr int bitY (int k) { return slotY0 + 55 + (k / 2) * 34; }

constexpr int column (int k) { return columnX0 + columnPitch * k; }
constexpr int lane (int l) { return laneY0 + lanePitch * l; }
constexpr int chipPitch (int count) { return chipSpan / count; }
} // namespace psychic::sp16::layout
