// PS5SXP: PS5SX2's info box: the frame rate, how busy the emulation is, the resolution and a graph of the last minute.
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

class UIContext;

namespace SX {

bool InfoBoxVisible();
// Each frame of a running game, before it's drawn. On the emulation's thread.
void InfoBoxCount();
void DrawInfoBox(UIContext &dc);

}  // namespace SX
