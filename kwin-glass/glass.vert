// SPDX-License-Identifier: GPL-2.0-or-later
#version 140

uniform mat4 modelViewProjectionMatrix;
in vec2 position;
in vec2 texcoord;
out vec2 point;

void main()
{
    point = texcoord;
    gl_Position = modelViewProjectionMatrix * vec4(position, 0.0, 1.0);
}
