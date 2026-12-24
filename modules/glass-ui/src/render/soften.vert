// SPDX-License-Identifier: MIT
#version 440

out gl_PerVertex { vec4 gl_Position; };

void main()
{
    // One triangle over the whole target.
    gl_Position = vec4(gl_VertexIndex == 1 ? 3.0 : -1.0, gl_VertexIndex == 2 ? 3.0 : -1.0, 0.0, 1.0);
}
