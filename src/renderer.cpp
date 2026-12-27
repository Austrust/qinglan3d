#include "renderer.hpp"

#include <algorithm>
#include <cstddef>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <stdexcept>

using namespace glm;
namespace ql {
namespace {
constexpr int shadowSize = 1536;
constexpr auto fullScreen = R"glsl(
out vec2 uv;
void main() {
    vec2 v = vec2(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0);
    uv = v;
    gl_Position = vec4(v, 0, 1);
})glsl";

constexpr auto backdrop = R"glsl(
in vec2 uv;
out vec4 color;
uniform bool dark, grid;
uniform mat4 inverseVP;
uniform vec3 base, radius;
uniform float stepSize;
void main() {
    float falloff = smoothstep(0.0, 1.68, length(uv - vec2(-0.12,0.24)));
    vec3 bg = dark ? mix(vec3(.174,.222,.266),vec3(.066,.093,.129),falloff)
                   : mix(vec3(.988,.994,1),vec3(.862,.894,.928),falloff);
    if (grid) {
        vec3 p0 = (inverseVP * vec4(uv,-1,1)).xyz;
        vec3 ray = (inverseVP * vec4(0,0,2,0)).xyz;
        if (abs(ray.z) > length(ray) * .015) {
            vec2 p = p0.xy + ray.xy * ((base.z - p0.z) / ray.z);
            vec2 c = p / stepSize;
            vec2 spacing = max(fwidth(c),vec2(1e-6));
            vec2 lines = abs(fract(c - .5) - .5) / spacing;
            float value = (1.-smoothstep(.05,.95,min(lines.x,lines.y))) *
                          (1.-smoothstep(.035,.24,max(spacing.x,spacing.y)));
            float vis = 1.-smoothstep(.45,1.5,length(uv));
            float shade = exp(-2.1*dot((p - base.xy)/radius.xy,(p - base.xy)/radius.xy));
            bg = mix(bg, dark ? vec3(.58,.69,.75) : vec3(.32,.44,.55), value*vis*(dark?.125:.105));
            bg *= 1.0 - shade * smoothstep(.05,.4,-normalize(ray).z) * (dark?.35:.14);
        }
    }
    color = vec4(bg,1);
})glsl";

constexpr auto geometryVertex = R"glsl(
in vec3 position;
in vec3 normal;
in vec4 vcolor;
uniform mat4 model, vp, lightVP;
uniform mat3 normalMat;
uniform vec4 plane;
uniform vec3 tint;
out vec3 n, base, shadowCoord;
out float cut;
void main() {
    vec4 w = model * vec4(position,1);
    cut = dot(plane,w);
    gl_ClipDistance[0] = cut;
    gl_Position = vp * w;
    n = normalMat * normal;
    base = mix(tint, vcolor.rgb, vcolor.a);
    shadowCoord = (lightVP * w).xyz * .5 + .5;
})glsl";

constexpr auto material = R"glsl(
in vec3 n, base, shadowCoord;
in float cut;
uniform bool selected, xray, wire, shadows, clipping;
uniform sampler2DShadow depthMap;
uniform vec3 light;
uniform float dpi;
out vec4 color;
float shadow(vec3 coord, vec3 normal) {
    float bias = .00055 + .0013 * (1.0 - max(dot(normal,light),0.0));
    vec2 stepSize = 1.0/vec2(textureSize(depthMap,0));
    float s = 0.;
    for (int y=-1; y<=1; ++y) for (int x=-1; x<=1; ++x)
        s += texture(depthMap, vec3(coord.xy + vec2(x,y)*stepSize,coord.z-bias));
    return s/9.;
}
void main() {
    vec3 N = dot(n,n) > 1e-18 ? normalize(n) : vec3(0,0,1);
    if (N.z < 0.) N = -N;
    float occlusion = shadows ? shadow(shadowCoord,N) : 1.;
    float key = max(0.,dot(N,light));
    float fill = max(0.,dot(N,normalize(vec3(.95,.15,.24))));
    float rim = pow(1.-N.z,3.5);
    vec3 albedo = selected ? mix(base,vec3(.035,.72,.76),.64) : base;
    vec3 rgb = albedo * (.525 + .108*N.y + .445*key + .172*fill);
    vec3 reflected = reflect(vec3(0,0,-1), N);
    float gloss = .26 * pow(max(0.,dot(reflected,light)),18.);
    gloss += .105 * exp(-pow(abs(reflected.y-.56)*6.,2.));
    gloss += .07 * exp(-pow(abs(reflected.x+.84)*9.,2.));
    rgb += vec3(gloss + rim*.105);
    rgb *= (.78 + .22*occlusion);
    if (wire) rgb = selected ? vec3(.04,.85,.79) : mix(albedo,vec3(.12,.25,.36),.65);
    if (clipping && cut < 1.25*dpi*fwidth(cut)) rgb = vec3(.99,.45,.10);
    color = vec4(min(vec3(1),rgb), xray ? (selected?.58:.19) : 1.);
})glsl";

