# SANE user manual

_Beta. This manual grows with SANE._

SANE checks stems against the mix they came from. Use it to find out whether a set of stems (from a stem separator, or exported from a session) adds back up to the original mix, and where it doesn't.

## Contents

- [Installing](#installing)
- [Setting up](#setting-up)
- [The window at a glance](#the-window-at-a-glance)
- [Summary line](#summary-line)
- [Spectrum view](#spectrum-view)
- [Phase view](#phase-view)
- [Transients view](#transients-view)
- [Checking a single stem](#checking-a-single-stem)
- [Capture bar](#capture-bar)
- [Messages](#messages)
- [Troubleshooting](#troubleshooting)

## Installing

SANE comes as a VST3 plug-in for Windows, and as an Audio Unit (for Logic Pro) and a VST3 plug-in for macOS. Every DAW needs to be able to send a track to a plug-in's sidechain input.

### Windows

You need:
- Windows 10 or 11, 64-bit.
- A DAW that loads 64-bit VST3 plug-ins.
- A graphics driver that supports OpenGL 2.0 or later. Almost every computer from the last ten years has one. Without it, SANE's window stays empty (see [Messages](#messages)).

To install:
1. Close your DAW.
2. Copy the **SANE.vst3** folder into `C:\Program Files\Common Files\VST3`. Windows asks for administrator permission. If you can't give it, use `%LOCALAPPDATA%\Programs\Common\VST3` instead, and add that folder to your DAW's VST3 folders.
3. Start your DAW and let it scan for new plug-ins.

To uninstall, delete the SANE.vst3 folder.

### macOS

You need macOS 10.15 or later, on an Apple Silicon or Intel Mac. The Mac version hasn't been tried in Logic yet, so reports are especially welcome.

To install:
1. Quit your DAW.
2. In Finder, choose **Go > Go to Folder** and open `~/Library/Audio/Plug-Ins`. Copy **SANE.component** into its **Components** folder (this is the one Logic uses), and **SANE.vst3** into its **VST3** folder for other DAWs.
3. The beta isn't approved by Apple yet, so macOS blocks it until you clear its download flag once. The read-me in the download has the line to paste into Terminal.
4. Start your DAW. Logic lists SANE under **Audio Units > blaakee95**. If Logic says it failed validation, open **Logic Pro > Settings > Plug-in Manager**, select SANE and click **Reset & Rescan Selection**.

**In Logic,** SANE's sidechain is the **Side Chain** menu at the top of its plug-in window: choose the track with the original mix there.

To uninstall, delete SANE.component and SANE.vst3 from those folders.

### Which version you have

The version is shown at the top right of SANE's window. Mention it when you [report a problem](https://github.com/blaakee95/Spectral-Analysis-Null-Evaluator/issues).

## Setting up

SANE listens to two things:

- **Main input: the stems.** Insert SANE on the track the stems play through.
- **Sidechain: the reference.** Send the original mix to SANE's sidechain input.

Your DAW lists the plugin as **SANE** by **blaakee95**, and SANE's inputs as **Stems** and **Reference**.

1. Route all the stem tracks to one group or bus track, and insert SANE on it, **first in the chain**. Leave the group's fader at 0 dB.
2. Put the original mix on its own track and route it to **SANE's sidechain input**.
3. Turn off that track's send to the master, or you'll hear the mix twice.

You hear the stems, unchanged. SANE only watches.

Good to know:
- Effects on the stem bus **after** SANE don't affect what it shows. Effects **before** it do.
- An effect with delay on only one of the two tracks (a lookahead limiter, for example) shows up as a timing difference.
- SANE hears the stems added together. It shows *that* and *where* they differ from the mix, but not *which* stem is responsible. To check stems one at a time, see [Checking a single stem](#checking-a-single-stem).

## The window at a glance

From top to bottom:

| Part | What it's for |
|---|---|
| **View tabs:** Spectrum, Phase, Transients | Click to switch views |
| **Mid / Side** | Switches what every view and the summary line listen to (see below) |
| **Version** (top right) | Which build of SANE this is. Mention it when you report a problem |
| **Level / Residual / Fit** (Spectrum view only, at the right of its legend) | Switches what the Spectrum view compares |
| **Summary line** | The overall result in a few numbers, the same in every view |
| **The view**, with a legend above it | The detail |
| **History strip** | The last few seconds of the view, so you can see what just went by |
| **Capture bar** | Freeze the last 30 seconds and study them |

**Mid / Side.** SANE normally listens to the **Mid**: left and right added together, what you'd hear in mono. **Side** listens to the difference between left and right instead: the stereo width, reverb and anything panned. Some problems only show up there, such as stems whose stereo image is narrower or wider than the mix, or a channel that's been flipped. Switching clears the live views and the summary line, which then start over. A snapshot remembers both, so you can capture a moment and flip between Mid and Side on it.

The colours mean the same thing in every view:

| Colour | Meaning |
|---|---|
| Gray | the reference (sidechain) |
| Yellow | the stems (main input) |
| Red | the stems are louder or sharper than the reference |
| Blue | the stems are quieter or softer |
| Orange | what's left over when the stems and the reference don't cancel |

## Summary line

The line above the view sums up the last 10 seconds of playback, for example:

**Last 10 s:  Level +2.50 dB   Left over −29.2 dB   Fit +2.5 dB   Timing +0 smp (+0.00 ms)   Polarity normal**

| Figure | What it tells you | Good result (all the stems) |
|---|---|---|
| **Level** | How loud the stems are against the mix overall: louder (+) or quieter (−). Red or blue when it's half a dB or more. | 0 dB |
| **Left over** | How much of the mix the stems don't account for, once their level is allowed for. The lower the number, the closer the match. | as low as possible |
| **Fit** | Whether the stems hold their own sound and nothing else. With all the stems it reads about the same as Level; it's mainly for [checking a single stem](#checking-a-single-stem). | same as Level |
| **Timing** | Whether the stems are late (+) or early (−). Red when they aren't in time. | 0 |
| **Polarity** | INVERTED (in red) means the stems are upside down relative to the mix. | normal |

**How to read it:**
- Any red in Timing or Polarity is a routing or export problem. Fix it before judging anything else: an offset of even a sample spoils Left over and Fit (see [Troubleshooting](#troubleshooting)).
- If **Level** is off, fix the gain first.
- **Left over** is then what's wrong with the stems themselves: separation artifacts, missing parts, smeared timing.

It keeps showing the last result when you stop playback. While you're in a snapshot, it covers the whole snapshot. It shows `--` until there's something to compare.

## Spectrum view

**What you see:** the mix's frequency content as a gray area, and the stems' as a yellow line, from low (left) to high (right). Below it, the history strip shows the same thing over the last several seconds, with time running left to right and low frequencies at the bottom.

**Controls:** the **Level / Residual / Fit** switch at the right of the legend, and the mouse:

- **Hover** over the graph to read exact values. A line marks the frequency under the mouse, and a box shows that frequency, the mix's and the stems' levels there, and the difference between them: positive (red) when the stems are louder, negative (blue) when they're quieter (or, in Residual mode, how far the leftover is below the mix). It shows the values exactly as drawn, so it works the same on a snapshot.
- In a snapshot, **A / D** step back and forward a moment at a time (**Shift** for five), so you can keep hovering while you step (see [Capture bar](#capture-bar)).

- **Level:** the space between the yellow line and the gray area is filled **red** where the stems are louder and **blue** where they're quieter. Use it to find frequency ranges the stems have lost or gained: a blue low end means the stems are missing bass. An even, thin band of one colour all the way across is just a level offset.
- **Residual:** shows, in **orange**, what's left when the stems are subtracted from the mix. The less orange, the better. Unlike Level, this also shows timing and polarity problems: the stems can have the right tone but still fail to cancel.
- **Fit:** for [checking a single stem](#checking-a-single-stem). It shows, at each frequency, whether the stem holds its own sound and nothing else: **blue** below the middle line where part of it is in other stems, **red** above where the stem has sound the mix doesn't. With all the stems, it mostly shows the level difference.

**History strip:** red and blue (or orange in Residual mode) cells for the last 8–9 seconds. The scale at the right shows how strong each colour is. Quiet passages fade out.

**The curves follow the peaks.** They rise quickly and fall slowly, so they're easy to read while the music moves. Steady sounds show their true level. Noisy sounds, like hiss, cymbals, reverb and separation artifacts, draw a little higher than their average: up to about 3 dB at the low end and about 1 dB at the top. The mix and the stems are drawn the same way, so the comparison between them isn't affected.

## Phase view

**What you see:** a yellow line labelled **Main vs Sidechain**, showing how well the stems line up with the mix at each frequency. The middle line is perfect alignment. Above the graph, a readout gives the overall **Offset**, **Polarity** and **Correlation**, in red when something's wrong.

**Controls:** none. It follows playback, or the snapshot cursor. In a snapshot, **A / D** step back and forward a moment at a time (**Shift** for five).

**Reading the line:**
- **Flat along the middle:** the stems line up with the mix. This is what you want.
- **Flat along the top or bottom edge:** the polarity is flipped.
- **Sloping:** the stems are out of time. The steeper the slope, the bigger the gap. Sloping down to the right means the stems are late, up means early. A large gap makes the line zigzag.
- **Fainter in places:** the stems and the mix don't follow each other consistently there, so the line means less. Separated stems usually fade towards the high end. Where nothing's playing, nothing is drawn.

**History strip:** violet where the stems drift out of line, over the last 8–9 seconds.

## Transients view

**What you see:** the attacks (hits) of the mix as a gray area and of the stems as a yellow line, over the last 2 seconds. Red shows where the stems hit harder, blue where they're softer. Each hit gets a **▼ marker** where its attack starts, with a number: how much harder (+) or softer (−) the stems' attack is at its peak, in dB.

**Controls:** none while live. In a snapshot:
- **Zoom** with the mouse wheel or the **−** / **+** buttons at the top right, from 30 seconds down to 50 milliseconds.
- **Click** in the view to move the cursor there.
- **A / D** jump to the previous or next hit (**Shift** for five hits).
- The line above the view shows the selected hit's details: its time in the song, attack difference, **rise** (how long the attack takes to reach its peak), pre-echo, and how loud the hit is in the mix. A dotted line marks the selected hit's peak.

**Reading it:**
- Stem separators often soften attacks, so look for markers that keep reading negative.
- Hits are found in the mix (the sidechain). When you check one stem, the mix's other hits still get markers, but faint ones: those hits are another instrument's, not this stem's.
- **Pre-echo** is sound in the stems just *before* a hit, a smeared transient.
- If the stems are louder overall, every attack reads louder by the same amount. Check the summary line's Level first.

**History strip:** the hits of the last 8 seconds as bars, **up and red** for harder attacks and **down and blue** for softer ones. An **orange dot** marks a hit with pre-echo.

SANE hears the stems added together, so if one stem loses part of an attack and another stem picks it up, the sum looks fine.

## Checking a single stem

Checking all the stems together tells you whether they add back up to the mix. Checking **one stem**, or a few, against the mix tells you two other things: **how much of the mix it is**, and **whether it holds all of its own sound and nothing else**. For example, whether part of the rhythm guitar ended up in the lead guitar stem, or whether the "other" stem is mostly separation leftovers.

**Setting up:** insert SANE on the stem's track (or on a bus with just the stems you want to check), and keep the original mix on SANE's sidechain. Nothing needs switching: every view and figure works the same way. With the usual setup, you can also just mute the other stems on the bus.

**Reading the summary line:**
- **Level** is how much of the mix this stem is: 0 dB would be all of it, −6 dB about a quarter, −20 dB a small part. It's blue, because the stem is quieter than the mix.
- **Left over** is the rest of the mix, compared with this stem's part. It's high for a single stem; that's expected, not a fault.
- **Fit** is the one to watch. **0 dB** is a clean stem. **Negative (blue):** some of this stem's sound is in other stems too; at −6 dB it holds about half of it. **Positive (red):** the stem has sound the mix doesn't have, such as separation leftovers that the other stems cancel out.
- Timing and polarity work as before, for this stem against the mix.

**Reading the views:**
- **Spectrum, Level:** the yellow line inside the gray area shows where in frequency the stem lives and how much of the mix it is there. It's mostly blue, because the stem is quieter than the mix; the less blue, the more of the mix the stem is at that frequency. Red means the stem is *louder* than the mix there, which only happens when the other stems cancel some of it.
- **Spectrum, Residual:** the rest of the mix, without this stem.
- **Spectrum, Fit:** the fit at each frequency. It fades out where the stem is too small a part of the mix to judge. It also moves around more than the summary's figure, because it covers a shorter time, so take a snapshot and scrub through it for a steadier picture.
- **Phase:** as before. The line is fainter where the stem is a smaller part of the mix.
- **Transients:** the number on each hit is **how much of that hit is this stem**: around 0 dB the hit is this stem's, and well below that it belongs to another instrument.

**Good to know:**
- If all the stems together don't match the mix's level, every stem's fit is off by the same amount. Check the full sum first: if its Level is +2.5 dB, a clean stem reads a fit of about +2.5 dB.
- A strongly negative fit where a stem is only a small part of the mix usually means the stem holds a faint copy of something louder elsewhere, like cymbals leaking into the bass stem.
- Fit doesn't notice sound that's *missing* from a stem, only sound that's in the wrong place. Use the Level and Residual views for what's missing.
- Fit needs the stem to play along with the original. It means nothing for a newly recorded part. For that, compare the shapes in the Level view instead.

## Capture bar

Live views move fast. SANE always remembers the last 30 seconds, even with its window closed, so you can freeze them and look closely. You can press **Capture** right after opening SANE's window: whatever played in the last 30 seconds is already there.

SANE holds one snapshot at a time, and the two buttons show whether it's holding one. The one you can use has a red icon: the dot on **Capture** when there's no snapshot, the bin on **Trash** when there is. The other is dimmed.

**Controls:**

| Control | What it does |
|---|---|
| **Capture** | Freezes the last 30 seconds into a snapshot ("Analyzing..." for a moment), then shows it. Dimmed while you have a snapshot: trash that first, so one you're studying is never replaced by accident |
| **Trash** (bin) | Throws the snapshot away and goes back to Live. SANE keeps recording while you study a snapshot, so pressing **Capture** straight after **Trash** freezes the most recent 30 seconds, including anything you played meanwhile |
| **Live / Snapshot** | Switches between the live views and the snapshot. The snapshot is kept while you're in Live |
| **Play / Pause** | Plays through the snapshot |
| **1x** | Playback speed: 1x, ½x or ¼x |
| **◀ hit / hit ▶** | Jumps to the previous or next hit |
| **A / D keys** | Step back or forward: a moment at a time in the Spectrum and Phase views, a hit at a time in the Transients view. Hold **Shift** to step five at a time. Your mouse stays free to hover over the view while you step |
| **Overview strip** | Click or drag to move through the snapshot. Gray shows the mix's level, and the ticks are hits, coloured like the transient markers. An orange line marks a gap (see below) |

In a snapshot, every view shows the moment under the cursor, and the time readout shows where it is in the song.

**Things to know:**
- **Gaps.** If your computer is very busy (or SANE's window is held up for a few seconds), SANE can miss a moment of audio. The bar then shows an orange "Skipped … of audio" for 10 seconds, and a snapshot that includes that moment marks it with an orange line in the overview and says "gaps" in the summary line. Around a gap, the views join the audio either side, so a click or jump there may not be in your music.
- Only you switch between Live and Snapshot. Starting or stopping playback in your DAW doesn't, so you can play the song again while studying a snapshot.
- A snapshot stays until you **Trash** it (or change the sample rate). Switching to Live, stopping your DAW or closing SANE's window doesn't remove it.
- **A / D need SANE to have the keyboard.** Click anywhere in SANE's window first. If clicking in your DAW moves the keyboard back to it, click SANE again. Some DAWs keep letter keys for their own shortcuts, or play notes with them: if A and D do nothing, turn on your DAW's option to send keyboard input to the plug-in (in REAPER, it's in the FX window's menu), or use the hit buttons. A and D only do this in a snapshot. In Live, and with Ctrl or Alt held, they go to your DAW as usual.
- Snapshots aren't saved with your project. Closing SANE, or changing the sample rate, discards one.

## Messages

| Message | What to do |
|---|---|
| **No reference connected** | Route the original mix to SANE's sidechain input (see [Setting up](#setting-up)) |
| **Reference input is silent** | The stems are playing but the mix isn't reaching SANE. Check the reference track is playing, unmuted, and sent to the sidechain |
| **No side signal** (Side) | Left and right are the same in both the stems and the mix: the material is mono, so there's nothing to see in Side. Switch back to Mid |
| **The reference has no side signal** (Side) | The mix is mono but the stems aren't, or the reference reaches SANE in mono. Check the reference track and its send are stereo |
| **`--`** in the summary line | Nothing to compare yet. Play some audio |
| **Skipped … of audio (SANE was busy)** (orange, in the capture bar) | SANE missed a moment of audio because the computer was busy. The views and any capture have a gap there. If it keeps happening, close other programs or raise your DAW's buffer size |
| **Capture failed: not enough memory** (orange, in the capture bar) | The computer didn't have enough free memory to freeze the last 30 seconds. Any earlier snapshot is kept. Close other programs and press Capture again |
| **The window doesn't open** | Your graphics driver doesn't support what SANE's window needs. Audio still passes through. Update the graphics driver |

## Troubleshooting

**The stems don't match the mix anywhere.** Work down the summary line:
1. **Polarity INVERTED:** flip the polarity of the stems or of the mix track.
2. **Timing isn't 0:** something delays one of the tracks. Look for an effect with delay on only one of them, a track offset, or stems exported from a different start point.
3. **Level** isn't 0: the stems are louder or quieter than the mix. If **Left over** looks good, that's the whole problem.
4. Only then is it the stems themselves.

**The Spectrum view looks perfect, but Left over is poor.** Level mode only compares tone. Switch to **Residual**, or look at the **Phase** view: timing and polarity problems don't change the tone.

**The Mid looks fine, but the stems sound wider, narrower or "off" in stereo.** Switch to **Side**. A blue band there means the stems have less stereo width than the mix; red means more.

**Everything matches perfectly, even with the stems muted.** SANE is comparing the stems with themselves. Check that its sidechain gets the original mix, not the stem bus, and that SANE's input channels in your DAW are at their defaults: stems on inputs 1–2, sidechain on 3–4.

**I hear the mix twice.** The reference track is still going to the master. Turn off its master send.
