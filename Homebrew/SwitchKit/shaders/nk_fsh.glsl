// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#version 460

layout (location = 0) in vec2 inUv;
layout (location = 1) in vec4 inCol;
layout (location = 0) out vec4 outColor;
layout (binding = 0) uniform sampler2D tex;

void main()
{
    outColor = texture(tex, inUv) * inCol;
}
