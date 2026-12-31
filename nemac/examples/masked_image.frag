// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Malte Langermann
precision lowp float;
varying vec2 v_uv; varying vec2 v_pos;
// image with a separate alpha mask, colour key and opacity
#pragma nema blend 0x504
uniform sampler2D src; uniform sampler2D mask; uniform vec3 key; uniform float opa;
void main() {
  vec4 s = texture2D(src, v_uv);
  if (s.rgb == key) discard;
  gl_FragColor = vec4(s.rgb, s.a * texture2D(mask, v_pos).a * opa);
}
