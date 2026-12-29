# hdslave Psychic for SP-16

Psychic has one voice and two eight-step sequencers. A can move the main pitch and the wavefolder. B can move the second oscillator and filter. Either lane can trigger the voice. Start with a repeating loop, then raise Corrupt to let the notes or gates change as it plays.

![Two pitch lanes and their numbered gate pads. A03 is selected and four steps have changed since SAVE.](pattern.png)

## Start playing

1. Unzip the download on your computer. On the USB stick you start DriftOS from, open the `Plugins` folder (make it at the root of the stick if there is none) and drag `Psychic.clap` and the `Psychic` folder into it. If the computer asks, replace the older copies of these two. This guide and the licences are in `Psychic/docs/`. The presets are built in.
2. In DriftOS, open **TRACK MENU** on an unused track. Set **TRACK TYPE** to **PLUGIN**, choose **SELECT PLUGIN → hdslave Psychic**, then tap **OPEN UI**.
3. Press **PLAY**. The sequencers follow the host's tempo and song position. Tap **RUN** at top right to stop the two sequencers, then **STOP** to start them again. The host transport keeps its own state.

Psychic makes its own notes from the two sequencers. Notes from the pads or MIDI play it too. With Run on, notes 36–43 play SEQ A's eight steps and 44–51 SEQ B's, and each 16 notes higher or lower move them an octave (at most three up and two down). With Run off, a note transposes the voice by its distance from note 60 and strikes it. Hold two keys and release the newer one to return to the first. Let go of the last key and the next strike returns to the pattern. A fading hit keeps its pitch. Drone follows the release immediately.

**Stop and silence** · All Notes Off (CC 123) releases the keys and lets tails ring. All Sound Off (CC 120) also cuts the envelopes and Drone. Tap the current bank again to bring its six controls back to the hardware knobs. These changes have been checked in the test host. Physical pad testing is pending.

## Follow a sound in FLOW

Tap **FLOW** while the pattern plays. The six encoders stay on the bank you came from. Try changing one while watching the map. Tap **BACK** to return, or tap a block to open its controls. The selector also closes the map without editing a step.

![A sends seven semitones to the sine oscillator and increases Fold. B lowers both the modulator pitch and cutoff. The mixer feeds two paths into Blend.](flow.png)

**Read a row from left to right.** The white outline is the playhead. **HELD** is the voltage the voice is using. In the example, A holds +3 V. At a range of one octave, that is 7.2 semitones. The Major scale snaps it to seven. With full pitch depth, the sine oscillator moves up seven semitones. A also increases Fold by 8.8 percentage points.

| Tap | What changes |
| --- | --- |
| **A** or **B** | Edit that sequencer's gates, loop length, voltage range and random changes. A lit gate updates the voltage. A dark gate leaves it alone. |
| **Sine pitch** or **Mod pitch** | A moves the main sine oscillator. B moves the triangle oscillator, which can bend the sine through FM even with its own mixer level down. |
| **Fold** or **Cutoff** | A can add or remove harmonics through the wavefolder. B can move the filter. |
| **Gate mix**, **EG1** or **EG2** | Both lanes can fire both envelopes. At 50/50, each gate hits at half strength. Coincident gates hit at full strength. Each EG1 amount sets how far pitch or tone moves and in which direction. EG2 shapes loudness unless Drone holds the voice open. |
| **Mixer**, either audio path, **Blend** or **Volume** | Follow the audio along the bottom. In the example you hear 35% of the folded sound and 65% of that same sound after filtering. The upper path ends at Fold and the lower path at Filter. |

The short bars under the four destinations show modulation depth. **Depth off** means the route is disconnected. **+0.0 st** means it's connected and contributing zero semitones right now. The numbers show the contribution of that lane alone, including keyboard or pad transposition. The two envelope bars follow the voice. Mix percentages and Volume show control settings.

**Try it.** Start with INIT. Open **VOICE → OSCILLATORS**, then tap **FLOW**. Turn knob 3 down. The A playhead keeps moving as the pitch steps shrink. At zero, A can still fire the envelopes. Tap **Fold** and raise knob 4 to make A change the tone on each active step.

## PATTERN

