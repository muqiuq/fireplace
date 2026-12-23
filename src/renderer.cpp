#include "renderer.hpp"
#include "space.hpp"
#include "hearth.hpp"
#include "gl.hpp"
#include "lettering.hpp"

#include <png.h>

#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
#ifdef __APPLE__
constexpr auto version = "#version 150 core\n";
#else
constexpr auto version = "#version 300 es\nprecision highp float;\nprecision highp sampler2D;\n";
#endif

constexpr auto vertexSource = R"(
out vec2 uv;
uniform vec2 crop;
void main() {
    vec2 p = vec2(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0);
    gl_Position = vec4(p,0.0,1.0);
    uv = 0.5 + p * 0.5 * crop;
}
)";
constexpr auto sparkVertex = R"(
in vec2 position;
in vec3 particle;
out vec3 local;
void main() {
    gl_Position = vec4(position,0.0,1.0);
    local = particle;
}
)";
constexpr auto sparkFragment = R"(
in vec3 local;
out vec4 color;
void main() {
    float r2 = dot(local.xy,local.xy);
    float core = max(0.0,1.0 - 3.0*r2);
    float halo = max(0.0,1.0 - r2);
    vec3 tint = local.z<0.0 ? vec3(0.84,0.39,0.09) : vec3(1.0);
    color = vec4((vec3(1.0,0.59,0.16)*core + vec3(0.55,0.11,0.008)*halo*halo)*abs(local.z)*tint,1.0);
}
)";
// Falling crystals keep their own color. Burning grains take on the flame color.
constexpr auto colorSparkFragment = R"(
in vec3 local;
out vec4 color;
uniform vec3 hue;
uniform vec3 dust;
void main() {
    float r2 = dot(local.xy,local.xy);
    float core = max(0.0,1.0 - 3.0*r2);
    float halo = max(0.0,1.0 - r2);
    vec3 hot = local.z<0.0 ? dust*0.8 : mix(vec3(1.0),hue,0.55);
    color = vec4((hot*core + hue*0.5*halo*halo)*abs(local.z),1.0);
}
)";
// BT.709 limited range. The decoder converts every video to it.
constexpr auto videoFragment = R"(
in vec2 uv;
out vec4 color;
uniform sampler2D luma;
uniform sampler2D blue;
uniform sampler2D red;
void main() {
    vec2 p = vec2(uv.x,1.0-uv.y);
    float y = 1.16438*(texture(luma,p).r-0.062745);
    float u = texture(blue,p).r-0.501961;
    float v = texture(red,p).r-0.501961;
    color = vec4(clamp(vec3(y+1.79274*v,y-0.21325*u-0.53291*v,y+2.11240*u),0.0,1.0),1.0);
}
)";
constexpr auto chemistryDefine = "#define CHEMISTRY\n";

std::string readFile(const std::string& path) {
    std::ifstream file(path);
    if (!file) throw std::runtime_error("Cannot read " + path);
    return {std::istreambuf_iterator<char>(file), {}};
}

GLuint compile(GLenum type, const char* source, const char* defines) {
    const char* parts[] = {version, defines, source};
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 3, parts, nullptr);
    glCompileShader(shader);
    GLint ok;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char message[4096]{};
        glGetShaderInfoLog(shader, sizeof(message), nullptr, message);
        glDeleteShader(shader);
        throw std::runtime_error(std::string("Shader compile failed\n") + message);
    }
    return shader;
}

GLuint linkProgram(const char* vertex, const char* fragment, const char* defines="") {
    GLuint prog = glCreateProgram();
    try {
        for (auto type : {GL_VERTEX_SHADER, GL_FRAGMENT_SHADER}) {
            auto shader = compile(type, type == GL_VERTEX_SHADER ? vertex : fragment, defines);
            glAttachShader(prog, shader);
            glDeleteShader(shader);
        }
        glBindAttribLocation(prog, 0, "position");
        glBindAttribLocation(prog, 1, "particle");
        glLinkProgram(prog);
        GLint ok;
        glGetProgramiv(prog, GL_LINK_STATUS, &ok);
        if (!ok) {
            char message[4096]{};
            glGetProgramInfoLog(prog, sizeof(message), nullptr, message);
            throw std::runtime_error(std::string("Shader link failed\n") + message);
        }
        return prog;
    } catch (...) {
        glDeleteProgram(prog);
        throw;
    }
}

void allocate(GLuint handle, int w, int h, const void* pixels, GLint wrap=GL_CLAMP_TO_EDGE) {
    glBindTexture(GL_TEXTURE_2D,handle);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap);
}

