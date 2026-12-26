// Sketch look for the 3D view: faces washed out towards paper, and dark
// lines where the depth jumps (outlines) or the shade changes (a box's
// corners, a truss's tubes). One full-screen pass over the rendered view.

float sketchDistance(vec2 uv)
{
    float zNear = CAMERA_PROPERTIES.x;
    float zFar = CAMERA_PROPERTIES.y;
    float zn = 2.0 * texture(DEPTH_TEXTURE, uv).r - 1.0;
    return 2.0 * zNear * zFar / (zFar + zNear - zn * (zFar - zNear));
}

float sketchShade(vec2 uv)
{
    return dot(texture(INPUT, uv).rgb, vec3(0.299, 0.587, 0.114));
}

// The ink at uv: where the depth jumps or folds (outlines), or the shade
// changes (creases), each line `px` wide.
float sketchEdge(vec2 uv, vec2 px)
{
    // Outlines: a neighbour clearly nearer or farther than this pixel.
    float d = sketchDistance(uv);
    float dl = sketchDistance(uv - vec2(px.x, 0.0));
    float dr = sketchDistance(uv + vec2(px.x, 0.0));
    float du = sketchDistance(uv - vec2(0.0, px.y));
    float dd = sketchDistance(uv + vec2(0.0, px.y));
    // Second difference of the inverse distance, which is even (linear) across
    // the screen on any flat face, however slanted: a flat face is not an
    // edge, a fold is. (The distance itself curves on a slanted face, and its
    // curve, with the depth's steps, inked dotted lines over a wall.)
    float w = 1.0 / d;
    float fold = max(abs(1.0 / dl + 1.0 / dr - 2.0 * w), abs(1.0 / du + 1.0 / dd - 2.0 * w)) / w;
    // Only the nearer side of a jump is inked, so an outline is one line, not two.
    float jump = max(max(dl - d, dr - d), max(du - d, dd - d)) / d;
    // The depth is stored to a step that grows with the distance squared (as
    // little as 16 bits): a big flat face far off, a wall seen at a slant,
    // shows those steps as folds, in dotted lines where the depth is the same.
    // Folds smaller than a few steps are not folds.
    float step = d / (CAMERA_PROPERTIES.x * 65536.0);
    float grain = 4.0 * step;
    float depthEdge = max(smoothstep(0.02 + grain, 0.05 + grain, jump),
                          smoothstep(0.004 * max(crease, 0.6) + grain, 0.012 * max(crease, 0.6) + grain, fold));

    // Creases: the shade changes between two faces of one solid.
    float s = sketchShade(uv);
    // One-sided, for a thin line.
    float gx = sketchShade(uv + vec2(px.x, 0.0)) - s;
    float gy = sketchShade(uv + vec2(0.0, px.y)) - s;
    float shadeEdge = smoothstep(0.05 * crease, 0.12 * crease, length(vec2(gx, gy)));
    return max(depthEdge, shadeEdge);
}

// Smooth noise, 0 to 1, a value every unit of p.
float sketchHash(vec2 p)
{
    return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);
}
float sketchNoise(vec2 p)
{
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(sketchHash(i), sketchHash(i + vec2(1.0, 0.0)), f.x),
               mix(sketchHash(i + vec2(0.0, 1.0)), sketchHash(i + vec2(1.0, 1.0)), f.x), f.y);
}
// How far a hand-drawn line strays at uv (in uv), `seed` another stroke.
vec2 sketchStray(vec2 uv, float seed)
{
    // Over a longer way than the pressure changes: a straight line stays one.
    vec2 p = uv * INPUT_SIZE / max(handWave * 1.8, 1.0) + vec2(seed * 7.13, seed * 3.71);
    vec2 n = vec2(sketchNoise(p), sketchNoise(p + vec2(19.7, 41.3))) - 0.5;
    return n * 2.0 * hand / INPUT_SIZE;
}

// How crowded with lines it is around uv, 0 to 1: a line or two crossing is
// near 0, a grid of pipes seen at a graze near 1.
float sketchCrowd(vec2 uv, vec2 px)
{
    float ink = 0.0;
    // Points spread evenly over a disc (a sunflower's seeds), a few lines wide.
    for (int i = 0; i < 16; ++i) {
        float a = float(i) * 2.39996;
        ink += sketchEdge(uv + vec2(cos(a), sin(a)) * sqrt((float(i) + 0.5) / 16.0) * 9.0 * px, px);
    }
    return ink / 16.0;
}

