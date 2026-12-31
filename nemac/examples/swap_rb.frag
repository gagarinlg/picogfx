// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Malte Langermann
precision lowp float;
varying vec2 v_uv; varying vec2 v_pos;
// swap red and blue
uniform sampler2D src;
void main() { gl_FragColor = texture2D(src, v_uv).bgra; }
