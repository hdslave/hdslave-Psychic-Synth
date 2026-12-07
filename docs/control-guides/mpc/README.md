# Psychic controls on MPC Sample

Edit the voltages and gate bits of two sequencers, then route them into FM, wavefolding and filtering.

Interface version **0.3.1**. Plus from Contact Sheet opens parameter pages. Use Minus or Plus for groups. The wheel selects a row and Push edits it.

[![Psychic on MPC Sample with labeled controls](overview.webp)](overview.webp)

<details>
<summary>Read the image labels as text</summary>

**Compare two lanes and edit a cell**

| Control | What it does |
| --- | --- |
| Saved pattern | Compare the stored snapshot with the live pattern. Save captures both lanes. |
| Lane A and B | Turn the wheel to a cell and push to open its voltage and gate editor. |
| Shift and save | Select an action below the grid and push to rotate a lane, save or recall. |
| Selected cell | The header identifies the currently selected lane and step. |
| Live trace | Watch the running pattern change as you increase corruption. |
| Corruption and clock | K1 and K2 vary lane A and B corruption. K3 changes the clock division. |

**Adjust one cell**

| Control | What it does |
| --- | --- |
| Saved cell | The left readout provides a reference when a saved pattern exists. |
| Step voltage | K1 sets this cell’s voltage. The meter shows its place in the available range. |
| Lane length | K2 sets how many steps this lane uses before repeating. |
| Live cell | Push the wheel to toggle its gate. Turn the wheel to move to another cell. |
| Lane pattern | The small bits show this cell in the context of the other seven steps. |
| Back to the sheet | Press Minus to return to the two-lane pattern view. |

</details>

## Parameter sheets

