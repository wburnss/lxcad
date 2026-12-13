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
    // Second difference: a flat face at a slant is not an edge, a fold is.
    float fold = max(abs(dl + dr - 2.0 * d), abs(du + dd - 2.0 * d)) / d;
    // Only the nearer side of a jump is inked, so an outline is one line, not two.
    float jump = max(max(dl - d, dr - d), max(du - d, dd - d)) / d;
    float depthEdge = max(smoothstep(0.02, 0.05, jump), smoothstep(0.004, 0.012, fold));

    // Creases: the shade changes between two faces of one solid.
    float s = sketchShade(uv);
    // One-sided, for a thin line.
    float gx = sketchShade(uv + vec2(px.x, 0.0)) - s;
    float gy = sketchShade(uv + vec2(0.0, px.y)) - s;
    float shadeEdge = smoothstep(0.05, 0.12, length(vec2(gx, gy)));

    float edge = max(depthEdge, shadeEdge);

    // Faces: their own hue, washed towards paper; darker faces stay a bit darker.
    vec3 washed = mix(paper.rgb, color.rgb, wash) * mix(0.82, 1.0, s);
    FRAGCOLOR = vec4(mix(washed, ink.rgb, edge), 1.0);
}
