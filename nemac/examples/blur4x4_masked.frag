// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Malte Langermann
// 4 x 4 box blur with a tint and a mask: too long for 16 words when the background is mixed in as well
precision lowp float;
varying vec2 v_uv; varying vec2 v_pos;
uniform sampler2D src; uniform sampler2D dst; uniform sampler2D mask;
uniform vec3 tint; uniform float opa;
void main() {
  vec3 c = vec3(0.0);
  for (int y = -1; y < 3; y++) for (int x = -1; x < 3; x++) c += texture2D(src, v_uv + pixels(x, y)).rgb * 0.0625;
  vec4 d = texture2D(dst, v_pos);
  float a = texture2D(mask, v_pos).a * opa;
  gl_FragColor = vec4(mix(d.rgb, c * tint, a), 1.0);
}
