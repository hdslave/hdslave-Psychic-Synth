# hdslave Psychic for SP-16

Psychic is a generative synth voice played by two sequencers of eight bits and eight voltages each. The sequencers rewrite their own bits as they run, so a pattern drifts. Save a pattern you like and recall it later.

![The contact sheet: saved and live prints, the selected cell, the punch card and the nine buttons](sheet.png)

## Start playing

1. Unzip the download on your computer. On the USB stick you start DriftOS from, open the `Plugins` folder (make it at the root of the stick if there is none) and drag `Psychic.clap` and the `Psychic` folder into it. If the computer asks, replace the older copies of these two. This guide and the licences are in `Psychic/docs/`. The presets are built in.
2. In DriftOS, open **TRACK MENU** on an unused track. Set **TRACK TYPE** to **PLUGIN**, choose **SELECT PLUGIN → hdslave Psychic**, then tap **OPEN UI**.
3. Press **PLAY**. The sequencers follow the host's tempo and song position. **RUN** at top right shows whether they run. Change it under **SEQ → CLOCK**.

Psychic makes its own notes from the two sequencers. Notes from the pads or MIDI play it too. With Run on, notes 36–43 play SEQ A's eight steps and 44–51 SEQ B's, and each 16 notes higher or lower move them an octave (at most three up and two down). With Run off, a note transposes the voice by its distance from note 60 and strikes it. This has not yet been tried with the SP-16's own pads.

## The screen

The header holds three tabs and, at the right, the clock division, the scale and **RUN** or **STOP**. The eye in the masthead turns once every four beats while the song plays.

- **SHEET** is the pattern: both sequencers as a punch card, and two prints of them on film.
- **VOICE** has the oscillators, mixer, wavefolder, filter, envelopes and output.
- **SEQ** has the clock, each sequencer's settings and their eight voltages.

Tap a tab to switch to it. Push the selector to flip the selected cell's gate on **SHEET**, or go to the next tab on **VOICE** and **SEQ**.

## SHEET

Lanes **A** and **B** each have eight cells. The cells past a lane's length are dimmed.

- **Gate.** Tap the hole at the left of a cell to punch it (gate on) or fill it (gate off).
- **Voltage.** Drag a cell up or down. The blue bar shows its voltage. The whole range is about 160 pixels of travel. Sideways drags do nothing.
- **Select.** Touch a cell, or tap its frame in either print. Turn the selector to move through all 16 cells. Push the selector to flip the selected cell's gate.
- **Play heads.** A bar under a cell marks where each sequencer plays. It flashes on a hit. A small diamond marks each write head.
- **Readout.** The panel at top right names the selected cell and shows its gate, its voltage and its saved voltage.

The encoders follow the selected cell's group of four: **A 1-4**, **A 5-8**, **B 1-4** or **B 5-8**.

**SAVE** prints both lanes onto the **SAVED** film as a negative. The **LIVE** film shows the pattern now. It counts the cells that differ from the saved print and marks them in pink. **RECALL** brings the saved pattern back.

| Button | What it does |
| --- | --- |
| **TRIG** | Fires both envelopes. |
| **ADV** | Moves the stopped play heads one step. |
| **RESET** | Returns the play heads to bit one. |
| **FLIP A**, **FLIP B** | Inverts the gate under that lane's write head. |
| **SHIFT A**, **SHIFT B** | Rotates that lane's pattern one place to the right. |
| **SAVE**, **RECALL** | Stores both lanes, or brings them back. |

Tap a button to press it. A button cannot be dragged.

## VOICE and SEQ

![The OSC bank: six cards on the six encoders](voice-osc.png)

Each tab has a row of banks under the header. Tap a bank, or turn the selector to move through them. The six cards are the six encoders: **K1–K3** on the top row and **K4–K6** below.

- Drag a card **up or right** to raise its value, **down or left** to lower it. The first movement sets the direction. The card keeps the control until you lift your finger, even if you slide off it.
- A continuous value moves across its whole range in about 200 pixels. A stepped value moves one step every 16 pixels.
- Tap a stepped card to step through its values. The last value wraps to the first.
- On a **Bits** card, tap a square to flip that bit. Bits past the lane's length are grey.

![SEQ A: the Bits card and an empty slot](seq-a.png)

| Tab | Bank | K1 | K2 | K3 | K4 | K5 | K6 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| VOICE | OSC | VCO Freq | VCO EG1 Amt | VCO Seq 1 Amt | Mod VCO Freq | Mod VCO EG1 Amt | Mod VCO Seq 2 Amt |
| VOICE | MIX | FM Amt | VCO Level | Mod VCO Level | Ring Mod Level | Noise Level | Noise Tone |
| VOICE | VCW | Fold | Bias | VCW EG1 Amt | VCW Seq 1 Amt | Mod VCO > Fold | Order |
| VOICE | VCF | Cutoff | Resonance | Filter Mode | VCF EG1 Amt | VCF Seq 2 Amt | Mod VCO > Cutoff |
| VOICE | EG/OUT | EG1 Decay | EG2 Decay | EG Trig Mix | Drone | Blend | Volume |
| SEQ | CLOCK | Clock Div | Clock 2 | Swing | Run | Chain Seq | Quantize |
| SEQ | SEQ A | Corrupt 1 | CV Range 1 | Length 1 | Write Head 1 | Bits 1 | |
| SEQ | SEQ B | Corrupt 2 | CV Range 2 | Length 2 | Write Head 2 | Bits 2 | |
| SEQ | A 1-4, A 5-8 | Seq 1 CV 1 (or 5) | CV 2 (or 6) | CV 3 (or 7) | CV 4 (or 8) | | |
| SEQ | B 1-4, B 5-8 | Seq 2 CV 1 (or 5) | CV 2 (or 6) | CV 3 (or 7) | CV 4 (or 8) | | |

The host lists these twelve pages as its remote-control pages, and the encoders follow the page on the screen. The nine buttons are on the SHEET only.

The pictures are 780 × 285 renders from the ARM plug-in under emulation. The host adds its own header and encoder strip. This build has not yet run on an SP-16: touch response, audio load and the sound on the unit still need a hardware test.
