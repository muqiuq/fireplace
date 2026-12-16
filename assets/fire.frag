in vec2 uv;
out vec4 color;
uniform sampler2D hearth;
uniform sampler2D wood;
uniform vec4 poses[5];
uniform vec4 surfaces[5];
uniform sampler2D field;
uniform sampler2D letter;
uniform vec4 hidden; // center, ink height and strength of a single letter
uniform sampler2D noiseMap;
uniform float time;
uniform float heat;
uniform float burnPhase;
uniform float brightness;
uniform float texelScale;
#ifdef CHEMISTRY
uniform sampler2D tint;  // premultiplied flame color and coverage from the chemicals
uniform vec4 tintLight;  // average color and strength for light on the hearth

// Keep the luminance of the regular flame and swap only its hue, so shape,
// flicker and core stay the same. The hottest part of the core stays pale.
vec3 recolor(vec3 c, vec3 hue, float amount) {
    float l = dot(c, vec3(0.30,0.55,0.15));
    float h = dot(hue, vec3(0.30,0.55,0.15));
    vec3 colored = hue * l / (0.35 + 0.65*h);
    colored = mix(colored, vec3(l), 0.35*smoothstep(0.75,1.6,l));
    return mix(c, colored, amount);
}
#endif

// Thin luminous reaction sheets wrap a brighter, optically thicker core.
vec3 flame(float gas, float detail) {
    float d = gas * (0.52 + detail * 0.91);
    float body = smoothstep(0.05, 0.48, d);
    float core = smoothstep(0.24, 0.87, d);
    float rim = 1.0 - smoothstep(0.0, 0.13, abs(d - 0.251));
    float halo = smoothstep(0.0, 0.28, d);
    vec3 c = vec3(0.33,0.074,0.013) * halo;
    c += vec3(1.0,0.46,0.047) * body;
    c += vec3(0.63,0.81,0.63) * core;
    c += vec3(0.34,0.18,0.063) * rim;
    return c;
}

// Transform into the piece's local coordinates. The grain and burn front
// stay attached to the wood as its support collapses.
float timber(vec2 pixel, vec4 pose, vec4 surface, float light, float pulse,
             inout vec3 base) {
    vec2 v = pixel - pose.xy;
    vec2 local = vec2(dot(v,pose.zw),dot(v,vec2(-pose.w,pose.z)));
    vec2 pos = local / vec2(0.5*surface.x,surface.y);
    if (abs(pos.x)>1.0 || abs(pos.y)>1.3) return 0.0;

    vec2 st = vec2(0.5+0.5*pos.x,1.0-(surface.z-85.0*pos.y)/1024.0);
    vec4 bark = textureLod(wood,st,log2(texelScale*1430.0/surface.x));
    vec3 patchiness = textureLod(noiseMap,st*vec2(1.45,2.1),0.0).rgb;
    float grain = textureLod(noiseMap,st*vec2(5.0,12.0),0.0).r;
    // Lower-density material and exposed edges turn to ash first. The
    // remaining cross section recedes unevenly through the bark texture.
    float age = surface.w;
    float wear = (patchiness.r-0.5)*0.15 + (grain-0.5)*0.095;
    // A rounded cross section narrows from both ends. Reduce the
    // erosion noise at the very end so ash stays grounded.
    vec2 bias = abs(pos)*vec2(0.86,0.83);
    float edge = max(bias.x,bias.y) + 0.26*min(bias.x,bias.y);
    float depth = 1.0 - 0.52*edge*edge - age + wear*(1.0-age*0.52);
    float cover = smoothstep(-0.015,0.023,depth) * smoothstep(0.05,0.93,bark.a);
    cover *= smoothstep(0.0,0.07,1.0-age);
    cover *= smoothstep(44.0,74.0,pixel.y + 25.0*(grain-0.5));

    float charred = 1.0-smoothstep(0.18,0.75,depth);
    float ash = (1.0-smoothstep(0.04,0.26,depth))*smoothstep(0.33,0.69,patchiness.g);
    float rim = smoothstep(0.45,1.07,abs(pos.y));
    float cracks = 1.0-smoothstep(0.034,0.163,bark.g);
    // Heat diffuses beneath the fixed grain much more slowly than the
    // reflected firelight. Each fissure brightens and cools independently.
    vec2 pockets = textureLod(noiseMap,st*vec2(0.71,1.5)+burnPhase*vec2(3.0,-2.0),0.0).rg-0.5;
    float smolder = dot(pockets,vec2(1.13,0.68));
    float hot = patchiness.b + pulse*0.36 + light*0.25 + smolder;
    ash *= 1.0 - 0.42*smoothstep(0.05,0.32,smolder);
    float glow = smoothstep(0.24,0.73,hot);
    float ember = (1.0-smoothstep(0.0,0.075,abs(depth-0.074))) * (0.056+grain*0.5)
                + cracks*charred*(0.18+rim*0.52);
    vec3 body = bark.rgb * vec3(0.76,0.54,0.39) * (0.62+0.88*light+rim*0.65);
    body *= 1.0-0.62*charred;
    body += vec3(0.64,0.51,0.43)*ash*(bark.g+0.25);
    body += vec3(0.90,0.265,0.044)*ember*glow*(1.0-0.63*ash);
    body += vec3(0.50,0.18,0.035)*rim*light;
    // Heat travels through small pockets under the bark, exposing thin
    // veins as the surface chars. The underside catches the coal light.
    float coalLight = smoothstep(0.22,0.98,-pos.y + (patchiness.g-0.5)*0.46);
    float vein = smoothstep(0.39,0.83,hot + 0.36*(grain-0.5)) * cracks;
    body += vec3(0.59,0.198,0.042)*(0.26+0.74*charred)*vein;
    body += vec3(0.69,0.24,0.038)*coalLight*(0.30+0.75*glow)*(0.44+0.66*grain);
    // At first only reflected light touches the split wood. Heat creeps
    // up from the underside at different rates along the grain.
    float ignition = smoothstep(0.02,0.09,age) *
                     smoothstep(0.021,0.24,age - 0.05*pos.y + 0.06*(patchiness.g-0.5));
    vec3 raw = bark.rgb * vec3(1.08,0.84,0.62) * (0.49+0.75*light+0.16*pos.y);
    raw += vec3(0.13,0.065,0.023)*(0.4+grain+0.4*light);
    raw += vec3(0.17,0.072,0.018)*rim*light;
    base = mix(base,mix(raw,body,ignition),cover);
    return cover;
}

