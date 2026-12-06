#version 440
// One step of the LED panel's persistence, one texel per cell. A cell darker
// than the picture asks rises towards it, and one brighter falls, each at the
// rate of a full swing between black and fully lit in fadeIn or fadeOut. What
// the picture asks of a cell depends on how many of the supersample by
// supersample texels captured across the cell's picture pixel are face, so
// every cell of one pixel is asked the same. A pixel lights fully from
// litTexels of them, as the panel the face comes from does, and stays dark
// below. Only a texel that is face in part, at an antialiased edge, lights a
// pixel in part.

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    // Seconds since the previous step.
    float fadeStep;
    // Seconds a full rise and a full fall take; 0 is at once.
    float fadeIn;
    float fadeOut;
    // Pixels across and down the picture.
    vec2 pictureCells;
};

// The picture, supersample texels across and down each of its pixels.
layout(binding = 1) uniform sampler2D targetLevels;
// The levels the panel showed after the previous step.
layout(binding = 2) uniform sampler2D shownLevels;

// Texels across one pixel of the picture. Keep it equal to the LED screen's
// `supersample`, which sizes targetLevels.
const int supersample = 4;

// Texels of a pixel that have to be face for the pixel to light fully.
const float litTexels = 3.0;

// The levels are stored in eight bits, so a step smaller than one of them
// would round back to where it started and the cell would never get there.
const float smallestStep = 1.0 / 255.0;

void main()
{
    // The picture is white on transparent, premultiplied: its brightest
    // channel is how much of a texel is face.
    vec2 pixel = floor(qt_TexCoord0 * pictureCells);
    float faceTexels = 0.0;
    for (int j = 0; j < supersample; ++j) {
        for (int i = 0; i < supersample; ++i) {
            vec2 texel = (vec2(float(i), float(j)) + 0.5) / float(supersample);
            vec4 face = texture(targetLevels, (pixel + texel) / pictureCells);
            faceTexels += max(face.r, max(face.g, face.b));
        }
    }
    float target = clamp(faceTexels - (litTexels - 1.0), 0.0, 1.0);
    float shown = texture(shownLevels, qt_TexCoord0).r;

    float rise = fadeIn > 0.0 ? max(fadeStep / fadeIn, smallestStep) : 1.0;
    float fall = fadeOut > 0.0 ? max(fadeStep / fadeOut, smallestStep) : 1.0;
    float level = target > shown ? min(target, shown + rise) : max(target, shown - fall);
    fragColor = vec4(level);
}
