#version 460
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 couleur;
layout(binding = 0) uniform sampler2D source;
layout(binding = 0, std140) uniform Reglage { vec4 pas; vec4 bleu; } reglage;
void main() {
    vec3 c = textureLod(source, uv, 0.0).rgb;
    couleur = vec4(reglage.bleu.x > 0.5 ? c.bgr : c, 1.0);
}
