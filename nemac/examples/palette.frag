// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Malte Langermann
precision lowp float;
varying vec2 v_uv; varying vec2 v_pos;
// index texture, colours from a lookup texture
uniform sampler2D src; uniform sampler2D lut; uniform float opa;
void main() { vec4 c = textureRaw(lut, texture2D(src, v_uv)); gl_FragColor = vec4(c.rgb, c.a * opa); }
