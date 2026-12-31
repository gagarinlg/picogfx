// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Malte Langermann
precision lowp float;
varying vec2 v_uv; varying vec2 v_pos;
// (c - low) * 1.5
uniform sampler2D src; uniform float low;
void main() { vec4 s = texture2D(src, v_uv); gl_FragColor = vec4((s.rgb - vec3(low)) * 1.5, s.a); }
