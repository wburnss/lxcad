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

void MAIN()
{
    vec2 px = lineWidth / INPUT_SIZE;
    vec2 uv = INPUT_UV;
    vec4 color = texture(INPUT, uv);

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

    float edge = max(depthEdge, shadeEdge);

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
    FRAGCOLOR = vec4(mix(washed, ink.rgb, edge * inkAmount), 1.0);
}