The mint trace shows lane **A** and the orange trace shows lane **B**. Each dot is a step voltage, from −5 V at the bottom to +5 V at the top. The middle line is zero. A staircase shows which voltages the loop will hold. A hollow dot shows the stored voltage of an off step. A dotted line connects it to the voltage held from the last lit step. When a loop has no lit steps, there is no staircase.

Tap a step to see its voltage and interval in semitones (**st**) after CV Range and Quantize, before pitch depth or transposition. An off step reads **Holds previous**. A step past Length reads **Outside loop**. The two live held voltages appear below until you save a comparison. You can always see them in **FLOW**. The staircase previews the repeating pattern. A pad can override the held voltage, and Corrupt can rewrite a step after it sounds.

- **EDIT** starts selected. Tap a dot or the plot around it to select a step. Drag up or down to change its voltage. The full range takes 160 pixels of travel. A sideways drag leaves the pitch alone.
- **DRAW** connects all the stored voltages with a smooth curve so you can write a whole lane in one stroke. Gates stay as they were. Touch the plot at the pitch you want, then sweep across it in either direction. Fast strokes fill the steps in between. Your finger stays assigned to the lane where it started. Tap **EDIT** to return to fine control. Leaving the page, loading a sound or deactivating the plug-in returns you to **EDIT**. If you load a sound mid-stroke, lift your finger and touch again to edit it.
- **Gates** work the same in both modes. Tap a numbered pad below the plot to switch the gate on or off. A colored line beneath the number marks an active gate. Steps past the lane length are dimmed.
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
| **ADV** | Moves both heads one step without striking the envelopes while the sequencers are stopped. |
| **RESET** | Sets up both playheads to play step one on the next clock. |
| **FLIP A**, **FLIP B** | Inverts the gate under that lane's write head. |
| **SHIFT A**, **SHIFT B** | Rotates that lane right. With Chain on, SHIFT A rotates the whole loop and SHIFT B moves the B head one step ahead. B keeps this offset when playback loops. |
| **SAVE**, **RECALL** | Stores both lanes, or brings them back. |

Tap a button to press it. A button cannot be dragged.

## VOICE and SEQ

![The OSC bank and its six encoders](voice-osc.png)

Tap **VOICE** to shape the sound or **SEQ** to set up the sequencers. Tap a bank below the header or turn the selector to move between banks. Push the selector to move to the next tab.

**Read the parameter names in the DriftOS knob row** below the editor. Each of the six equal strips follows the knob beneath it, from knob 1 on the left to knob 6 on the right. The white mark shows the center of each fader. On older DriftOS builds the outer labels sit farther out, but the knob order is the same.

Look above each plot to see what the fader controls. The line below the fader describes the current setting. Touch the fader to replace the plot with the exact value. Both lines stay visible as you drag. Lift your finger to see the plot again. On the step pages, the bars show stored voltages and a white mark picks out the step.

- **A > sine** and **B > mod** set pitch depth. **QTZ** passes the full intervals. Turning down shrinks them even when the sequencer is quantized.
- **EG1 > sine** and **EG1 > mod** describe the beginning of a note. A positive amount starts high and falls back to pitch. A negative amount starts low and rises back.
- **Randomize** shows what Corrupt can change. Up to halfway it can rewrite active voltages. Above halfway it can flip gates too. **Flip target** follows the actual write head, including when it crosses into the other lane with Chain on.

- **Drag a fader vertically** to move it with your finger. For smaller adjustments on continuous controls, start above the fader or drag sideways. Up or right raises the value. Down or left lowers it. The first movement sets the direction and keeps that strip selected until you lift.
- **Tap a stepped control** to cycle its values, or drag it one step per 16 pixels. A tap at the last value wraps to the first.
- **Tap a numbered gate** in the fifth strip on SEQ A or SEQ B to switch it on or off. The count below the pads includes only gates within the loop. The sixth strip sets Clock Div on A and Clock 2 on B.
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

The PATTERN and FLOW pictures come from the ARM plug-in under emulation. VOICE and SEQ show the DriftOS desktop preview with the SP-16 Classic theme, including the knob row. Touch response, audio load and the sound on the SP-16 still need a hardware test.