void loadImage(GLuint handle, const std::string& path, int width, int height, bool premultiply=false) {
    png_image image{};
    image.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_file(&image, path.c_str()))
        throw std::runtime_error(path + " - " + image.message);
    if (image.width != unsigned(width) || image.height != unsigned(height)) {
        png_image_free(&image);
        throw std::runtime_error("Unexpected dimensions for " + path);
    }
    image.format = PNG_FORMAT_RGBA;
    std::vector<unsigned char> pixels(PNG_IMAGE_SIZE(image));
    if (!png_image_finish_read(&image,nullptr,pixels.data(),-width*4,nullptr))
        throw std::runtime_error(path + " - " + image.message);
    // Transparent edges must not blend with the color behind them.
    if (premultiply) for (size_t i=0; i<pixels.size(); i+=4)
        for (int c=0; c<3; ++c) pixels[i+c]=static_cast<unsigned char>(pixels[i+c]*pixels[i+3]/255);
    allocate(handle,width,height,pixels.data());
}

// A seamless four-octave vector noise tile, generated once at startup.
void makeNoise(GLuint handle) {
    constexpr int size = 256;
    std::mt19937 rng(12345);
    std::vector<unsigned char> pixels(size*size*4);
    for (int channel=0; channel<3; ++channel) {
        std::vector<float> sum(size*size);
        float amplitude = 0.63f;
        for (int n=8; n<=64; n*=2) {
            std::vector<float> values(n*n);
            for (auto& v : values) v = float(rng()>>8)/16777216.0f-0.5f;
            auto at = [&](int x, int y) { return values[(y%n)*n+x%n]; };
            auto curve = [](float t) { return t*t*(3.0f-2.0f*t); };
            for (int y=0; y<size; ++y) {
                float py = float(y*n)/size;
                int j = int(py);
                float v = curve(py-j);
                for (int x=0; x<size; ++x) {
                    float px = float(x*n)/size;
                    int i = int(px);
                    float u = curve(px-i);
                    float a = at(i,j)*(1-u) + at(i+1,j)*u;
                    float b = at(i,j+1)*(1-u) + at(i+1,j+1)*u;
                    sum[y*size+x] += (a*(1-v) + b*v)*amplitude;
                }
            }
            amplitude *= 0.52f;
        }
        for (int i=0; i<size*size; ++i)
            pixels[4*i+channel] = static_cast<unsigned char>(std::clamp(0.5f+sum[i],0.0f,1.0f)*255);
    }
    allocate(handle,size,size,pixels.data(),GL_REPEAT);
}
} // namespace

unsigned gl::program(const char* vertex,const char* fragment) { return linkProgram(vertex,fragment); }
void gl::picture(unsigned texture,const std::string& path,int width,int height) {
    loadImage(texture,path,width,height,true);
}

Renderer::Renderer(const std::string& assetPath) : assets(assetPath) {
    std::cout << "GPU " << glGetString(GL_RENDERER) << " / " << glGetString(GL_VERSION) << '\n';
    glGenVertexArrays(1,&vao);
    glBindVertexArray(vao);
    glGenBuffers(1,&buffer);
    glBindBuffer(GL_ARRAY_BUFFER,buffer);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,5*sizeof(float),nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1,3,GL_FLOAT,GL_FALSE,5*sizeof(float),reinterpret_cast<void*>(2*sizeof(float)));
    glGenTextures(4,textures);
    glGenTextures(1,&target);
    glGenFramebuffers(1,&framebuffer);
    loadImage(textures[0],assets+"embers.png",hearth::width,hearth::height);
    loadImage(textures[3],assets+"wood.png",1536,1024);
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
    allocate(textures[1],Fire::width,Fire::height,nullptr);
    glGenTextures(1,&tintTexture);
    allocate(tintTexture,Fire::width,Fire::height,nullptr);
    makeNoise(textures[2]);
    labelProgram = linkProgram(vertexSource,readFile(assets+"lettering.frag").c_str());
    glUseProgram(labelProgram);
    glUniform2f(glGetUniformLocation(labelProgram,"crop"),1,1);
    glUniform1i(glGetUniformLocation(labelProgram,"glyph"),4);
    glUniform1i(glGetUniformLocation(labelProgram,"noiseMap"),2);
    sparkProgram = linkProgram(sparkVertex,sparkFragment);
    colorSparkProgram = linkProgram(sparkVertex,colorSparkFragment);
    reload();
}

