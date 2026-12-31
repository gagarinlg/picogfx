// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Malte Langermann
precision lowp float;
varying vec2 v_uv; varying vec2 v_pos;
// A4/A8 glyph: the mask texture delivers alpha, ROP blends (source over)
#pragma nema blend 0x504
#pragma nema sampler glyph 1
uniform sampler2D glyph; uniform vec4 color;
void main() { gl_FragColor = vec4(color.rgb, texture2D(glyph, v_uv).a * color.a); }
