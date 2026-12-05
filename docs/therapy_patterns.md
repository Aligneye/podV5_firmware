# Therapy patterns (v1.5)

The pod has five therapy patterns, picked by [`therapy.cpp`](../src/therapy.cpp). Each one has a different rhythm, so the user can tell them apart, and each is based on published findings about vibration and touch.

**Evidence level:** these patterns are *evidence-informed*, not *clinically validated*. The cited studies used different devices, body sites and frequencies. No study has tested these patterns on this pod. Proving that AlignEye therapy works needs our own study (see [Validation still needed](#validation-still-needed)). Marketing and app text must not claim clinical effectiveness.

## Session structure

- Sessions last 10, 20 or 30 minutes and play 10, 20 or 30 patterns of 1 minute each.
- **Order:** random every session, with all five patterns equally likely.
  - Each pattern plays 2, 4 or 6 times in a 10-, 20- or 30-minute session.
  - The same pattern never plays twice in a row.
- **Intensity** scales strength: Low 50%, Mid 75%, High 100%. Any vibration is kept at a minimum duty of 120/255 or above, because below that the motor doesn't start and the user feels nothing.

## The five patterns

| ID | Name | Rhythm | Based on |
|---|---|---|---|
| 16 | Breath Pacer | Smooth 5 s rise, then 5 s fall (6 cycles/min) | Paced breathing |
| 17 | Calm Heartbeat | Lub-dub double tap, slowing from 66 to 54 beats/min | Slow heartbeat-like touch |
| 18 | Relief Pulse | Strong 3 s burst, then 1 s rest | Gate control of pain |
| 19 | Rhythmic Tap | 8 quick taps (about 3 per second), then 2 s rest | Percussive, massage-like touch |
| 20 | Rising Pulse | 5 pulses getting stronger, then 2 s rest | Changing stimulus to stay noticeable |

### 16 Breath Pacer: relaxation through slow breathing

- **Pattern:** the vibration swells up for 5 s (breathe in) and fades for 5 s (breathe out). That is 0.1 Hz, or 6 breaths per minute.
- **Why:** breathing at about 6 per minute is the standard rate in heart-rate-variability (cardiac coherence) training.
- **Evidence:** a study that guided breathing at this exact timing (5 s in, 5 s out) found haptic guidance useful for reaching cardiac coherence [1]. Other wearable and in-seat vibration pacers have slowed users' breathing [2].
- **Caveat:** the user has to follow the rhythm. The app should explain this pattern as "breathe with the vibration."

### 17 Calm Heartbeat: lower stress arousal

- **Pattern:** a strong tap followed by a weaker tap ("lub-dub"). The tempo slows from 66 to 54 beats per minute over the 1-minute pattern.
- **Why:** a heartbeat-like vibration slower than the user's resting heart rate is associated with calm.
- **Evidence:** in a single-blind controlled study, a wrist device giving a slow heartbeat-like vibration lowered skin-conductance stress responses and self-reported anxiety before public speaking [3].
- **Caveat:** that was one small study, on the wrist.

### 18 Relief Pulse: pain modulation

- **Pattern:** full-strength 3 s bursts with 1 s rests.
- **Why:** strong, high-frequency vibration activates touch (A-beta) nerve fibres. These reduce the pain signals passed on at the spinal cord, which is the "gate control" mechanism. A review found this works best at 100–250 Hz [4]. Small clinical studies found vibration reduced pain during injections [5].
- **Caveat:** whether this pod reaches that range is unknown. In an eccentric-rotating-mass (ERM) motor, frequency rises with strength [6], so full strength is the pod's highest frequency, but the motor's actual Hz has not been measured (see below). Most supporting studies are small.

### 19 Rhythmic Tap: massage-like texture

- **Pattern:** 8 quick taps of 120 ms each, then a 2 s rest.
- **Why:** this gives a percussive feel that is clearly different from the smooth patterns. Short, separated stimuli also avoid the fading caused by steady vibration (see the design rules below).
- **Evidence:** weak. This pattern is for comfort and variety. It carries no therapeutic claim.

### 20 Rising Pulse: activation cue

- **Pattern:** 5 pulses at increasing strength (150 → 255), then a 2 s rest.
- **Why:** a stimulus that keeps changing stays noticeable. The rising steps feel energising, which balances the calming patterns.
- **Evidence:** weak, based only on the same adaptation principle. No therapeutic claim.

## Design rules (why the old patterns were replaced)

The v1.4 set had 14 patterns, and many felt the same. Two of them (Muscle Act and Rev Ramp) were near-constant vibration for their full 2 minutes (v1.4 patterns ran 2 minutes each; v1.5 patterns run 1 minute). Two findings drove the redesign.

1. **Steady vibration fades.** When vibration is held on the skin, the detection threshold rises over about 1.5–2 minutes, and long stimulation keeps reducing sensitivity [7]. Every new pattern therefore pauses within 1–2 seconds.
2. **An ERM motor can't change pitch alone.** Its frequency and strength are locked together [6]. The only way to make patterns feel different is through rhythm and timing. So each new pattern has its own rhythm, and patterns with similar rhythms were dropped.

## Validation still needed

1. **Measure the motor.** At duties of 120, 180 and 255, find its frequency (Hz) and strength, using a phone accelerometer app or a lab accelerometer. This shows whether Relief Pulse reaches the 100–250 Hz range.
2. **Check the minimum felt duty.** Confirm that 120 is felt reliably on the body sites we target. Tune `THERAPY_MIN_FELT_DUTY` in `motor.cpp` if not.
3. **Run a user study.** Compare active therapy with a sham (device worn but off, or very weak) and measure:
   - Pain on a 0–10 scale
   - Perceived stress or anxiety
   - Heart-rate variability for the Breath Pacer and Calm Heartbeat patterns
   - Comfort
4. **Body placement.** Every cited study used a single placement (wrist, face or seat). Feel and effect may differ on the back, neck or limbs, so test each placement the product will support.

## App changes needed

- **Pattern IDs** are now 16–20 and arrive in the therapy plan (`seq`) and live packet (`pid`). The app needs names for these five IDs.
- **Old IDs (0–13):** old session history still contains them, so the app should keep their names for display.
- **No reuse:** IDs are never reused, and new patterns get 21 and above.

## Sources

1. [Haptic, visual and visuo-haptic breathing guidance for cardiac coherence (PMC10181630)](https://pmc.ncbi.nlm.nih.gov/articles/PMC10181630)
2. [Just Breathe: in-car haptic breathing guidance (Stanford)](https://med.stanford.edu/content/dam/sm/pervasivewellbeingtech/documents/JustBreathe.pdf); [VibroAffect vibrotactile breathing pacer (Stanford)](https://wehab.stanford.edu/research/vibroaffect)
3. [Azevedo et al. 2017, *The calming effect of a new wearable device during the anticipation of public speech*, Scientific Reports 7:2285](https://pmc.ncbi.nlm.nih.gov/articles/pmid/28536417)
4. [Review: localized vibration and pain, gate control with A-beta fibres at 100–250 Hz (PubMed 35102735)](https://pubmed.ncbi.nlm.nih.gov/35102735/); [review of vibration analgesia mechanisms (PMC9980599)](https://pmc.ncbi.nlm.nih.gov/articles/PMC9980599)
5. [Using a vibration device to ease pain during facial needling and injection (PMC4750366)](https://www.ncbi.nlm.nih.gov/pmc/articles/PMC4750366/)
6. [Precision Microdrives: limits of vibration frequency for miniature vibration motors](https://www.precisionmicrodrives.com/the-limits-of-vibration-frequency-for-miniature-vibration-motors); [TI: haptics, ERM vs LRA](https://ti.com/lit/pdf/sloa194)
7. [Vibrotactile stimulus duration threshold and Pacinian sensitivity (PMC11814341)](https://www.ncbi.nlm.nih.gov/pmc/articles/PMC11814341/); [Time course and action spectrum of vibrotactile adaptation](https://scilit.com/publications/7cb0fa1974d955103c0959b98139d7f2)
8. Focal muscle vibration (not used as a pattern; it needs a set 75–120 Hz frequency and 0.2–1 mm amplitude that this motor can't be shown to deliver): [Fattorini et al. systematic review (PMC8167707)](https://www.ncbi.nlm.nih.gov/pmc/articles/PMC8167707/); [Frontiers in Neurology 2025](https://www.frontiersin.org/articles/10.3389/fneur.2025.1579118/full)