Renderer::~Renderer() {
    space.reset();
    glDeleteProgram(program);
    glDeleteProgram(chemistryProgram);
    glDeleteProgram(sparkProgram);
    glDeleteProgram(colorSparkProgram);
    glDeleteProgram(labelProgram);
    glDeleteProgram(videoProgram);
    glDeleteTextures(3,planes);
    glDeleteProgram(slotProgram);
    glDeleteTextures(1,&slotTexture);
    glDeleteBuffers(1,&slotBuffer);
    glDeleteVertexArrays(1,&slotArray);
    for (auto& [key,text]:texts) glDeleteTextures(1,&text.texture);
    glDeleteTextures(1,&note.texture);
    glDeleteTextures(1,&embers.texture);
    glDeleteTextures(1,&smoke.texture);
    glDeleteTextures(1,&pairing.texture);
    glDeleteTextures(4,textures);
    glDeleteTextures(1,&tintTexture);
    glDeleteTextures(1,&target);
    glDeleteFramebuffers(1,&framebuffer);
    glDeleteBuffers(1,&buffer);
    glDeleteVertexArrays(1,&vao);
}

void Renderer::reload() {
    // Without chemicals the preprocessor removes every color change, so the
    // regular program is the same shader as before. Keep both if either fails.
    auto source = readFile(assets+"fire.frag");
    GLuint fresh = linkProgram(vertexSource,source.c_str());
    GLuint colored;
    try { colored = linkProgram(vertexSource,source.c_str(),chemistryDefine); }
    catch (...) {
        glDeleteProgram(fresh);
        throw;
    }
    glDeleteProgram(program);
    glDeleteProgram(chemistryProgram);
    program = fresh;
    chemistryProgram = colored;
    for (GLuint p : {chemistryProgram, program}) {
        glUseProgram(p);
        glUniform1i(glGetUniformLocation(p,"hearth"),0);
        glUniform1i(glGetUniformLocation(p,"field"),1);
        glUniform1i(glGetUniformLocation(p,"noiseMap"),2);
        glUniform1i(glGetUniformLocation(p,"wood"),3);
        glUniform1i(glGetUniformLocation(p,"letter"),4);
    }
    glUseProgram(chemistryProgram);
    glUniform1i(glGetUniformLocation(chemistryProgram,"tint"),5);
    glUseProgram(program);
}

void Renderer::resizeTarget(int w, int h) {
    glBindFramebuffer(GL_FRAMEBUFFER,framebuffer);
    if (w==targetWidth && h==targetHeight) return;
    allocate(target,w,h,nullptr);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,target,0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE)
        throw std::runtime_error("Cannot allocate offscreen render target.");
    targetWidth=w;
    targetHeight=h;
}

