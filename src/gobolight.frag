// Gobos projected on whatever their beams meet: the floor, a stage, a drape,
// a wall, a fixture. Each lit pixel's place in the scene is read back from
// the depth, then taken into each gobo beam (Simulator::goboData, four texels
// a beam: see GoboData) and lit where its picture lets light through. Up to 8
// different pictures (map0…map7); screened over the picture, as the beams are.
// What stands between a point and the lens shades it, for the beams given a
// shadow camera (Simulator::shadowCameras): their distances are in `shadows`.

vec3 goboWorld(vec2 uv)
{
    float d = texture(DEPTH_TEXTURE, uv).r;
    float z = NEAR_CLIP_VALUE < 0.0 ? 2.0 * d - 1.0 : d;
    vec2 xy = uv * 2.0 - 1.0;
    if (NDC_Y_UP < 0.0)
        xy.y = -xy.y;
    vec4 v = INVERSE_PROJECTION_MATRIX * vec4(xy, z, 1.0);
    v /= v.w;
    return (inverse(VIEW_MATRIX) * v).xyz;
}

// Whether the lens sees `off` (from the beam's axis, at `along` down it): its
// shadow camera's distance there (atlas tile e.y, 4 × 4) against its own.
float goboSeen(vec4 e, vec3 off, vec3 dir, vec3 across, float along, float cosine)
{
    if (e.y < -0.5)
        return 1.0;
    vec3 up = cross(across, dir);
    vec2 s = vec2(dot(off, across), dot(off, up)) / (along * e.x);
    if (abs(s.x) > 1.0 || abs(s.y) > 1.0)
        return 1.0;
    vec2 cell = vec2(mod(e.y, 4.0), floor(e.y / 4.0 + 0.01));
    vec2 uv = (cell + vec2(s.x * 0.5 + 0.5, s.y * shadowFlip + 0.5)) / 4.0;
    // Four texels round it, kept inside its tile, for a softer edge; a little
    // slack, more far off where a texel covers more, and more on a face the
    // light grazes, where one texel spans much of its depth.
    vec2 texel = vec2(1.0 / 2048.0); // a texel of the atlas, 4 tiles of 512
    vec2 lo = cell / 4.0 + texel, hi = (cell + 1.0) / 4.0 - texel;
    float c = max(cosine, 0.03);
    float texelSize = 2.0 * along * e.x / 512.0;
    float slack = 5.0 + along * 0.01 + 2.5 * texelSize * sqrt(1.0 - c * c) / c, lit = 0.0;
    for (int k = 0; k < 4; ++k) {
        vec2 at = clamp(uv + (vec2(k % 2, k / 2) - 0.5) * texel, lo, hi);
        float seen = dot(texture(shadows, at).rgb, vec3(1.0, 1.0 / 255.0, 1.0 / 65025.0)) * 50000.0;
        lit += along > seen + slack ? 0.0 : 0.25;
    }
    return lit;
}

vec4 goboPicture(int slot, vec2 uv)
{
    if (slot == 0) return texture(map0, uv);
    if (slot == 1) return texture(map1, uv);
    if (slot == 2) return texture(map2, uv);
    if (slot == 3) return texture(map3, uv);
    if (slot == 4) return texture(map4, uv);
    if (slot == 5) return texture(map5, uv);
    if (slot == 6) return texture(map6, uv);
    return texture(map7, uv);
}

void MAIN()
{
    vec4 color = texture(INPUT, INPUT_UV);
    // The background (nothing drawn) is lit by nothing.
    if (count < 0.5 || texture(DEPTH_TEXTURE, INPUT_UV).r >= 0.99999) {
        FRAGCOLOR = color;
        return;
    }
    vec3 p = goboWorld(INPUT_UV);
    // The surface's facing, from how its position changes across the pixels.
    vec3 normal = normalize(cross(dFdx(p), dFdy(p)));
    vec3 light = vec3(0.0);
    for (int i = 0; i < 256; ++i) {
        if (float(i) >= count)
            break;
        vec4 a = texelFetch(beams, ivec2(0, i), 0);
        vec4 b = texelFetch(beams, ivec2(1, i), 0);
        vec4 c = texelFetch(beams, ivec2(2, i), 0);
        vec3 q = p - a.xyz;
        float along = dot(q, b.xyz);
        if (along <= 0.0 || along > c.w)
            continue;
        float radius = b.w + a.w * along;
        vec3 off = q - b.xyz * along;
        vec2 at = vec2(dot(off, c.xyz), dot(off, cross(b.xyz, c.xyz))) / radius;
        float r2 = dot(at, at);
        if (r2 >= 1.0)
            continue;
        // The face turned to the lens, and how squarely it is lit: a face the
        // light only grazes takes little of it.
        vec3 facing = dot(normal, b.xyz) > 0.0 ? -normal : normal;
        float cosine = -dot(facing, b.xyz);
        float grazed = smoothstep(0.0, 0.05, cosine);
        if (grazed <= 0.0)
            continue;
        // Something between it and the lens: in its shadow. Looked up a little
        // off the face, toward the lens' side, not to shade the face itself.
        vec4 e = texelFetch(beams, ivec2(4, i), 0);
        vec3 lifted = q + facing * (5.0 + 5.0 * along * e.x / 512.0);
        float liftedAlong = dot(lifted, b.xyz);
        float seen = goboSeen(e, lifted - b.xyz * liftedAlong, b.xyz, c.xyz, liftedAlong, cosine) * grazed;
        if (seen <= 0.0)
            continue;
        vec4 tint = texelFetch(beams, ivec2(3, i), 0);
        vec4 g = goboPicture(int(tint.w + 0.5), at * 0.5 + 0.5);
        // Soft at the rim, as a lens leaves it; a wider pool is dimmer (its radius in metres).
        float rim = 1.0 - smoothstep(0.92, 1.0, sqrt(r2));
        light += tint.rgb * dot(g.rgb, vec3(0.3333)) * g.a * rim * seen / (1.0 + radius / 250.0);
    }
    light = min(light, vec3(1.0));
    // Lit as a surface is: its own color brightened, and toward the light's.
    vec3 lit = color.rgb + light * (0.35 + color.rgb);
    FRAGCOLOR = vec4(1.0 - (1.0 - min(lit, vec3(1.0))) * (1.0 - light * 0.5), color.a);
}
