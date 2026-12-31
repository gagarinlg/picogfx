// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Malte Langermann
precision lowp float;
varying vec2 v_uv; varying vec2 v_pos;
// greyscale
uniform sampler2D src;
void main() { vec4 s = texture2D(src, v_uv); gl_FragColor = vec4(vec3(dot(s.rgb, vec3(0.30, 0.59, 0.11))), s.a); }