constexpr auto simpleVertex = R"glsl(
in vec3 position;
uniform mat4 model, vp;
uniform vec4 plane;
void main() {
    vec4 w = model * vec4(position, 1);
    gl_ClipDistance[0] = dot(plane,w);
    gl_Position = vp * w;
})glsl";
constexpr auto flatColor = R"glsl(
uniform vec4 tint;
out vec4 color;
void main() { color = tint; })glsl";
constexpr auto depthOnly = R"glsl(
void main() {})glsl";

// A parity stencil marks rays through the interior of the clipped solid.
// Draw the cut at its actual depth so uncut, nearer pieces occlude it.
constexpr auto capFragment = R"glsl(
in vec2 uv;
out vec4 color;
uniform mat4 inverseVP;
uniform vec4 plane;
uniform vec3 materialColor;
uniform float slope;
uniform float dpi;
void main() {
    vec4 origin = inverseVP * vec4(uv,-1,1);
    vec4 ray = inverseVP * vec4(0,0,2,0);
    float a = dot(ray,plane);
    if (abs(a) < 1e-9) discard;
    float z = -dot(origin,plane)/a;
    if (z < 0. || z > 1.) discard;
    gl_FragDepth = z;
    float stripe = abs(fract((gl_FragCoord.x - slope*gl_FragCoord.y)/(10.*dpi))-.5);
    color = vec4(materialColor*mix(vec3(.83,.53,.35),vec3(1),smoothstep(0.,.13,stripe)),1.);
})glsl";

GLuint compile(GLenum type, const char* source) {
    auto shader = glCreateShader(type);
    const char* parts[] = {Renderer::requiredGL == 32 ? "#version 150\n" : "#version 330 core\n",source};
    glShaderSource(shader,2,parts,nullptr);
    glCompileShader(shader);
    GLint ok = 0;
    glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);
    if (!ok) {
        char text[2048]{};
        glGetShaderInfoLog(shader,sizeof text,nullptr,text);
        glDeleteShader(shader);
        throw std::runtime_error(std::string("OpenGL 着色器编译失败。\n") + text);
    }
    return shader;
}
GLuint program(const char* vertex, const char* fragment) {
    auto vert = compile(GL_VERTEX_SHADER,vertex), frag = compile(GL_FRAGMENT_SHADER,fragment);
    auto p = glCreateProgram();
    glAttachShader(p,vert); glAttachShader(p,frag);
    // GLSL 1.50 has no layout(location=...). Set the VAO contract once at link time.
    glBindAttribLocation(p,0,"position");
    glBindAttribLocation(p,1,"normal");
    glBindAttribLocation(p,2,"vcolor");
    glBindFragDataLocation(p,0,"color");
    glLinkProgram(p);
    glDeleteShader(vert); glDeleteShader(frag);
    GLint ok = 0;
    glGetProgramiv(p,GL_LINK_STATUS,&ok);
    if (!ok) {
        char text[2048]{};
        glGetProgramInfoLog(p,sizeof text,nullptr,text);
        glDeleteProgram(p);
        throw std::runtime_error(std::string("OpenGL 着色器链接失败。\n") + text);
    }
    return p;
}
GLint loc(GLuint p, const char* key) { return glGetUniformLocation(p,key); }
void set(GLuint p, const char* key, bool v) { glUniform1i(loc(p,key),v); }
void set(GLuint p, const char* key, float v) { glUniform1f(loc(p,key),v); }
void set(GLuint p, const char* key, const mat4& m) { glUniformMatrix4fv(loc(p,key),1,GL_FALSE,value_ptr(m)); }
void set(GLuint p, const char* key, const vec4& v) { glUniform4fv(loc(p,key),1,value_ptr(v)); }
void set(GLuint p, const char* key, const vec3& v) { glUniform3fv(loc(p,key),1,value_ptr(v)); }
} // namespace

