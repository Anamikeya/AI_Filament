// The room's sky, the same function as aif::bake::Sky::radiance: what the baker, the reference and the background use.
uniform vec3 u_sky, u_horizon, u_ground;
uniform float u_sky_strength;
vec3 room_sky(vec3 d)
{
    float t = pow(min(abs(d.y), 1.0), d.y > 0.0 ? 0.5 : 0.4);
    return mix(u_horizon, d.y > 0.0 ? u_sky : u_ground, t) * u_sky_strength;
}
