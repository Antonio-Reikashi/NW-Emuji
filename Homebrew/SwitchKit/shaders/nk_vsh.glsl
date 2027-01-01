// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#version 460

layout (location = 0) in vec2 inPos;
layout (location = 1) in vec2 inUv;
layout (location = 2) in vec4 inCol;
layout (location = 0) out vec2 outUv;
layout (location = 1) out vec4 outCol;

void main()
{
    gl_Position = vec4(inPos, 0.0, 1.0);
    outUv = inUv;
    outCol = inCol;
}
