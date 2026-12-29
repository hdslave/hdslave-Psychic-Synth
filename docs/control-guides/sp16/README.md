# hdslave Psychic for SP-16

Psychic is a generative synth voice played by two sequencers of eight bits and eight voltages each. The sequencers rewrite their own bits as they run, so a pattern drifts. Save a pattern you like and recall it later.

![Two pitch lanes and their numbered gate pads. A03 is selected and four steps have changed since SAVE.](pattern.png)

## Start playing

1. Unzip the download on your computer. On the USB stick you start DriftOS from, open the `Plugins` folder (make it at the root of the stick if there is none) and drag `Psychic.clap` and the `Psychic` folder into it. If the computer asks, replace the older copies of these two. This guide and the licences are in `Psychic/docs/`. The presets are built in.
2. In DriftOS, open **TRACK MENU** on an unused track. Set **TRACK TYPE** to **PLUGIN**, choose **SELECT PLUGIN → hdslave Psychic**, then tap **OPEN UI**.
3. Press **PLAY**. The sequencers follow the host's tempo and song position. Tap **RUN** at top right to stop the two sequencers, then **STOP** to start them again. The host transport keeps its own state.

Psychic makes its own notes from the two sequencers. Notes from the pads or MIDI play it too. With Run on, notes 36–43 play SEQ A's eight steps and 44–51 SEQ B's, and each 16 notes higher or lower move them an octave (at most three up and two down). With Run off, a note transposes the voice by its distance from note 60 and strikes it. This has not yet been tried with the SP-16's own pads.

## PATTERN

The mint trace shows lane **A** and the orange trace shows lane **B**. Each dot is a step voltage, from −5 V at the bottom to +5 V at the top. The middle line is zero. The curve connects the steps so you can see the shape of the pattern. The sound still steps between values.

- **EDIT** starts selected. Tap a dot or the plot around it to select a step. Drag up or down to change its voltage. The full range takes 160 pixels of travel. A sideways drag leaves the pitch alone.
- **DRAW** lets you write a whole lane in one stroke. Touch the plot at the pitch you want, then sweep across it in either direction. Fast strokes fill the steps in between. Your finger stays assigned to the lane where it started. Tap **EDIT** to return to fine control. Leaving the page or loading a sound also turns off Draw.
- **Gates** work the same in both modes. Tap a numbered pad below the curve to switch the gate on or off. A filled pad and solid dot mean on. Steps past the lane length are dimmed.
- **Selection** has a white frame. Turn the selector to step through all 16 positions. Push to flip the gate. Knobs 1–4 follow the selected group of steps, **A 1-4**, **A 5-8**, **B 1-4** or **B 5-8**. Knobs 5 and 6 adjust that lane’s CV range and length.
- **Playback** lights a bar above each playing step. It flashes on a hit. Diamonds inside the gate pads mark the write heads. Both heads can share a step in a chained pattern.
- **Shortcuts** take you straight to the relevant bank. Tap the **A** or **B** label at left to edit length, corruption, range, write head and gates. Tap the clock or scale above the plot for **SEQ → CLOCK**. The eye turns once every four beats during playback.

### Compare a pattern

Tap **SAVE** to keep both lanes. Change some pitches or gates. A pink square marks each changed step, and the panel at right shows the selected step’s saved voltage and gate.

Press and hold **HOLD TO COMPARE** to see the saved lanes in pink while the live sequence keeps playing. Lift to return to the live view. Tap **RECALL** to bring the saved sequence back into the sound.

![Holding the saved pattern on screen while the live values stay in memory](saved.png)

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

![The OSC bank and its six encoders](voice-osc.png)

Tap **VOICE** to shape the sound or **SEQ** to set up the sequencers. Tap a bank below the header or turn the selector to move between banks. Push the selector to move to the next tab.

Each of the six vertical strips lines up with a knob. **Read the parameter names in the DriftOS knob row** below the editor. The first strip on the left follows knob 1, the last strip on the right follows knob 6.

The small plots above the faders illustrate how each control works. In the sequence plots, each bar shows one of the eight voltages. On the step pages a white mark picks out the step you are editing.

- **Drag a fader vertically** to move it with your finger. For smaller adjustments on continuous controls, start above the fader or drag sideways. Up or right raises the value. Down or left lowers it. The first movement sets the direction and keeps that strip selected until you lift.
- **Tap a stepped control** to cycle its values, or drag it one step per 16 pixels. A tap at the last value wraps to the first.
- **Tap a numbered gate** in the fifth strip on SEQ A or SEQ B to flip that bit. The sixth strip sets Clock Div on A and Clock 2 on B.
- On the four **step pages**, the first four strips set individual voltages. The final two set the CV range and length of the same lane, so you can change the span or shorten a pattern without switching pages.

![SEQ A with eight gate pads and the live pattern](seq-a.png)

![The first four steps of A, CV range and length in the DriftOS knob row](steps.png)

| Tab | Bank | K1 | K2 | K3 | K4 | K5 | K6 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| VOICE | OSC | VCO Freq | VCO EG1 Amt | VCO Seq 1 Amt | Mod VCO Freq | Mod VCO EG1 Amt | Mod VCO Seq 2 Amt |
| VOICE | MIX | FM Amt | VCO Level | Mod VCO Level | Ring Mod Level | Noise Level | Noise Tone |
| VOICE | VCW | Fold | Bias | VCW EG1 Amt | VCW Seq 1 Amt | Mod VCO > Fold | Order |
| VOICE | VCF | Cutoff | Resonance | Filter Mode | VCF EG1 Amt | VCF Seq 2 Amt | Mod VCO > Cutoff |
| VOICE | EG/OUT | EG1 Decay | EG2 Decay | EG Trig Mix | Drone | Blend | Volume |
| SEQ | CLOCK | Clock Div | Clock 2 | Swing | Run | Chain Seq | Quantize |
| SEQ | SEQ A | Corrupt 1 | CV Range 1 | Length 1 | Write Head 1 | Bits 1 | Clock Div |
| SEQ | SEQ B | Corrupt 2 | CV Range 2 | Length 2 | Write Head 2 | Bits 2 | Clock 2 |
| SEQ | A 1-4, A 5-8 | Seq 1 CV 1 (or 5) | CV 2 (or 6) | CV 3 (or 7) | CV 4 (or 8) | CV Range 1 | Length 1 |
| SEQ | B 1-4, B 5-8 | Seq 2 CV 1 (or 5) | CV 2 (or 6) | CV 3 (or 7) | CV 4 (or 8) | CV Range 2 | Length 2 |

The host lists these twelve pages as its remote-control pages, and the encoders follow the page on the screen. The nine performance buttons stay on PATTERN.

The PATTERN pictures come from the ARM plug-in under emulation. VOICE and SEQ show the DriftOS desktop preview with the SP-16 Classic theme, including the knob row. Touch response, audio load and the sound on the SP-16 still need a hardware test.
