// PS5SXP: the animation when the title starts. It plays once, over the shelf, and its name becomes the shelf's.
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

class UIContext;

namespace SX {

// From the start of the title until the name is in its corner. On a PC only with SX_INTRO set.
bool IntroPlaying();
// Until its first frame: what's drawn before is black, as it starts.
bool IntroWaiting();
// Plays the rest quickly.
void SkipIntro();
// Draws the next frame. True once, when the shelf starts to show.
bool DrawIntro(UIContext &dc);

}  // namespace SX
