// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Malte Langermann
precision lowp float;
varying vec2 v_uv; varying vec2 v_pos;
// 3x3 box blur in one pass
uniform sampler2D src;
void main() {
  vec4 c = vec4(0.0);
  for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) c += texture2D(src, v_pos + pixels(x, y)) * 0.111;
  gl_FragColor = c;
}
