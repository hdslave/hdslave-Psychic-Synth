// Physical pixels shared by the SP-16 page and its touch tests.
#pragma once

namespace psychic::sp16::layout
{
constexpr int width = 780, height = 285;
// Keep the four navigation targets centered between equal side areas.
constexpr int headerH = 46, mastX = 8, mastY = 9;
constexpr int tabY = 6, tabH = 34, tabW = 96, tabPitch = tabW, tabCount = 3;
constexpr int tabX = (width - (tabCount + 1) * tabPitch) / 2, flowX = tabX + tabPitch * tabCount;
constexpr int clockX = flowX + tabPitch, runX = 704, runY = tabY, runW = 68, runH = tabH;

// FLOW is an overlay. Its blocks are shortcuts back into the same twelve banks.
constexpr int flowY = 50, flowPitch = 67, flowH = 60, flowAudio = 185, flowBottom = 253;
// Line the mixer up with the lanes and the two audio paths with the CV destinations.
constexpr int flowLaneW = 190, flowGap = 7, flowBranchW = 24;
constexpr int flowPitchX = 8 + flowLaneW + flowBranchW, flowRouteW = 162;
constexpr int flowShapeX = flowPitchX + flowRouteW + flowGap, flowEgX = flowShapeX + flowRouteW + flowGap;
constexpr int flowFxX = flowPitchX, flowFxEnd = flowEgX - flowGap;
constexpr int flowBlendX = flowFxEnd + flowBranchW, flowOutputW = 88, flowOutX = width - 8 - flowOutputW;

// Two voltage plots. One column includes its gate pad and half the segment to each neighbour.
constexpr int columnX0 = 48, columnPitch = 72, laneY0 = 50, lanePitch = 96, laneH = 90;
constexpr int zeroY = 30, excursion = 22, gateY = 62, gateH = laneH - gateY;
constexpr int readX = 632, readY = laneY0, readW = 140, compareY = 120, modeY = 198, modeH = 38;
constexpr int buttonX0 = 6, buttonY = 243, buttonPitch = 86, buttonW = 80, buttonH = 37, buttonCount = 9;

// SP-16 Classic places readouts at (92 + 219 * slot) logical pixels. The plug-in body
// begins at 16, with 1.6 logical pixels per panel pixel. Put dividers halfway between them.
constexpr int chipX0 = 8, chipY = 47, chipH = 32, chipSpan = 770, chipGap = 6;
constexpr int slotY0 = 85, slotH = 195;
constexpr int titleY = slotY0 + 8, plotY = slotY0 + 27, plotH = 36;
constexpr int faderY = slotY0 + 78, faderTravel = 82, hintY = slotY0 + 177;
static_assert (plotY + plotH + 6 <= faderY - 8 && faderY + faderTravel + 10 + 6 <= hintY);
constexpr int slotCentre (int s) { return ((92 + 219 * s - 16) * 5 + 4) / 8; }
constexpr int divider (int s) { return s == 0 ? 0 : s == 6 ? width : (slotCentre (s - 1) + slotCentre (s) + 1) / 2; }
constexpr int slotX (int s) { return divider (s) + 3; }
constexpr int slotW (int s) { return divider (s + 1) - divider (s) - 6; }
// Expand each panel equally on both sides of the encoder. At the two screen
// edges the available half width is smaller. Clipping a full panel would
// put its fader off center. Touch and redraw boundaries remain unchanged.
constexpr int panelHalf (int s)
{
    return s == 0 ? slotCentre (s) : s == 5 ? width - slotCentre (s) : 64;
}
constexpr int panelW (int s) { return 2 * panelHalf (s); }
constexpr int panelX (int s) { return slotCentre (s) - panelHalf (s); }
constexpr int plotW = 80, captionW = 88;
static_assert (panelX (0) == 0 && panelX (5) + panelW (5) == width && captionW <= panelW (0));
static_assert (slotCentre (0) - plotW / 2 >= slotX (0) &&
               slotCentre (5) + plotW / 2 <= slotX (5) + slotW (5));
constexpr int bitW = 48, bitH = 29;
constexpr int bitX (int s, int k) { return slotCentre (s) - 51 + (k % 2) * 54; }
constexpr int bitY (int k) { return slotY0 + 32 + (k / 2) * 35; }

constexpr int column (int k) { return columnX0 + columnPitch * k; }
constexpr int lane (int l) { return laneY0 + lanePitch * l; }
constexpr int chipPitch (int count) { return chipSpan / count; }
} // namespace psychic::sp16::layout