const char* Renderer::driverHelp() {
#if defined(__APPLE__)
    return "需要 OpenGL 3.2 Core。请在 macOS 图形桌面上运行。";
#elif defined(_WIN32)
    return "需要桌面 OpenGL 3.3。请安装或更新显卡厂商提供的驱动程序。";
#else
    return "需要 OpenGL 3.3。请检查显卡驱动，或在终端执行 qinglan3d --software。";
#endif
}

void Renderer::init() {
    if (!epoxy_is_desktop_gl() || epoxy_gl_version() < requiredGL)
        throw std::runtime_error(driverHelp());
    solid = program(geometryVertex,material);
    line = program(simpleVertex,flatColor);
    background = program(fullScreen,backdrop);
    cap = program(fullScreen,capFragment);
    depth = program(simpleVertex,depthOnly);
    glGenVertexArrays(1,&empty);
    glGenTextures(1,&shadowMap);
    glBindTexture(GL_TEXTURE_2D,shadowMap);
    glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT24,shadowSize,shadowSize,0,GL_DEPTH_COMPONENT,GL_FLOAT,nullptr);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_COMPARE_MODE,GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_COMPARE_FUNC,GL_LEQUAL);
    glGenFramebuffers(1,&shadowFbo);
    glBindFramebuffer(GL_FRAMEBUFFER,shadowFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,shadowMap,0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    glBindTexture(GL_TEXTURE_2D,0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        throw std::runtime_error(std::string("当前驱动无法创建 OpenGL 深度缓冲区。")+driverHelp());
}

void Renderer::releaseBuffer() {
    glDeleteFramebuffers(1,&samplesFbo);
    glDeleteRenderbuffers(2,buffers);
    samplesFbo = buffers[0] = buffers[1] = 0;
}
void Renderer::resize(int w, int h) {
    if (width==w && height==h && samplesFbo) return;
    releaseBuffer();
    width = w; height = h;
    GLint maxSamples;
    glGetIntegerv(GL_MAX_SAMPLES,&maxSamples);
    // Keep the framebuffer footprint reasonable on HiDPI and software Mesa.
    int samples = w * int64_t(h) > 4800000 ? 0 : std::min(4,maxSamples);
    for (;;) {
        glGenFramebuffers(1,&samplesFbo);
        glBindFramebuffer(GL_FRAMEBUFFER,samplesFbo);
        glGenRenderbuffers(2,buffers);
        for (int i=0; i<2; ++i) {
            glBindRenderbuffer(GL_RENDERBUFFER,buffers[i]);
            auto fmt = i ? GL_DEPTH24_STENCIL8 : GL_RGBA8;
            glRenderbufferStorageMultisample(GL_RENDERBUFFER,samples,fmt,w,h);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER,i?GL_DEPTH_STENCIL_ATTACHMENT:GL_COLOR_ATTACHMENT0,
                                      GL_RENDERBUFFER,buffers[i]);
        }
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE) break;
        releaseBuffer();
        if (!samples) throw std::runtime_error(std::string("无法创建渲染缓冲区，请尝试减小窗口。")+driverHelp());
        samples = 0;
    }
}

void Renderer::releaseMeshes() {
    for (auto& m : gpu) { glDeleteVertexArrays(2,m.vao); glDeleteBuffers(3,m.buf); }
    for (auto& h:highlights) {
        glDeleteVertexArrays(1,&h.vao);glDeleteBuffers(1,&h.buffer);h={};
    }
    gpu.clear();
}
void Renderer::release() {
    releaseMeshes();
    releaseBuffer();
    glDeleteVertexArrays(1,&empty);
    glDeleteFramebuffers(1,&shadowFbo);
    glDeleteTextures(1,&shadowMap);
    for (auto p : {solid,line,background,depth,cap}) if (p) glDeleteProgram(p);
    *this = Renderer{};
}

