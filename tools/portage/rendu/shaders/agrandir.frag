#version 460
// Agrandissement qui suit les arêtes : douze texels, un noyau de Lanczos étiré le long de l'arête et serré en travers,
// puis borné par les quatre texels voisins. Même principe que FSR 1, écrit pour peu d'instructions.
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 couleur;
layout(binding = 0) uniform sampler2D source;
layout(binding = 0, std140) uniform Reglage { vec4 pas; vec4 bleu; } reglage; // xy : un pixel de la source, zw : sa taille
vec4 noyau(vec4 x, vec4 y, vec2 d, vec2 e, float l) {
    vec4 u = (x * d.x + y * d.y) * e.x, v = (y * d.x - x * d.y) * e.y;
    vec4 r = min(u * u + v * v, vec4(4.0));
    vec4 a = 0.4 * r - 1.0, b = l * r - 1.0;
    return (1.5625 * a * a - 0.5625) * (b * b);
}
void main() {
    vec2 q = uv * reglage.pas.zw - 0.5, f = fract(q), c = (floor(q) + 1.0) * reglage.pas.xy;
    // ordre de textureGather : (0,1) (1,1) (1,0) (0,0)
    vec2 p = reglage.pas.xy;
    vec4 g = textureGather(source, c, 1);
    vec4 gh = textureGather(source, c + vec2(0.0, -2.0) * p, 1), gb = textureGather(source, c + vec2(0.0, 2.0) * p, 1);
    vec4 gg = textureGather(source, c + vec2(-2.0, 0.0) * p, 1), gd = textureGather(source, c + vec2(2.0, 0.0) * p, 1);
    // gradient aux quatre texels du centre, pesé par la position
    vec4 w = vec4((1.0 - f.x) * f.y, f.x * f.y, f.x * (1.0 - f.y), (1.0 - f.x) * (1.0 - f.y));
    vec4 dx = vec4(g.y - gg.y, gd.x - g.x, gd.w - g.w, g.z - gg.z), dy = vec4(gb.w - g.w, gb.z - g.z, g.y - gh.y, g.x - gh.x);
    vec2 d = vec2(dot(dx, w), dot(dy, w));
    float n = dot(d, d);
    vec4 cx = abs(vec4(g.x - gg.y, g.y - g.x, g.z - g.w, g.w - gg.z)) + abs(vec4(g.y - g.x, gd.x - g.y, gd.w - g.z, g.z - g.w));
    vec4 cy = abs(vec4(g.x - g.w, g.y - g.z, g.z - gh.y, g.w - gh.x)) + abs(vec4(gb.w - g.x, gb.z - g.y, g.y - g.z, g.x - g.w));
    float net = clamp(sqrt(n) / (dot(cx + cy, w) + 0.001) * 1.5, 0.0, 1.0);
    net *= net;
    d = n < 0.00001 ? vec2(1.0, 0.0) : d * inversesqrt(n);
    float et = 1.0 / max(abs(d.x), abs(d.y));
    vec2 e = vec2(1.0 + (et - 1.0) * net, 1.0 - 0.5 * net);
    float l = 0.5 - 0.29 * net;
    vec4 rc = textureGather(source, c, 0), bc = textureGather(source, c, 2);
    vec4 x0 = vec4(0.0, 1.0, 1.0, 0.0) - f.x, y0 = vec4(1.0, 1.0, 0.0, 0.0) - f.y;
    vec4 k = noyau(x0, y0, d, e, l);
    vec3 s = vec3(dot(rc, k), dot(g, k), dot(bc, k));
    float t = dot(k, vec4(1.0));
    // les huit texels de la croix, par paires : un filtrage bilinéaire en lit deux d'un coup
    vec4 kx = noyau(vec4(-1.0, -1.0, 2.0, 2.0) - f.x, vec4(0.0, 1.0, 0.0, 1.0) - f.y, d, e, l);
    vec4 ky = noyau(vec4(0.0, 1.0, 0.0, 1.0) - f.x, vec4(-1.0, -1.0, 2.0, 2.0) - f.y, d, e, l);
    vec4 a = vec4(kx.x + kx.y, kx.z + kx.w, ky.x + ky.y, ky.z + ky.w);
    vec4 o = clamp(vec4(kx.y, kx.w, ky.y, ky.w) / (a + vec4(equal(a, vec4(0.0)))), 0.0, 1.0);
    vec2 h = c - 0.5 * p;
    s += textureLod(source, h + vec2(-1.0, o.x) * p, 0.0).rgb * a.x + textureLod(source, h + vec2(2.0, o.y) * p, 0.0).rgb * a.y;
    s += textureLod(source, h + vec2(o.z, -1.0) * p, 0.0).rgb * a.z + textureLod(source, h + vec2(o.w, 2.0) * p, 0.0).rgb * a.w;
    t += dot(a, vec4(1.0));
    vec3 bas = vec3(min(min(rc.x, rc.y), min(rc.z, rc.w)), min(min(g.x, g.y), min(g.z, g.w)), min(min(bc.x, bc.y), min(bc.z, bc.w)));
    vec3 haut = vec3(max(max(rc.x, rc.y), max(rc.z, rc.w)), max(max(g.x, g.y), max(g.z, g.w)), max(max(bc.x, bc.y), max(bc.z, bc.w)));
    vec3 o_ = clamp(s / t, bas, haut);
    couleur = vec4(reglage.bleu.x > 0.5 ? o_.bgr : o_, 1.0); // tampon d'écran de la PS4 : bleu en premier
}
