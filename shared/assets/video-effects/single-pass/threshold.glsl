#version 120
uniform sampler2D tex;
uniform float     threshold;
uniform float     alpha;
// colorMode: 0 = white (original), 1 = theme primary, 2 = theme secondary, 3 = theme accent.
// Recolours the "white" (above-threshold) side; the black side is unchanged.
uniform int       colorMode;
uniform vec3      themePrimary;
uniform vec3      themeSecondary;
uniform vec3      themeAccent;
varying vec2 vTexCoord;
void main() {
    vec3  original = texture2D(tex, vTexCoord).rgb;
    float luma     = dot(original, vec3(0.299, 0.587, 0.114));
    vec3  hi       = vec3(1.0);
    if      (colorMode == 1) hi = themePrimary;
    else if (colorMode == 2) hi = themeSecondary;
    else if (colorMode == 3) hi = themeAccent;
    vec3  effect   = hi * step(threshold, luma);
    gl_FragColor   = vec4(mix(original, effect, alpha), alpha);
}
