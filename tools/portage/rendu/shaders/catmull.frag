#version 460
// Agrandissement bicubique (Catmull-Rom) en cinq lectures bilinéaires, borné par le voisinage.
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 couleur;
layout(binding = 0) uniform sampler2D source;
layout(binding = 0, std140) uniform Reglage { vec4 pas; vec4 bleu; } reglage; // xy : un pixel de la source, zw : sa taille
void main() {
    vec2 q = uv * reglage.pas.zw, c = floor(q - 0.5) + 0.5, f = q - c;
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f)), w3 = f * f * (-0.5 + 0.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f)), w12 = 1.0 - w0 - w3;
    vec2 t0 = (c - 1.0) * reglage.pas.xy, t3 = (c + 2.0) * reglage.pas.xy, t = (c + w2 / w12) * reglage.pas.xy;
    vec3 m = textureLod(source, t, 0.0).rgb;
    vec3 a = textureLod(source, vec2(t.x, t0.y), 0.0).rgb, b = textureLod(source, vec2(t0.x, t.y), 0.0).rgb;
    vec3 d = textureLod(source, vec2(t3.x, t.y), 0.0).rgb, e = textureLod(source, vec2(t.x, t3.y), 0.0).rgb;
    vec4 k = vec4(w12.x * w0.y, w0.x * w12.y, w3.x * w12.y, w12.x * w3.y);
    float n = w12.x * w12.y;
    vec3 s = (m * n + a * k.x + b * k.y + d * k.z + e * k.w) / (n + k.x + k.y + k.z + k.w);
    vec3 o_ = clamp(s, min(m, min(min(a, b), min(d, e))), max(m, max(max(a, b), max(d, e))));
    couleur = vec4(reglage.bleu.x > 0.5 ? o_.bgr : o_, 1.0); // tampon d'écran de la PS4 : bleu en premier
}
