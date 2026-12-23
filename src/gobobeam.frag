// The gobo projected along the beam: light in the haze wherever the pattern
// lets it through, so its holes draw shafts from the lens to the floor.
// Drawn from the cone's faces turned to the camera: from there, away from it,
// the ray is sampled while inside the cone and in front of the scene's depth,
// so it ends on the floor, a stage, a column in it. Inside the cone, from the
// camera to the far face. A point's place in the gobo is
// its offset from the axis over the cone's radius there, the same at any
// distance from the lens, as a projection is.

VARYING vec3 vLocal;
VARYING vec3 vCamera;
VARYING vec3 vNormal;

// Whether a point of the mesh is inside the cone.
bool inCone(vec3 q)
{
    return q.y >= 0.0 && q.y <= 100.0 && length(q.xz) < 0.5 * (100.0 - q.y);
}

// The depth a point of the mesh is drawn at, as the depth texture has it.
float depthOf(vec3 q)
{
    vec4 c = VIEWPROJECTION_MATRIX * (MODEL_MATRIX * vec4(q, 1.0));
    float z = c.z / c.w;
    return NEAR_CLIP_VALUE < 0.0 ? z * 0.5 + 0.5 : z;
}

// Whether the lens sees `off` (from the beam's axis, at `along` down it): its
// shadow camera's distance there (atlas tile e.y, 4 × 4) against its own.
float goboSeen(vec4 e, vec3 off, vec3 dir, vec3 across, float along)
{
    if (e.y < -0.5)
        return 1.0;
    vec3 up = cross(across, dir);
    vec2 s = vec2(dot(off, across), dot(off, up)) / (along * e.x);
    if (abs(s.x) > 1.0 || abs(s.y) > 1.0)
        return 1.0;
    vec2 cell = vec2(mod(e.y, 4.0), floor(e.y / 4.0 + 0.01));
    vec2 uv = (cell + vec2(s.x * 0.5 + 0.5, s.y * shadowFlip + 0.5)) / 4.0;
    float seen = dot(texture(shadows, uv).rgb, vec3(1.0, 1.0 / 255.0, 1.0 / 65025.0)) * 50000.0;
    // A little slack, more far off where a tile's texel covers more.
    return along > seen + 6.0 + along * 0.03 ? 0.0 : 1.0;
}

void MAIN()
{
    vec3 toCamera = vCamera - vLocal;
    float far = length(toCamera);
    bool facing = dot(vNormal, toCamera) > 0.0;
    vec3 start, dir;
    float span;
    if (inCone(vCamera)) {
        // From the camera to the far face, the near ones aside.
        if (facing) {
            FRAGCOLOR = vec4(0.0);
            return;
        }
        start = vCamera;
        dir = -toCamera / max(far, 1e-4);
        span = far;
    } else {
        // From the near face away from the camera; the far faces aside. No
        // chord through the cone is longer than ~142 (tip to the base's edge across).
        if (!facing) {
            FRAGCOLOR = vec4(0.0);
            return;
        }
        start = vLocal;
        dir = -toCamera / max(far, 1e-4);
        span = 145.0;
    }
    // Where the scene stands in this pixel: the ray ends there.
    float scene = texture(DEPTH_TEXTURE, FRAGCOORD.xy / vec2(textureSize(DEPTH_TEXTURE, 0))).r;
    const int steps = 96;
    float stepLength = span / float(steps);
    // A different start per pixel, so the steps don't show as bands.
    float jitter = fract(sin(dot(vLocal.xy + vLocal.zz, vec2(12.9898, 78.233))) * 43758.5453);
    float lit = 0.0;
    float inside = 0.0;
    // Its beam as the gobo effect has it (GoboData), for its shadows: what
    // stands in it leaves it dark behind.
    bool shaded = row >= 0.0;
    vec4 ba = vec4(0.0), bb = vec4(0.0), bc = vec4(0.0), be = vec4(0.0, -1.0, 0.0, 0.0);
    if (shaded) {
        ba = texelFetch(beams, ivec2(0, int(row)), 0);
        bb = texelFetch(beams, ivec2(1, int(row)), 0);
        bc = texelFetch(beams, ivec2(2, int(row)), 0);
        be = texelFetch(beams, ivec2(4, int(row)), 0);
        shaded = be.y > -0.5;
    }
    for (int i = 0; i < steps; ++i) {
        vec3 q = start + dir * (stepLength * (float(i) + jitter));
        if (depthOf(q) >= scene)
            break;
        float radius = 0.5 * (100.0 - q.y);
        if (q.y < 0.0 || q.y > 100.0 || length(q.xz) >= radius)
            continue;
        if (shaded) {
            vec3 w = (MODEL_MATRIX * vec4(q, 1.0)).xyz - ba.xyz;
            float along = dot(w, bb.xyz);
            if (along > 1.0 && goboSeen(be, w - bb.xyz * along, bb.xyz, bc.xyz, along) < 0.5) {
                inside += 1.0;
                continue;
            }
        }
        vec2 uv = q.xz / radius * 0.5 + 0.5;
        vec4 g = texture(gobo, uv);
        // Brighter toward the lens, as a beam in haze is.
        float near = 0.55 + 0.45 * q.y / 100.0;
        lit += dot(g.rgb, vec3(0.3333)) * g.a * near;
        inside += 1.0;
    }
    // Light gathered over the length crossed (a diameter at the base is 1),
    // with a faint haze over the whole cone so its edge still reads.
    float light = (lit + 0.08 * inside) * stepLength / 100.0;
    vec3 c = tint.rgb * min(1.0, light * strength);
    FRAGCOLOR = vec4(c, 1.0);
}