void Renderer::upload(const Scene& scene) {
    releaseMeshes();
    gpu.resize(scene.meshes.size());
    for (size_t i=0; i<gpu.size(); ++i) {
        auto& m = gpu[i];
        const auto& mesh = scene.meshes[i];
        m.indexCount = GLsizei(mesh.triangles.size());
        m.lineCount = GLsizei(mesh.edges.size());
        glGenVertexArrays(2,m.vao);
        glGenBuffers(3,m.buf);
        glBindVertexArray(m.vao[0]);
        glBindBuffer(GL_ARRAY_BUFFER,m.buf[0]);
        glBufferData(GL_ARRAY_BUFFER,mesh.vertices.size()*sizeof(Vertex),mesh.vertices.data(),GL_STATIC_DRAW);
        glEnableVertexAttribArray(0); glEnableVertexAttribArray(1); glEnableVertexAttribArray(2);
        glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,sizeof(Vertex),nullptr);
        glVertexAttribPointer(1,3,GL_FLOAT,GL_FALSE,sizeof(Vertex),reinterpret_cast<void*>(offsetof(Vertex,normal)));
        glVertexAttribPointer(2,4,GL_UNSIGNED_BYTE,GL_TRUE,sizeof(Vertex),reinterpret_cast<void*>(offsetof(Vertex,color)));
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,m.buf[1]);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER,mesh.triangles.size()*sizeof(uint32_t),mesh.triangles.data(),GL_STATIC_DRAW);
        glBindVertexArray(m.vao[1]);
        glBindBuffer(GL_ARRAY_BUFFER,m.buf[2]);
        glBufferData(GL_ARRAY_BUFFER,mesh.edges.size()*sizeof(vec3),mesh.edges.data(),GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,sizeof(vec3),nullptr);
        if (glGetError()==GL_OUT_OF_MEMORY) throw std::runtime_error("显存不足，无法显示完整模型。");
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER,0);
    dirty = false;
}

// Blend only visible samples, using the same clipping plane as the model. A
// separate buffer is needed for non-contiguous, welded STL face selections.
void Renderer::highlightFaces(const View& view) {
    const vec4 colors[]={{.03f,.90f,.78f,.58f},{1.f,.52f,.08f,.69f},{.35f,.84f,1.f,.38f}};
    glDepthMask(GL_FALSE);
    glEnable(GL_POLYGON_OFFSET_FILL);glPolygonOffset(-1.f,-1.f);
    set(line,"model",mat4(1));
    for (size_t i=0;i<3;++i) {
        if (i!=2 && i>=view.points.size()) continue;
        const auto& hit=i==2?view.hover:view.points[i];
        if (!hit.feature || hit.feature->stride!=3) continue;
        const auto& vertices=hit.feature->vertices;
        auto& h=highlights[i];
        if (!h.vao) {
            glGenVertexArrays(1,&h.vao);glGenBuffers(1,&h.buffer);
            glBindVertexArray(h.vao);glBindBuffer(GL_ARRAY_BUFFER,h.buffer);
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0,3,GL_DOUBLE,GL_FALSE,sizeof(dvec3),nullptr);
        }
        glBindVertexArray(h.vao);
        if (h.source.lock()!=hit.feature) {
            glBindBuffer(GL_ARRAY_BUFFER,h.buffer);
            glBufferData(GL_ARRAY_BUFFER,vertices.size()*sizeof(dvec3),vertices.data(),GL_DYNAMIC_DRAW);
            h.source=hit.feature;
        }
        set(line,"tint",colors[i]);
        glDrawArrays(GL_TRIANGLES,0,GLsizei(vertices.size()));
    }
    glDisable(GL_POLYGON_OFFSET_FILL);glDepthMask(GL_TRUE);
}

