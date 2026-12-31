// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Malte Langermann
precision lowp float;
varying vec2 v_uv; varying vec2 v_pos;
// LVGL image: recolour, opacity, straight alpha, blend over destination
#pragma nema opaque
uniform sampler2D src; uniform sampler2D dst; uniform vec3 recolor; uniform float amount; uniform float opa;
void main() {
  vec4 s = texture2D(src, v_uv); vec3 d = texture2D(dst, v_pos).rgb;
  vec3 c = mix(s.rgb, recolor, amount);
  gl_FragColor = vec4(mix(d, c, s.a * opa), 1.0);
}
