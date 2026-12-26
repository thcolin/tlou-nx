#version 460
// Anticrénelage à la taille du rendu : l'arête se lit sur le vert des quatre coins, la couleur se moyenne le long d'elle.
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 couleur;
layout(binding = 0) uniform sampler2D source;
layout(binding = 0, std140) uniform Reglage { vec4 pas; } reglage; // xy : un pixel de la source
void main() {
    vec2 p = reglage.pas.xy;
    vec3 m = textureLod(source, uv, 0.0).rgb;
    float no = textureLodOffset(source, uv, 0.0, ivec2(-1, -1)).g, ne = textureLodOffset(source, uv, 0.0, ivec2(1, -1)).g;
    float so = textureLodOffset(source, uv, 0.0, ivec2(-1, 1)).g, se = textureLodOffset(source, uv, 0.0, ivec2(1, 1)).g;
    float bas = min(m.g, min(min(no, ne), min(so, se))), haut = max(m.g, max(max(no, ne), max(so, se)));
    couleur = vec4(m, 1.0);
    if (haut - bas < max(0.05, haut * 0.2)) return;
    vec2 d = vec2((so + se) - (no + ne), (no + so) - (ne + se));
    float r = max((no + ne + so + se) * 0.03125, 0.0078125);
    d = clamp(d / (min(abs(d.x), abs(d.y)) + r), -4.0, 4.0) * p;
    vec3 a = 0.5 * (textureLod(source, uv - d * 0.166667, 0.0).rgb + textureLod(source, uv + d * 0.166667, 0.0).rgb);
    vec3 b = 0.5 * a + 0.25 * (textureLod(source, uv - d * 0.5, 0.0).rgb + textureLod(source, uv + d * 0.5, 0.0).rgb);
    couleur.rgb = mix(m, b.g < bas || b.g > haut ? a : b, 0.65); // tout l'adoucissement efface les textures fines
}
