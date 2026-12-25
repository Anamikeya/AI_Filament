#version 330 core
#include "room_sky.glsl"
// The sky behind what Filament drew: blended under it by its alpha.
in vec2 v_uv;
out vec4 o_color;
uniform mat4 u_inverse_view_projection;
uniform vec3 u_camera_position;
void main()
{
    vec4 far_point = u_inverse_view_projection * vec4(v_uv * 2.0 - 1.0, 1.0, 1.0);
    o_color = vec4(room_sky(normalize(far_point.xyz / far_point.w - u_camera_position)), 1.0);
}
