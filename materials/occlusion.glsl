    // The part of the baked light that things which move keep from this place: each is a ball (centre, radius), and the
    // light is taken to come evenly from all sides. Exact for one ball, the horizon included (I. Quilez, "Sphere ambient
    // occlusion"); several are multiplied.
    float ballsLetThrough(highp vec3 position, vec3 n) {
        float through = 1.0;
        for (int i = 0; i < 8; i++) {
            if (i >= materialParams.occluderCount) {
                break;
            }
            highp vec4 ball = materialParams.occluders[i];
            highp vec3 to = ball.xyz - position;
            highp float l = length(to);
            if (l < ball.w * 1.02) {
                continue; // The ball's own surface.
            }
            float nl = dot(n, to / l);
            float h2 = (l * l) / (ball.w * ball.w);
            float k2 = 1.0 - h2 * nl * nl;
            float blocked = max(nl, 0.0) / h2;
            if (k2 > 0.001) {
                blocked = nl * acos(clamp(-nl * sqrt((h2 - 1.0) / max(1.0 - nl * nl, 1e-4)), -1.0, 1.0)) - sqrt(k2 * (h2 - 1.0));
                blocked = (blocked / h2 + atan(sqrt(k2 / (h2 - 1.0)))) / 3.141593;
            }
            through *= 1.0 - clamp(blocked, 0.0, 1.0);
        }
        return through;
    }