void Renderer::draw(Fire& fire, int width, int height, int limit, const DisplayState& state) {
    space.reset();
    if (!state.burn.power) {
        glBindFramebuffer(GL_FRAMEBUFFER,0);
        glViewport(0,0,width,height);
        glClearColor(0,0,0,1);
        glClear(GL_COLOR_BUFFER_BIT);
        drawLabel(pairing,state.pin,Effect::Plain,0.65f,0,1,width,height);
        return;
    }
    int w = limit>0 ? std::min(limit,width) : width;
    int h = std::max(1,int(std::lround(double(w)*height/width)));
    if (w<width) resizeTarget(w,h);
    else glBindFramebuffer(GL_FRAMEBUFFER,0);
    glViewport(0,0,w,h);
    active = fire.tinted() ? chemistryProgram : program;
    glUseProgram(active);
    float ratio = float(width)/height/hearth::aspect;
    float sx = std::min(1.0f,ratio), sy = std::min(1.0f,1.0f/ratio);
    glUniform2f(glGetUniformLocation(active,"crop"),sx,sy);
    glUniform1f(glGetUniformLocation(active,"time"),float(std::fmod(fire.seconds(),256.0)));
    glUniform1f(glGetUniformLocation(active,"heat"),fire.heat());
    glUniform1f(glGetUniformLocation(active,"burnPhase"),float(std::fmod(fire.burnSeconds()/512,1.0)));
    glUniform1f(glGetUniformLocation(active,"brightness"),state.brightness*0.01f*std::min(1.f,state.burn.level()*8));
    float poses[4*Burn::capacity], surfaces[4*Burn::capacity];
    for (int i=0; i<Burn::capacity; ++i) {
        const auto& log = fire.wood().logs[i];
        poses[4*i] = log.x;
        poses[4*i+1] = log.y;
        poses[4*i+2] = log.cosine;
        poses[4*i+3] = log.sine;
        surfaces[4*i] = log.length;
        surfaces[4*i+1] = log.radius;
        surfaces[4*i+2] = log.atlasY;
        surfaces[4*i+3] = log.age;
    }
    glUniform1f(glGetUniformLocation(active,"texelScale"),hearth::height*sy/h);
    glUniform4fv(glGetUniformLocation(active,"poses[0]"),Burn::capacity,poses);
    glUniform4fv(glGetUniformLocation(active,"surfaces[0]"),Burn::capacity,surfaces);
    for (int i=0; i<4; ++i) {
        glActiveTexture(GL_TEXTURE0+i);
        glBindTexture(GL_TEXTURE_2D,textures[i]);
    }
    glActiveTexture(GL_TEXTURE1);
    const auto& field=fire.texture();
    glTexSubImage2D(GL_TEXTURE_2D,0,0,0,Fire::width,Fire::height,GL_RGBA,GL_UNSIGNED_BYTE,
                    field.data());
    if (active==chemistryProgram) {
        const auto& light=fire.tintLight();
        glUniform4f(glGetUniformLocation(active,"tintLight"),light[0],light[1],light[2],light[3]);
        glActiveTexture(GL_TEXTURE5);
        glBindTexture(GL_TEXTURE_2D,tintTexture);
        glTexSubImage2D(GL_TEXTURE_2D,0,0,0,Fire::width,Fire::height,GL_RGBA,GL_UNSIGNED_BYTE,
                        fire.tint());
    }
    bindFlame(state.flames,field,fire.wood(),sx,sy);
    glDrawArrays(GL_TRIANGLES,0,3);
    drawSparks(fire,sx,sy);
    drawColorSparks(fire,sx,sy);
    auto caption=[&](Label& label,const Caption& text,Effect effect,float y) {
        float fade=std::min({1.0f,text.elapsed*3.0f,text.remaining*2.0f});
        drawLabel(label,text.message,effect,y,text.elapsed,fade,w,h);
    };
    caption(embers,state.embers,Effect::Embers,0.20f);
    caption(smoke,state.smoke,Effect::Smoke,state.pin.empty()?0.76f:0.58f);
    drawLabel(pairing,state.pin,Effect::Plain,state.smoke.message.empty()?0.77f:0.88f,0,1,w,h);
    if (w<width) {
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,0);
        glBlitFramebuffer(0,0,w,h,0,0,width,height,GL_COLOR_BUFFER_BIT,GL_LINEAR);
        glBindFramebuffer(GL_READ_FRAMEBUFFER,0);
    }
    if (auto err = glGetError()) throw std::runtime_error("GL error " + std::to_string(err));
}

void Renderer::drawVideo(const VideoFrame& frame,int width,int height,const std::string& label) {
    constexpr int unit=6; // Units 0 to 5 belong to the fire and its lettering.
    if (!videoProgram) {
        videoProgram=linkProgram(vertexSource,videoFragment);
        glUseProgram(videoProgram);
        glUniform2f(glGetUniformLocation(videoProgram,"crop"),1,1);
        int i=0;
        for (const char* name:{"luma","blue","red"}) glUniform1i(glGetUniformLocation(videoProgram,name),unit+i++);
        glGenTextures(3,planes);
    }
    bool resized=videoWidth!=frame.width || videoHeight!=frame.height;
    // A paused or slower video repeats pictures. Upload each one once.
    bool upload=uploaded!=frame.serial;
    glPixelStorei(GL_UNPACK_ALIGNMENT,1);
    const auto* data=frame.data.get();
    for (int i=0; i<3; ++i) {
        int w=i ? frame.width/2 : frame.width, h=i ? frame.height/2 : frame.height;
        glActiveTexture(GL_TEXTURE0+unit+i);
        glBindTexture(GL_TEXTURE_2D,planes[i]);
        if (resized) {
            glTexImage2D(GL_TEXTURE_2D,0,GL_R8,w,h,0,GL_RED,GL_UNSIGNED_BYTE,data);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        } else if (upload) glTexSubImage2D(GL_TEXTURE_2D,0,0,0,w,h,GL_RED,GL_UNSIGNED_BYTE,data);
        data+=size_t(w)*h;
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT,4);
    videoWidth=frame.width;
    videoHeight=frame.height;
    uploaded=frame.serial;
    // Show the whole picture with black bars where the shapes differ.
    double scale=std::min(double(width)/frame.width,double(height)/frame.height);
    int w=std::max(1,int(std::lround(frame.width*scale))), h=std::max(1,int(std::lround(frame.height*scale)));
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    glViewport(0,0,width,height);
    glClearColor(0,0,0,1);
    glClear(GL_COLOR_BUFFER_BIT);
    glViewport((width-w)/2,(height-h)/2,w,h);
    glUseProgram(videoProgram);
    glDrawArrays(GL_TRIANGLES,0,3);
    drawLabel(pairing,label,Effect::Plain,0.77f,0,1,width,height);
    if (auto err = glGetError()) throw std::runtime_error("GL error " + std::to_string(err));
}

