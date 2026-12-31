// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Malte Langermann
precision lowp float;
varying vec2 v_uv; varying vec2 v_pos;
// premultiplied source over destination, without the ROP unit
uniform sampler2D src; uniform sampler2D dst;
void main() { vec4 s = texture2D(src, v_uv); vec4 d = texture2D(dst, v_pos); gl_FragColor = s + d * (1.0 - s.a); }
