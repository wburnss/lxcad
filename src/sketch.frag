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
    vec2 p = uv * INPUT_SIZE / max(handWave, 1.0) + vec2(seed * 7.13, seed * 3.71);
    vec2 n = vec2(sketchNoise(p), sketchNoise(p + vec2(19.7, 41.3))) - 0.5;
    return n * 2.0 * hand / INPUT_SIZE;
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
        edge = sketchEdge(uv + sketchStray(uv, 0.0), px * width);
        float lifted = mix(0.45, 1.0, smoothstep(0.08, 0.2, sketchNoise(at * 9.0 + vec2(5.0, 9.0))));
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
    FRAGCOLOR = vec4(mix(washed, ink.rgb, edge * inkAmount), 1.0);
}
