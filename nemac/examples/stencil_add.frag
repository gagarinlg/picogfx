// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Malte Langermann
// First pass of a filled path on a core with vector unit: python -m nemac --chip u5g9 stencil_add.frag
precision lowp float;
varying vec2 v_pos;
varying float v_coverage;     // 0..8 steps of 1/255
uniform sampler2D stencil;
#pragma nema sampler stencil 3
void main() { gl_FragColor = texture2D(stencil, v_pos) + vec4(v_coverage); }