void Renderer::render(const View& view, int scale) {
    GLint restore;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&restore);
    glActiveTexture(GL_TEXTURE0);
    if (!empty) init();
    resize(view.width*scale, view.height*scale);
    if (dirty && view.doc) upload(view.doc->scene);
    glDisable(GL_CULL_FACE); glDisable(GL_SCISSOR_TEST); glDisable(GL_BLEND);
    glDisable(GL_STENCIL_TEST); glDisable(GL_FRAMEBUFFER_SRGB);
    glEnable(GL_MULTISAMPLE);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LEQUAL);
    auto vp = view.matrix();
    auto clip = view.plane();
    const bool wire = view.style == Style::Wire, xray = view.style == Style::Xray;
    const bool caps = view.section >= 0 && view.fill && !wire && !xray &&
                      (view.camera * vec3(clip)).z < -1.e-6f;
    const bool shadows = view.doc && !wire && !xray && view.doc->triangleCount < 1800000;
    auto box = view.visibleBounds();
    if (!box.valid()) box = view.doc ? view.doc->bounds : Box{vec3(-1),vec3(1)};
    float span = std::max(box.span(),1e-8f);
    const vec3 key = normalize(vec3(-.53f,.68f,.61f));
    mat4 lightVP(1);
    // Resolve each occurrence separately. Shared contacts keep distinct hatches
    // and neighbouring parts cannot cancel one another's stencil parity.
    auto hatch = [&](size_t i,const Part& part) {
        auto b=view.doc->boxes[i];
        vec2 low(width,height),high(0);
        for (unsigned j=0;j<8;++j) {
            auto p=view.project({j&1?b.high.x:b.low.x,j&2?b.high.y:b.low.y,j&4?b.high.z:b.low.z})*float(scale);
            low=min(p,low);high=max(p,high);
        }
        auto size=vec2(width,height);
        auto a=ivec2(clamp(floor(low)-2.f,vec2(0),size)),z=ivec2(clamp(ceil(high)+2.f,vec2(0),size));
        glEnable(GL_SCISSOR_TEST);glScissor(a.x,height-z.y,z.x-a.x,z.y-a.y);
        glDisable(GL_CLIP_DISTANCE0);glDisable(GL_POLYGON_OFFSET_FILL);
        glStencilFunc(GL_EQUAL,1,1);glStencilOp(GL_KEEP,GL_ZERO,GL_ZERO);
        glUseProgram(cap);
        vec3 tint=mix(vec3(1.f,.78f,.43f),part.color,.32f);
        if (int(i)==view.selected) tint={.31f,.91f,.83f};
        set(cap,"materialColor",tint);set(cap,"slope",(part.mesh+i)%3==0 ? -1.f : 1.f);
        glBindVertexArray(empty);glDrawArrays(GL_TRIANGLES,0,3);
        glDisable(GL_SCISSOR_TEST);glDisable(GL_STENCIL_TEST);glEnable(GL_CLIP_DISTANCE0);
        if (view.style==Style::Edges) glEnable(GL_POLYGON_OFFSET_FILL);
        glUseProgram(solid);
    };
    auto drawTriangles = [&](GLuint pass) {
        auto modelLoc = loc(pass,"model"), normalLoc = loc(pass,"normalMat");
        auto colorLoc = loc(pass,"tint"), activeLoc = loc(pass,"selected");
        for (size_t i=0; i<view.hidden.size(); ++i) {
            if (view.hidden[i]) continue;
            auto& part = view.doc->scene.parts[i];
            auto& m = gpu[part.mesh];
            if (!m.indexCount) continue;
            bool cut=caps && pass==solid && view.crosses(i);
            if (cut) {
                glEnable(GL_STENCIL_TEST);glStencilFunc(GL_ALWAYS,0,1);glStencilOp(GL_KEEP,GL_INVERT,GL_INVERT);
            }
            auto matrix = view.transform(i);
            glUniformMatrix4fv(modelLoc,1,GL_FALSE,value_ptr(matrix));
            if (pass == solid) {
                auto normal = mat3_cast(view.camera) * transpose(inverse(mat3(matrix)));
                glUniformMatrix3fv(normalLoc,1,GL_FALSE,value_ptr(normal));
                glUniform3fv(colorLoc,1,value_ptr(part.color));
                glUniform1i(activeLoc,view.selected == int(i));
            }
            glBindVertexArray(m.vao[0]);
            glDrawElements(GL_TRIANGLES,m.indexCount,GL_UNSIGNED_INT,nullptr);
            if (cut) hatch(i,part);
        }
    };
    if (shadows) {
        auto r = .53f * span;
        lightVP = ortho(-r,r,-r,r,-r,r) * lookAt(vec3(0), -key, vec3(0,1,0)) *
                  mat4_cast(view.camera) * translate(mat4(1), -box.center());
        glBindFramebuffer(GL_FRAMEBUFFER,shadowFbo);
        glViewport(0,0,shadowSize,shadowSize);
        glClear(GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST); glEnable(GL_CLIP_DISTANCE0);
        glUseProgram(depth); set(depth,"vp",lightVP); set(depth,"plane",clip);
        drawTriangles(depth);
        glDisable(GL_CLIP_DISTANCE0);
    }
    glBindFramebuffer(GL_FRAMEBUFFER,samplesFbo);
    glViewport(0,0,width,height);
    glStencilMask(0xff);
    glClearStencil(0);
    glClear(GL_DEPTH_BUFFER_BIT|GL_STENCIL_BUFFER_BIT);
    glDisable(GL_DEPTH_TEST);
    glUseProgram(background);
    set(background,"dark",view.dark); set(background,"grid",view.grid && view.doc);
    set(background,"inverseVP",inverse(vp));
    set(background,"base",vec3(vec2(box.center()),box.low.z - span*.001f));
    set(background,"radius",max(box.size()*.66f,vec3(span*.16f)));
    float unit = std::pow(10.f, std::floor(std::log10(std::max(view.pixel()*90.f,1e-10f))));
    if (unit < view.pixel()*22.f) unit *= 5; else if (unit < view.pixel()*44.f) unit *= 2;
    set(background,"stepSize",unit);
    glBindVertexArray(empty); glDrawArrays(GL_TRIANGLES,0,3);
    if (view.doc) {
        glEnable(GL_DEPTH_TEST); glEnable(GL_CLIP_DISTANCE0);
        glBlendFuncSeparate(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_ONE,GL_ONE_MINUS_SRC_ALPHA);
        if (xray) { glEnable(GL_BLEND); glDepthMask(GL_FALSE); }
        if (wire) glPolygonMode(GL_FRONT_AND_BACK,GL_LINE);
        if (view.style==Style::Edges) { glEnable(GL_POLYGON_OFFSET_FILL); glPolygonOffset(1.15f,1.f); }
        if (caps) {
            glUseProgram(cap); set(cap,"inverseVP",inverse(vp)); set(cap,"plane",clip); set(cap,"dpi",float(scale));
        }
        glBindTexture(GL_TEXTURE_2D,shadowMap);
        glUseProgram(solid);
        set(solid,"vp",vp); set(solid,"lightVP",lightVP); set(solid,"light",key);
        set(solid,"shadows",shadows); set(solid,"plane",clip); set(solid,"dpi",float(scale));
        set(solid,"clipping",view.section>=0); set(solid,"wire",wire); set(solid,"xray",xray);
        drawTriangles(solid);
        glBindTexture(GL_TEXTURE_2D,0);
        glDisable(GL_POLYGON_OFFSET_FILL); glDepthMask(GL_TRUE);
        if (wire) glPolygonMode(GL_FRONT_AND_BACK,GL_FILL);
        glEnable(GL_BLEND);
        glUseProgram(line); set(line,"vp",vp); set(line,"plane",clip);
        if (view.measure && (!view.points.empty() || view.hover.feature)) highlightFaces(view);
        auto modelLoc = loc(line,"model"), colorLoc = loc(line,"tint");
        for (size_t i=0; i<view.hidden.size(); ++i) {
            if (view.hidden[i]) continue;
            const auto& part = view.doc->scene.parts[i];
            const auto& m = gpu[part.mesh];
            if (!m.lineCount || (view.style != Style::Edges && !xray && m.indexCount)) continue;
            auto matrix = view.transform(i);
            glUniformMatrix4fv(modelLoc,1,GL_FALSE,value_ptr(matrix));
            vec4 tint(.035f,.095f,.15f,xray?.40f:.70f);
            if (!m.indexCount) tint = view.dark ? vec4(.78f,.92f,1,1) : vec4(.03f,.19f,.31f,1);
            if (int(i)==view.selected) tint = view.dark ? vec4(.13f,1,.87f,1) : vec4(.0f,.28f,.31f,1);
            glUniform4fv(colorLoc,1,value_ptr(tint));
            glBindVertexArray(m.vao[1]); glDrawArrays(GL_LINES,0,m.lineCount);
        }
    }
    glDisable(GL_CLIP_DISTANCE0); glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST);
    glBindVertexArray(0); glUseProgram(0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,restore);
    glBlitFramebuffer(0,0,width,height,0,0,width,height,GL_COLOR_BUFFER_BIT,GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER,restore);
}

GdkPixbuf* Renderer::capture() const {
    auto pixels = gdk_pixbuf_new(GDK_COLORSPACE_RGB,TRUE,8,width,height);
    if (!pixels) return nullptr;
    glPixelStorei(GL_PACK_ALIGNMENT,4);
    glReadPixels(0,0,width,height,GL_RGBA,GL_UNSIGNED_BYTE,gdk_pixbuf_get_pixels(pixels));
    auto flipped = gdk_pixbuf_flip(pixels,FALSE);
    g_object_unref(pixels);
    return flipped;
}
} // namespace ql
