// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Malte Langermann
precision lowp float;
varying vec2 v_uv; varying vec2 v_pos;
// horizontal 1-2-1 blur, nearest sampling
uniform sampler2D src;
void main() {
  vec4 c = texture2D(src, v_uv) * 0.5;
  c += texture2D(src, v_uv + pixels(1, 0)) * 0.25;
  c += texture2D(src, v_uv - pixels(1, 0)) * 0.25;
  gl_FragColor = c;
}
