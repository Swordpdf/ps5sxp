// PS5SXP: the frame generation shaders of the player's own Lossless.dll, as GLSL. Nothing of Lossless Scaling is in here.
// A C++ version of the public LSFG 4 pack builder of ps5-framegen (dxbc2glsl.js, ngbuilder.js: GPL-3.0-or-later).
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>

// The shaders by their number, or false and what's wrong for the player to read. Only the known build is taken.
bool LsfgReadDll(const std::string &path, std::map<int, std::string> *glsl, std::string *error);

// One shader. formats: "u0=rgba8,u1=r16f".
bool LsfgTranslate(const uint8_t *dxbc, size_t size, const char *formats, std::string *glsl, std::string *error);