void main() {
    vec2 p = uv * vec2(2.391, 1.0);
    // Velocities are exact multiples of 1/256, keeping noise continuous
    // when the animation clock wraps after 256 seconds.
    float t = time / 256.0;
    vec3 swirl = texture(noiseMap,p*vec2(1.1,0.57) + vec2(23.0,-171.0)*t).rgb - 0.5;
    vec2 q = p + swirl.xy * vec2(0.114,0.045);
    vec3 fold = texture(noiseMap, q*vec2(2.5,1.10) + vec2(-52.0,-378.0)*t).rgb - 0.5;
    vec3 fine = texture(noiseMap, q*vec2(5.1,1.92) + vec2(17.0,-966.0)*t).rgb - 0.5;

    vec2 offset = (swirl.xy + 0.4 * fold.xy + 0.11 * fine.xy) * vec2(0.064,0.061);
    offset *= 0.36 + smoothstep(0.13,0.82,uv.y);
    vec4 fire = texture(field, uv + offset);
    vec4 unwarped = texture(field,uv);
#ifdef CHEMISTRY
    vec4 dye = texture(tint, uv + offset);
    vec3 hue = dye.rgb / max(dye.a, 0.004);
    float stain = smoothstep(0.02,0.45,dye.a);
    float flash = smoothstep(0.55,1.0,dye.a);
#endif
    float light = unwarped.a;
    float haze = (light+fire.r) * smoothstep(0.4,0.7,uv.y);
    vec3 scene = texture(hearth, uv + haze * fold.xy * vec2(0.003,0.008)).rgb;
    float flicker = 0.56*swirl.z + 0.34*fold.z + 0.23*fine.z;
    float bounce = (0.64 + 1.21 * light + 0.26*flicker) * (0.74 + 0.26*heat);
    vec3 base = scene * vec3(bounce, bounce*0.88, bounce*0.79);
    float pulse = texture(noiseMap, p*vec2(1.7,2.5) + t*vec2(11.0,7.0)).r;
    float coals = smoothstep(0.15,0.57,scene.r-scene.b);
    base += coals*vec3(0.55,0.19,0.024)*(0.32+pulse);

    float mound = smoothstep(0.0,0.10,uv.y)*(1.0-smoothstep(0.1,0.24,uv.y));
    float center = 1.0-smoothstep(0.18,0.465,abs(uv.x-0.5));
    base += vec3(0.68,0.228,0.032) * mound * center * (0.42+pulse);
    vec3 visible = vec3(1.0);
    if (uv.y<0.58) {
        vec2 pixel = uv * vec2(1939.0,811.0);
        for (int i=0;i<5;++i) {
            if (surfaces[i].w>=1.0) continue;
            float cover = timber(pixel,poses[i],surfaces[i],light,pulse-0.5,base);
            visible.r *= 1.0-cover;
            if (i>=2) visible.g *= 1.0-cover;
        }
        visible *= smoothstep(0.053,0.093,uv.y);
    }
    vec3 gas = fire.rgb * visible;
    gas.gb *= 1.0-smoothstep(0.30,0.409,abs(uv.x-0.5));
    gas *= 1.0 - 0.55*smoothstep(0.64,1.0,uv.y);
#ifdef CHEMISTRY
    base += recolor(vec3(0.37,0.145,0.036), tintLight.rgb, 0.45*tintLight.a) * light;
#else
    base += vec3(0.37,0.145,0.036) * light;
#endif

    float grain = 0.50 + 0.68*fold.z + 0.41*fine.z + 0.91*swirl.z;
    vec3 behind = flame(gas.r,grain);
    vec3 between = flame(gas.g,1.0-grain);
    vec3 front = flame(gas.b,grain);
    // Short, transparent blue-violet tongues at the foot of the fire.
    vec3 blue = vec3(0.14,0.21,0.37);
    float violet = smoothstep(0.09,0.42,gas.b);
    front = mix(front*0.74,blue*violet,1.0-smoothstep(0.045,0.16,uv.y));
    float height = uv.y + 0.09*swirl.x;
    between = mix(blue*smoothstep(0.06,0.44,gas.g),between,0.43+0.57*smoothstep(0.14,0.31,height));
#ifdef CHEMISTRY
    behind = recolor(behind, hue, stain) * (1.0 + 0.6*flash);
    between = recolor(between, hue, stain) * (1.0 + 0.6*flash);
    front = recolor(front, hue, 0.5*stain);
#endif
    vec3 firelight = behind + between*0.97 + front*0.68;
    float scatter = dot(unwarped.rgb*visible,vec3(0.53,0.33,0.12));
#ifdef CHEMISTRY
    firelight += scatter*recolor(vec3(1.31,0.51,0.097), hue, 0.7*stain);
#else
    firelight += scatter*vec3(1.31,0.51,0.097);
#endif
    vec3 radiance = base + firelight * (1.0 - 0.68*base);
    // Gentle highlight rolloff retains detail in overlapping yellow cores.
    vec3 excess = max(radiance - 0.83, 0.0);
    vec3 lightOut = min(radiance,0.83) + 0.19*excess/(0.14+excess);
    if (hidden.w>0.0) {
        // Let the same eddies bend the stroke and the flame around it.
        // Only visible gas can change color. Gaps in a flame cut through the letter.
        vec2 local = (uv-hidden.xy)*vec2(2.391,1.0)/hidden.z;
        if (abs(local.x)<1.25 && abs(local.y)<0.9) {
            local += (swirl.xy + 0.38*fold.xy + 0.12*fine.xy)*vec2(0.21,0.14);
            vec2 st = 0.5 + local*vec2(1.12,-1.0)*(176.0/512.0);
            float stroke = textureLod(letter,st,2.55).r;
#ifdef CHEMISTRY
            // Blue and green flames have little red. Follow the brightest channel.
            float burning = smoothstep(0.08,0.68,max(firelight.r,max(firelight.g,firelight.b)));
#else
            float burning = smoothstep(0.08,0.68,firelight.r);
#endif
            float trace = hidden.w*stroke*burning*(1.0+0.64*flicker);
            lightOut *= 1.0 - vec3(0.04,0.20,0.34)*trace;
        }
    }
    color = vec4(brightness*lightOut,1.0);
}