void Renderer::bindFlame(const Caption& state,const Fire::Pixels& field,
                         const hearth::Stack& stack,float sx,float sy) {
    GLint location=glGetUniformLocation(active,"hidden");
    glUniform4f(location,0,0,0,0);
    if (state.message.empty()) {
        if (!sequence.empty()) {
            sequence.clear();
            letters.clear();
            lastBeat=-1;
            bindLabel(note,{},Effect::Flames);
        }
        glActiveTexture(GL_TEXTURE4);
        glBindTexture(GL_TEXTURE_2D,textures[2]);
        return;
    }
    if (sequence!=state.message) {
        sequence=state.message;
        letters=lettering::splitLetters(sequence);
        lastBeat=-1;
    }
    auto beat=lettering::beat(int(letters.size()),state.elapsed,state.remaining);
    if (beat.index<0) return;
    const auto& glyph=letters[beat.index%letters.size()];
    bindLabel(note,glyph,Effect::Flames);
    if (glyph==" ") return;
    // Find a pocket of gas above the wood, then follow nearby hot cells.
    // Ease the motion so a passing eddy cannot snap a letter between jets.
    constexpr int w=Fire::width, h=Fire::height;
    bool first=lastBeat!=beat.index || state.elapsed<lastTime;
    float aim=0.5f+sx*0.23f*std::sin(2.4f*beat.index-0.5f);
    float rise=0.035f*(beat.phase-0.5f);
    float best=-1e6f, targetX=0.5f, targetY=0.5f;
    for (int x=14; x<w-14; ++x) {
        float u=(x+0.5f)/w;
        if (std::abs(u-0.5f)>0.36f*sx || (!first && std::abs(u-flameX)>0.045f)) continue;
        float px=u*hearth::width;
        float top=std::max(stack.sourceHeight(0,px),stack.sourceHeight(1,px))/hearth::height;
        for (int y=38; y<80; ++y) {
            float v=(y+0.5f)/h;
            if (v<top+0.052f || std::abs(v-0.5f)>0.35f*sy) continue;
            if (!first && std::abs(v-flameY)>0.072f) continue;
            float score=0;
            for (int j : {-4,0,4}) for (int i : {-4,0,4}) {
                auto p=&field[((y+j)*w+x+i)*4];
                score+=std::min(105,int(p[0])+p[1]);
            }
            score-=1400*std::abs(u-aim)+900*std::abs(v-0.48f-rise);
            if (!first) score-=6200*std::abs(u-flameX)+2400*std::abs(v-flameY);
            if (score>best) { best=score; targetX=u; targetY=v; }
        }
    }
    float follow=first ? 1.f : 1-std::exp(-15.f*(state.elapsed-lastTime));
    flameX+=follow*(targetX-flameX);
    flameY+=follow*(targetY-flameY);
    lastBeat=beat.index;
    lastTime=state.elapsed;
    float fade=std::min({1.f,beat.phase*3.5f,(1-beat.phase)*2.8f});
    fade=fade*fade*(3-2*fade);
    glUniform4f(location,flameX,flameY+0.4f*rise,0.087f,fade);
}

void Renderer::bindLabel(Label& label,const std::string& text,Effect effect) {
    if (text.empty()) {
        if (label.texture) {
            glDeleteTextures(1,&label.texture);
            label={};
        }
        return;
    }
    glActiveTexture(GL_TEXTURE4);
    if (!label.texture) glGenTextures(1,&label.texture);
    glBindTexture(GL_TEXTURE_2D,label.texture);
    if (label.text!=text || label.effect!=effect) {
        auto mask=lettering::rasterize(text,effect);
        glTexImage2D(GL_TEXTURE_2D,0,GL_R8,lettering::maskWidth(effect),lettering::height,
                     0,GL_RED,GL_UNSIGNED_BYTE,mask.data());
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glGenerateMipmap(GL_TEXTURE_2D);
        label.text=text;
        label.effect=effect;
    }
}

