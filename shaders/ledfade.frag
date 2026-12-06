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
//
// A picture shown in true colour is sampled once per cell rather than once
// per pixel. A cell asks for the average colour of its texels, and each of
// its channels fades on its own.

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
    // Samples across and down the picture: its pixels, or its cells in true
    // colour.
    vec2 pictureCells;
    // 1 to light each pixel with its own colour, 0 to light it white by how
    // much of it is face.
    float trueColour;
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
    // The face is white on transparent, premultiplied: its brightest
    // channel is how much of a texel is face.
    vec2 pixel = floor(qt_TexCoord0 * pictureCells);
    float faceTexels = 0.0;
    vec3 colourSum = vec3(0.0);
    for (int j = 0; j < supersample; ++j) {
        for (int i = 0; i < supersample; ++i) {
            vec2 texel = (vec2(float(i), float(j)) + 0.5) / float(supersample);
            vec4 face = texture(targetLevels, (pixel + texel) / pictureCells);
            faceTexels += max(face.r, max(face.g, face.b));
            colourSum += face.rgb;
        }
    }
    float lit = clamp(faceTexels - (litTexels - 1.0), 0.0, 1.0);
    vec3 colour = colourSum / float(supersample * supersample);
    vec3 target = mix(vec3(lit), colour, trueColour);
    vec3 shown = texture(shownLevels, qt_TexCoord0).rgb;

    // Each channel rises or falls towards its target. A channel already there
    // takes the rising branch, which leaves it in place.
    float rise = fadeIn > 0.0 ? max(fadeStep / fadeIn, smallestStep) : 1.0;
    float fall = fadeOut > 0.0 ? max(fadeStep / fadeOut, smallestStep) : 1.0;
    vec3 rising = step(shown, target);
    vec3 level = rising * min(target, shown + rise) + (1.0 - rising) * max(target, shown - fall);
    fragColor = vec4(level, max(level.r, max(level.g, level.b)));
}