[Contact Sheet through Lane A voltages](#controls-01) · [Lane B through Mod VCO](#controls-02) · [Mixer through Output](#controls-03) · [Patch](#controls-04)

<a id="controls-01"></a>

## Contact Sheet through Lane A voltages

[![Psychic control assignments for Contact Sheet, Sequencer, Lane A, Lane A voltages](controls-01.webp)](controls-01.webp)

<details>
<summary>Read the image labels as text</summary>

**Contact Sheet**

| Control | What it does |
| --- | --- |
| How to use it | Select a cell and push to edit it. Push Shift A or Shift B to rotate a lane. Save stores both lanes and Recall restores them. |
| K1 · Corrupt 1 | Set the chance of rewriting a bit in this lane. |
| K2 · Corrupt 2 | Set the chance of rewriting a bit in this lane. |
| K3 · Clock Div | Choose the musical interval between sequencer steps. |

**Sequencer**

| Control | What it does |
| --- | --- |
| How to use it | Push Trigger to fire both envelopes, Advance to move the stopped play heads, or Reset to return them to bit one. |
| K1 · Clock Div | Choose the musical interval between sequencer steps. |
| K2 · Run | Enable or stop sequencer playback. |
| K3 · Quantize | Snap pitches to the selected tuning or scale. |
| K2 · Chain Seq | Join the two lanes for a longer sequence. |
| K3 · Swing | Delay the second step of each pair to add swing. |

**Lane A**

| Control | What it does |
| --- | --- |
| How to use it | Bit Flip inverts the gate under lane A’s write head. Bit Shift rotates its pattern one place to the right. |
| K1 · Corrupt 1 | Set the chance of rewriting a bit in this lane. |
| K2 · CV Range 1 | Set the span of pitch voltage produced by this lane. |
| K3 · Length 1 | Set how many cells this lane cycles through. |
| K2 · Bits 1 | Edit the lane’s on/off gate pattern. |
| K3 · Write Head 1 | Offset the write head from the playing step. |

**Lane A voltages**

| Control | What it does |
| --- | --- |
| How to use it | Plus from Contact Sheet opens parameter pages. Use Minus or Plus for groups. The wheel selects a row and Push edits it. |
| K1 · Seq 1 CV 1 | Set the stored voltage for this cell in the lane. |
| K2 · Seq 1 CV 2 | Set the stored voltage for this cell in the lane. |
| K3 · Seq 1 CV 3 | Set the stored voltage for this cell in the lane. |
| K1 · Seq 1 CV 4 | Set the stored voltage for this cell in the lane. |
| K2 · Seq 1 CV 5 | Set the stored voltage for this cell in the lane. |
| K3 · Seq 1 CV 6 | Set the stored voltage for this cell in the lane. |
| K2 · Seq 1 CV 7 | Set the stored voltage for this cell in the lane. |
| K3 · Seq 1 CV 8 | Set the stored voltage for this cell in the lane. |

</details>

<a id="controls-02"></a>

## Lane B through Mod VCO

[![Psychic control assignments for Lane B, Lane B voltages, VCO, Mod VCO](controls-02.webp)](controls-02.webp)

<details>
<summary>Read the image labels as text</summary>

**Lane B**

| Control | What it does |
| --- | --- |
| How to use it | Bit Flip inverts the gate under lane B’s write head. Bit Shift rotates its pattern one place to the right. |
| K1 · Corrupt 2 | Set the chance of rewriting a bit in this lane. |
| K2 · CV Range 2 | Set the span of pitch voltage produced by this lane. |
| K3 · Length 2 | Set how many cells this lane cycles through. |
| K2 · Bits 2 | Edit the lane’s on/off gate pattern. |
| K3 · Write Head 2 | Offset the write head from the playing step. |

**Lane B voltages**

| Control | What it does |
| --- | --- |
| How to use it | Plus from Contact Sheet opens parameter pages. Use Minus or Plus for groups. The wheel selects a row and Push edits it. |
| K1 · Seq 2 CV 1 | Set the stored voltage for this cell in the lane. |
| K2 · Seq 2 CV 2 | Set the stored voltage for this cell in the lane. |
| K3 · Seq 2 CV 3 | Set the stored voltage for this cell in the lane. |
| K1 · Seq 2 CV 4 | Set the stored voltage for this cell in the lane. |
| K2 · Seq 2 CV 5 | Set the stored voltage for this cell in the lane. |
| K3 · Seq 2 CV 6 | Set the stored voltage for this cell in the lane. |
| K2 · Seq 2 CV 7 | Set the stored voltage for this cell in the lane. |
| K3 · Seq 2 CV 8 | Set the stored voltage for this cell in the lane. |

**VCO**

| Control | What it does |
| --- | --- |
| How to use it | Plus from Contact Sheet opens parameter pages. Use Minus or Plus for groups. The wheel selects a row and Push edits it. |
| K1 · VCO Freq | Tune the main sine oscillator. |
| K2 · VCO EG1 Amt | Set the amount and direction of envelope 1 pitch sweep. |
| K3 · VCO Seq 1 Amt | Apply lane A’s voltage to pitch. QTZ gives tuned intervals. |

**Mod VCO**

| Control | What it does |
| --- | --- |
| How to use it | Plus from Contact Sheet opens parameter pages. Use Minus or Plus for groups. The wheel selects a row and Push edits it. |
| K1 · Mod VCO Freq | Tune the modulation oscillator. |
| K2 · Mod VCO EG1 Amt | Sweep the modulator’s pitch with envelope 1. |
| K3 · Mod VCO Seq 2 Amt | Apply lane B’s step voltage to the modulation oscillator. |
| K3 · FM Amt | Use the modulator to bend the main oscillator’s frequency. |

</details>

<a id="controls-03"></a>

## Mixer through Output

[![Psychic control assignments for Mixer, Wavefolder, Filter, Envelopes, Output](controls-03.webp)](controls-03.webp)

<details>
<summary>Read the image labels as text</summary>

**Mixer**

| Control | What it does |
| --- | --- |
| How to use it | Plus from Contact Sheet opens parameter pages. Use Minus or Plus for groups. The wheel selects a row and Push edits it. |
| K1 · VCO Level | Mix in the main oscillator. |
| K2 · Mod VCO Level | Mix in the modulation oscillator. |
| K3 · Ring Mod Level | Mix in the product of both oscillators for metallic overtones. |
| K2 · Noise Level | Set the noise contribution to the mix. |
| K3 · Noise Tone | Adjust the color of the noise source. |

**Wavefolder**

| Control | What it does |
| --- | --- |
| How to use it | Plus from Contact Sheet opens parameter pages. Use Minus or Plus for groups. The wheel selects a row and Push edits it. |
| K1 · Fold | Increase wavefolding to add harmonics. |
| K2 · Bias | Offset the wavefolder input to change harmonic symmetry. |
| K3 · VCW EG1 Amt | Sweep the amount of wavefolding with envelope 1. |
| K3 · VCW Seq 1 Amt | Use lane A’s step voltage to change wavefolding. |

**Filter**

| Control | What it does |
| --- | --- |
| How to use it | Plus from Contact Sheet opens parameter pages. Use Minus or Plus for groups. The wheel selects a row and Push edits it. |
| K1 · Cutoff | Move the filter’s cutoff frequency. |
| K2 · Resonance | Emphasize frequencies around the cutoff. |
| K3 · Filter Mode | Blend between the available filter responses. |
| K2 · VCF EG1 Amt | Sweep filter cutoff with envelope 1. |
| K3 · VCF Seq 2 Amt | Use lane B’s step voltage to sweep cutoff. |

**Envelopes**

| Control | What it does |
| --- | --- |
| How to use it | Plus from Contact Sheet opens parameter pages. Use Minus or Plus for groups. The wheel selects a row and Push edits it. |
| K1 · EG1 Decay | Set the decay time of the first envelope. |
| K2 · EG2 Decay | Set the decay time of the second envelope. |
| K3 · EG Trig Mix | Set the balance of the two sequencers’ envelope triggers. |

**Output**

| Control | What it does |
| --- | --- |
| How to use it | Plus from Contact Sheet opens parameter pages. Use Minus or Plus for groups. The wheel selects a row and Push edits it. |
| K1 · Order | Route the folder and filter in parallel or in either series order. |
| K2 · Blend | Crossfade the wavefolder and filter output paths. |
| K3 · Volume | Set the final output level. |

</details>

<a id="controls-04"></a>

## Patch

[![Psychic control assignments for Patch](controls-04.webp)](controls-04.webp)

<details>
<summary>Read the image labels as text</summary>

**Patch**

| Control | What it does |
| --- | --- |
| How to use it | Plus from Contact Sheet opens parameter pages. Use Minus or Plus for groups. The wheel selects a row and Push edits it. |
| K1 · Clock 2 | Clock lane B from lane A or give it its own rhythmic division. |
| K2 · Mod VCO > Fold | Modulate the wavefolder with the modulation oscillator. |
| K3 · Mod VCO > Cutoff | Modulate filter cutoff with the modulation oscillator. |
| K3 · Drone | Hold the amplitude stages open for a sustained sound. |

</details>

[Back to the project README](../../../README.md)