// Where the point seen at uv is in the scene.
vec3 sketchWorld(vec2 uv)
{
    float d = texture(DEPTH_TEXTURE, uv).r;
    float z = NEAR_CLIP_VALUE < 0.0 ? 2.0 * d - 1.0 : d;
    vec2 xy = uv * 2.0 - 1.0;
    if (NDC_Y_UP < 0.0)
        xy.y = -xy.y;
    vec4 v = INVERSE_PROJECTION_MATRIX * vec4(xy, z, 1.0);
    return (inverse(VIEW_MATRIX) * (v / v.w)).xyz;
}

// The angle a face is hatched at: one for what lies flat, one for what faces
// the audience, one for what faces the sides, so a solid's faces tell apart.
float sketchHatchAngle(vec2 uv)
{
    // Over a few pixels, on the side where the depth changes least: across an
    // outline the difference is not this face's.
    vec2 px = 2.0 * max(1.0, hatchGap / 8.0) / INPUT_SIZE;
    float d = sketchDistance(uv);
    float sx = abs(sketchDistance(uv + vec2(px.x, 0.0)) - d) < abs(sketchDistance(uv - vec2(px.x, 0.0)) - d) ? 1.0 : -1.0;
    float sy = abs(sketchDistance(uv + vec2(0.0, px.y)) - d) < abs(sketchDistance(uv - vec2(0.0, px.y)) - d) ? 1.0 : -1.0;
    vec3 p = sketchWorld(uv);
    vec3 n = abs(cross(sketchWorld(uv + vec2(sx * px.x, 0.0)) - p, sketchWorld(uv + vec2(0.0, sy * px.y)) - p));
    if (n.y > max(n.x, n.z))
        return 0.21;
    return n.x > n.z ? 1.13 : 0.75;
}

// Pen strokes side by side at `angle`, `tone` (0 to 1) how heavy: 0 none.
float sketchStrokes(vec2 at, float angle, float tone, float seed)
{
    if (tone <= 0.0)
        return 0.0;
    vec2 along = vec2(cos(angle), -sin(angle));
    float u = dot(at, along) / hatchGap;
    float v = dot(at, vec2(-along.y, along.x)) / hatchGap;
    // None quite straight, nor quite as far from the next: more so by hand.
    float loose = 0.2 + 0.15 * min(handAmount, 2.0);
    v += (sketchNoise(vec2(u * 0.05, v * 0.15) + seed) - 0.5) * 2.0 * loose;
    float row = floor(v);
    float off = (sketchHash(vec2(row, seed)) - 0.5) * 0.5 * loose;
    // Each row in strokes of its own length, the pen lifted between them.
    float reach = 14.0 + 16.0 * sketchHash(vec2(row, seed + 3.0));
    float t = u / reach + sketchHash(vec2(row, seed + 7.0));
    float part = fract(t);
    float ends = smoothstep(0.0, 0.05, part) * (1.0 - smoothstep(0.8, 0.97, part));
    float press = mix(0.65, 1.0, sketchHash(vec2(row, floor(t) + seed)));
    // Its width follows the tone, thinning towards the end.
    float halfWidth = hatchGap * mix(0.05, 0.17, tone) * mix(0.6, 1.0, ends);
    float away = abs(fract(v) - 0.5 - off) * hatchGap;
    return (1.0 - smoothstep(halfWidth - 0.5, halfWidth + 0.6, away)) * ends * press * smoothstep(0.0, 0.15, tone);
}

// The hatching at uv for a face this dark: one way, then crossed, then a third time.
float sketchHatch(vec2 uv, float dark)
{
    vec2 at = uv * INPUT_SIZE;
    float angle = sketchHatchAngle(uv);
    float strokes = sketchStrokes(at, angle, clamp((dark - 0.12) / 0.6, 0.0, 1.0), 1.0);
    strokes = max(strokes, sketchStrokes(at, angle + 1.25, clamp((dark - 0.58) / 0.5, 0.0, 1.0), 23.0));
    return max(strokes, sketchStrokes(at, angle + 0.6, clamp((dark - 0.82) / 0.4, 0.0, 1.0), 57.0));
}