void Renderer::drawLabel(Label& label,const std::string& text,Effect effect,
                         float position,float time,float fade,int w,int h) {
    bindLabel(label,text,effect);
    if (text.empty()) return;
    int width=std::min(w,int(1.92f*h));
    int height=std::max(1,width/4);
    glViewport((w-width)/2,int(position*h)-height/2,width,height);
    glUseProgram(labelProgram);
    glUniform1i(glGetUniformLocation(labelProgram,"effect"),int(effect));
    glUniform1f(glGetUniformLocation(labelProgram,"fade"),fade);
    glUniform1f(glGetUniformLocation(labelProgram,"time"),time);
    glUniform1f(glGetUniformLocation(labelProgram,"scale"),std::log2(float(lettering::width)/width));
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE,GL_ONE_MINUS_SRC_ALPHA);
    glDrawArrays(GL_TRIANGLES,0,3);
    glDisable(GL_BLEND);
}

namespace {
struct SparkVertex { float x,y,u,v,glow; };

// Two triangles stretched along the spark's velocity.
void streak(const Spark& s, float sx, float sy, SparkVertex* vertices, int& n) {
    float vx = s.vx * hearth::width / Fire::width;
    float vy = s.vy * hearth::height / Fire::height;
    float speed = std::sqrt(vx*vx + vy*vy + 0.001f);
    float glow = std::min(1.0f, s.life*2.5f) * (0.85f + 0.28f*std::sin(s.life*29.0f));
    if (s.cinder) {
        // Negative intensity selects the cooler tint. Keep a stationary
        // fragment visible after its velocity drops to zero.
        glow=-0.72f*s.life/s.lifetime;
        if (speed<0.1f) { vx=0.1f; vy=0; speed=0.1f; }
    }
    auto add = [&](float u,float v) {
        float along = v * (s.size*2.0f + speed*0.47f)/speed;
        float across = u * s.size*1.8f/speed;
        float x = s.x/Fire::width + (along*vx + across*vy)/hearth::width;
        float y = s.y/Fire::height + (along*vy - across*vx)/hearth::height;
        vertices[n++] = {(x*2-1)/sx,(y*2-1)/sy,u,v,glow};
    };
    add(-1,-1); add(1,-1); add(-1,1);
    add(-1,1); add(1,-1); add(1,1);
}
} // namespace

void Renderer::drawColorSparks(const Fire& fire, float sx, float sy) {
    if (fire.colorSparks().empty()) return;
    std::array<SparkVertex,48*6> vertices;
    glUseProgram(colorSparkProgram);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE,GL_ONE);
    for (int k=0; k<Chemistry::kinds; ++k) {
        int n = 0;
        for (const auto& c : fire.colorSparks())
            if (c.kind==k && n<int(vertices.size())) streak(c.spark,sx,sy,vertices.data(),n);
        if (n==0) continue;
        const auto& kind = Chemistry::table[k];
        glUniform3fv(glGetUniformLocation(colorSparkProgram,"hue"),1,kind.hue);
        glUniform3fv(glGetUniformLocation(colorSparkProgram,"dust"),1,kind.powder);
        glBufferData(GL_ARRAY_BUFFER,n*sizeof(SparkVertex),vertices.data(),GL_STREAM_DRAW);
        glDrawArrays(GL_TRIANGLES,0,n);
    }
    glDisable(GL_BLEND);
}

void Renderer::drawSparks(const Fire& fire, float sx, float sy) {
    using Vertex = SparkVertex;
    std::array<Vertex,128*6> vertices;
    int n = 0;
    for (const auto& s : fire.sparks()) streak(s,sx,sy,vertices.data(),n);
    if (n==0) return;
    glUseProgram(sparkProgram);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE,GL_ONE);
    glBufferData(GL_ARRAY_BUFFER,n*sizeof(Vertex),vertices.data(),GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES,0,n);
    glDisable(GL_BLEND);
}

void Renderer::saveFrame(const std::string& path, int width, int height) {
    png_image image{};
    image.version = PNG_IMAGE_VERSION;
    image.width = width;
    image.height = height;
    image.format = PNG_FORMAT_RGBA;
    std::vector<unsigned char> pixels(PNG_IMAGE_SIZE(image));
    glReadPixels(0,0,width,height,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
    if (!png_image_write_to_file(&image,path.c_str(),0,pixels.data(),-width*4,nullptr))
        throw std::runtime_error(path + " - " + image.message);
}
