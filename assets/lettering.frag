in vec2 uv;
out vec4 color;
uniform sampler2D glyph;
uniform sampler2D noiseMap;
uniform float time;
uniform float fade;
uniform float scale;
uniform int effect;

float ink(vec2 p, float blur) {
    return textureLod(glyph,p,blur).r;
}

void main() {
    // Rasterized glyphs use a top-left origin. Mipmap levels hold softened
    // outlines for bloom and for the rising smoke trails.
    vec2 p = vec2(uv.x,1.0-uv.y);
    vec2 n = texture(noiseMap,p*vec2(4.3,0.8)+vec2(0.04,0.43)*time).rg-0.5;
    vec2 fine = texture(noiseMap,p*vec2(15.0,2.4)+vec2(0.03,1.21)*time).rg-0.5;
    float edge = smoothstep(0.0,0.08,min(p.y,1.0-p.y));
    float age = 1.0-fade;
    float core = ink(p,scale);
    float halo = ink(p,4.4);
    float shadow = ink(p,5.7);
    vec3 light = vec3(1.0,0.87,0.61)*core + vec3(0.41,0.13,0.02)*halo;
    float cover = core;
    if (effect==2) {
        vec2 grain = texture(noiseMap,p*vec2(39.0,12.0)).rg;
        float hot = smoothstep(0.18,0.74,grain.r+0.52*n.x+0.29*fine.y);
        float speck = smoothstep(0.57,0.82,grain.g + fine.x*0.7);
        light = mix(vec3(0.58,0.11,0.01),vec3(1.0,0.73,0.26),hot)*core
              + vec3(1.0,0.36,0.02)*halo*(0.42+speck*2.5);
    } else if (effect==3) {
        vec2 drift = p + (n+fine*0.27)*vec2(0.009,0.045)*(1.0+5.0*age);
        drift.y += 0.22*age;
        float mist = ink(drift+vec2(0.014*n.y,0.073+n.x*0.16),4.2);
        cover = ink(drift,max(1.9,scale));
        light = vec3(0.94,0.89,0.84)*(cover*(0.85+fine.r*0.45)+mist*0.54+halo*0.18);
    }
    float shade = smoothstep(0.01,0.22,shadow)*0.83;
    color = vec4(light,max(cover,shade))*fade*edge;
}