void MAIN()
{
    vec2 px = lineWidth / INPUT_SIZE;
    vec2 uv = INPUT_UV;
    vec4 color = texture(INPUT, uv);
    float s = sketchShade(uv);

    float edge = sketchEdge(uv, px);
    // By hand: the lines in long, gentle waves off where they are, left
    // unfinished here and there, the pen pressed unevenly along them.
    if (hand > 0.0) {
        vec2 at = uv * INPUT_SIZE / handWave;
        // The pen pressed harder or lighter: the line wider or finer.
        // (More by hand: wider waves, finer and heavier, a second stroke.)
        float width = mix(0.5, 1.0 + 0.6 * handAmount, sketchNoise(at * 1.3 + vec2(13.0, 77.0)));
        vec2 strayed = uv + sketchStray(uv, 0.0);
        edge = sketchEdge(strayed, px * width);
        float lifted = mix(0.45, 1.0, smoothstep(0.08, 0.2, sketchNoise(at * 9.0 + vec2(5.0, 9.0))));
        // Only along lines that stand apart: where they crowd into a dark mass,
        // a lifted pen is not a gap in a line but a pale blot over them all.
        if (edge > 0.0 && lifted < 1.0)
            lifted = mix(lifted, 1.0, smoothstep(0.3, 0.55, sketchCrowd(strayed, px)));
        float pressure = mix(0.75, 1.0, sketchNoise(at * 0.8 + vec2(31.0, 2.0)));
        edge *= lifted * pressure;
        // Gone over again, here and there, a little beside the first.
        float twice = smoothstep(1.2, 2.0, handAmount);
        if (twice > 0.0) {
            float again = smoothstep(0.4, 0.7, sketchNoise(at * 2.0 + vec2(71.0, 23.0)));
            float second = sketchEdge(uv + sketchStray(uv, 1.0) * 0.8, px * 0.7);
            edge = max(edge, second * again * twice * 0.7);
        }
        // Where the straight line would be, the rendered edge's pixels are
        // blended with what is behind (a light fringe the line no longer
        // covers): this face's own colour instead, from a neighbour as near.
        // (The line covered a pixel or two there: blends with what is
        // behind, a thin light rim. Now uncovered, they take the darkest
        // colour around them, so the line leaves no pale trace behind.)
        if (sketchEdge(uv, px * 1.5) > 0.05) {
            vec2 from = uv;
            float darkest = s;
            for (int y = -1; y <= 1; ++y)
                for (int x = -1; x <= 1; ++x) {
                    vec2 at2 = uv + vec2(float(x), float(y)) * max(1.5, lineWidth * 0.8) / INPUT_SIZE;
                    float sk = sketchShade(at2);
                    if (sk < darkest) {
                        darkest = sk;
                        from = at2;
                    }
                }
            color = texture(INPUT, from);
            s = darkest;
        }
    }

    // Faces: their own hue, a little richer than lit (a slope's depth is
    // noisy at a graze, so its folds stop at 0.6, while shade goes finer),
    // washed towards paper; darker faces stay darker.
    float grey = dot(color.rgb, vec3(0.299, 0.587, 0.114));
    vec3 rich = clamp(mix(vec3(grey), color.rgb, 1.35), 0.0, 1.0);
    // Colors keep all of theirs; greys and blacks (drapes, truss) are washed
    // to dark grey (wash), or a black drape would be a black block.
    float saturation = max(max(color.r, color.g), color.b) - min(min(color.r, color.g), color.b);
    float keep = mix(wash, 1.0, smoothstep(0.08, 0.35, saturation));
    // The darkest (black cloth) keep a little more: a dark grey, its folds
    // told by their lines, not the 20 % of paper that makes it mid grey.
    keep = max(keep, mix(0.9, wash, smoothstep(0.02, 0.08, s)));
    vec3 washed = mix(paper.rgb, rich, keep) * mix(0.62, 1.0, s);
    // Black and white: each face its lightness.
    washed = mix(washed, vec3(dot(washed, vec3(0.299, 0.587, 0.114))), mono);
    // Hatched: the faces paler, their tone told by pen strokes instead, in ink
    // on greys and in a deeper shade of their own on colors. Not the paper.
    if (hatch > 0.0 && texture(DEPTH_TEXTURE, uv).r < 0.99999) {
        float tone = dot(washed, vec3(0.299, 0.587, 0.114));
        vec3 pen = mix(ink.rgb, washed * 0.45, smoothstep(0.08, 0.35, saturation) * (1.0 - mono));
        float strokes = sketchHatch(uv, 1.0 - tone);
        washed = mix(washed, paper.rgb, 0.6 * hatch);
        washed = mix(washed, pen, strokes * 0.75 * hatch);
    }
    FRAGCOLOR = vec4(mix(washed, ink.rgb, edge * inkAmount), 1.0);
}
