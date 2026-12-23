// A beam's cone through its gobo: the fragment shader walks the view ray
// inside the cone, in the mesh's own space (Qt's #Cone: base of radius 50 at
// y = 0, tip at y = 100, the lens). The camera is taken there too.

VARYING vec3 vLocal;
VARYING vec3 vCamera;
VARYING vec3 vNormal;

void MAIN()
{
    vLocal = VERTEX;
    vNormal = NORMAL;
    vCamera = (inverse(MODEL_MATRIX) * vec4(CAMERA_POSITION, 1.0)).xyz;
    POSITION = MODELVIEWPROJECTION_MATRIX * vec4(VERTEX, 1.0);
}
