// A gobo beam's shadow camera: how far it sees, along its axis, packed into
// the color's 24 bits (to 500 m), for gobolight.frag and gobobeam.frag to
// read back from the shadow atlas (an 8-bit texture keeps it exactly).

void MAIN()
{
    float d = texture(DEPTH_TEXTURE, INPUT_UV).r;
    float n = CAMERA_PROPERTIES.x, f = CAMERA_PROPERTIES.y;
    float z = NEAR_CLIP_VALUE < 0.0 ? 2.0 * n * f / (f + n - (2.0 * d - 1.0) * (f - n))
                                    : n * f / (f - d * (f - n));
    float v = clamp(z / 50000.0, 0.0, 0.99999);
    vec3 packed = fract(v * vec3(1.0, 255.0, 65025.0));
    packed -= packed.yzz * vec3(1.0 / 255.0, 1.0 / 255.0, 0.0);
    FRAGCOLOR = vec4(packed, 1.0);
}
