#version 330 core
uniform sampler2D u_sum;
in vec2 v_uv;
out vec4 o_color;
void main()
{
    vec4 sum = texelFetch(u_sum, ivec2(gl_FragCoord.xy), 0);
    o_color = vec4(sum.rgb / max(sum.a, 1.0), 1.0);
}
