#include <Geode/Geode.hpp>
#include <Geode/modify/CCCircleWave.hpp>
#include <Geode/modify/CCMotionStreak.hpp>
#include <Geode/modify/CCParticleSystemQuad.hpp>
#include <Geode/modify/CCRenderTexture.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/ShaderLayer.hpp>
#include <Geode/ui/GeodeUI.hpp>
#include <algorithm>
#include <chrono>
#include <dlfcn.h>
#include <memory>
#include <string>

using namespace geode::prelude;

static bool on(char const* name) {
    return Mod::get()->getSettingValue<bool>(name);
}

static bool layoutActivo() {
    return on("layout") || on("maximo-layout");
}

// Un efecto se apaga con su interruptor o con Máximo rendimiento
static bool quitar(char const* name) {
    return on("maximo") || layoutActivo() || on(name);
}

static int num(char const* name) {
    return static_cast<int>(Mod::get()->getSettingValue<int64_t>(name));
}

// Quita o devuelve el límite de FPS
static void aplicarFPS() {
    static double original = 0.0;
    bool libre = on("sin-limite");
    if (!libre && original == 0.0) return;
    auto director = CCDirector::get();
    if (libre && original == 0.0) original = director->getAnimationInterval();
    director->setAnimationInterval(libre ? 1.0 / 1000.0 : original);

    // sincronización vertical de Android (0 = no esperar a la pantalla)
    if (auto egl = dlopen("libEGL.so", RTLD_NOW)) {
        auto display = reinterpret_cast<void* (*)()>(dlsym(egl, "eglGetCurrentDisplay"));
        auto interval = reinterpret_cast<unsigned int (*)(void*, int)>(dlsym(egl, "eglSwapInterval"));
        if (display && interval) interval(display(), libre ? 0 : 1);
        dlclose(egl);
    }
    if (!libre) original = 0.0;
}

class $modify(CCParticleSystemQuad) {
    void draw() {
        if (PlayLayer::get() && quitar("particulas")) return;
        CCParticleSystemQuad::draw();
    }
};

class $modify(CCMotionStreak) {
    void draw() {
        if (PlayLayer::get() && quitar("estelas")) return;
        CCMotionStreak::draw();
    }
};

class $modify(CCCircleWave) {
    void draw() {
        if (PlayLayer::get() && quitar("ondas")) return;
        CCCircleWave::draw();
    }
};

// Tamaño reducido en uso (0 si no se está dibujando en pequeño)
static int g_w = 0, g_h = 0;
// Se activa si la reducción falla, para no dejar la imagen cortada
static bool g_fallo = false;

// Si el juego restablece el tamaño de dibujo a mitad de cuadro, se vuelve a reducir
static void mantenerTamano() {
    if (g_w > 0) glViewport(0, 0, g_w, g_h);
}

class $modify(CCRenderTexture) {
    void end() {
        CCRenderTexture::end();
        mantenerTamano();
    }
};

class $modify(ShaderLayer) {
    void visit() {
        if (quitar("shaders")) return CCNode::visit();
        ShaderLayer::visit();
        mantenerTamano();
    }
};

// Dibuja el nivel en una imagen más pequeña y la estira a la pantalla
struct Scaler {
    GLuint fbo = 0, tex = 0;
    int w = 0, h = 0;
    GLint oldFbo = 0;
    GLint view[4] = {0, 0, 0, 0};
    CCGLProgram* program = nullptr;
    bool active = false;

    void freeBuffer() {
        if (fbo) glDeleteFramebuffers(1, &fbo);
        if (tex) glDeleteTextures(1, &tex);
        fbo = tex = 0;
        w = h = 0;
    }

    ~Scaler() {
        freeBuffer();
        if (program) program->release();
    }

    bool makeProgram() {
        if (program) return true;
        auto vert = R"(
            attribute vec4 a_position;
            attribute vec2 a_texCoord;
            varying vec2 v_uv;
            void main() { gl_Position = a_position; v_uv = a_texCoord; }
        )";
        auto frag = R"(
            precision mediump float;
            varying vec2 v_uv;
            uniform sampler2D u_image;
            uniform vec2 u_texel;
            uniform float u_sharp;
            void main() {
                vec3 c = texture2D(u_image, v_uv).rgb;
                if (u_sharp > 0.0) {
                    vec3 around = texture2D(u_image, v_uv + vec2(u_texel.x, 0.0)).rgb
                        + texture2D(u_image, v_uv - vec2(u_texel.x, 0.0)).rgb
                        + texture2D(u_image, v_uv + vec2(0.0, u_texel.y)).rgb
                        + texture2D(u_image, v_uv - vec2(0.0, u_texel.y)).rgb;
                    vec3 low = max(c - 0.25, 0.0);
                    vec3 high = min(c + 0.25, 1.0);
                    c = clamp(c + (c * 4.0 - around) * u_sharp, low, high);
                }
                gl_FragColor = vec4(c, 1.0);
            }
        )";
        auto p = new CCGLProgram();
        if (!p->initWithVertexShaderByteArray(vert, frag)) { p->release(); return false; }
        p->addAttribute(kCCAttributeNamePosition, kCCVertexAttrib_Position);
        p->addAttribute(kCCAttributeNameTexCoord, kCCVertexAttrib_TexCoords);
        if (!p->link()) { p->release(); return false; }
        p->updateUniforms();
        program = p;
        return true;
    }

    void begin() {
        active = false;
        bool sharp = on("nitidez");
        if (g_fallo || (!on("resolucion") && !sharp)) return;
        if (!makeProgram()) return;
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &oldFbo);
        glGetIntegerv(GL_VIEWPORT, view);
        int nw = std::max(1, view[2] * num("escala") / 100);
        int nh = std::max(1, view[3] * num("escala") / 100);
        if (nw != w || nh != h) {
            freeBuffer();
            glGenTextures(1, &tex);
            ccGLBindTexture2D(tex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, nw, nh, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glGenFramebuffers(1, &fbo);
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
                glBindFramebuffer(GL_FRAMEBUFFER, oldFbo);
                freeBuffer();
                return;
            }
            w = nw;
            h = nh;
        }
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glViewport(0, 0, w, h);
        glClear(GL_COLOR_BUFFER_BIT);
        active = true;
        g_w = w;
        g_h = h;
    }

    void end() {
        if (!active) return;
        active = false;
        g_w = g_h = 0;
        GLint now[4];
        glGetIntegerv(GL_VIEWPORT, now);
        if (now[2] != w || now[3] != h) {
            g_fallo = true;
            Notification::create("Brisa: resolución baja desactivada por un fallo", NotificationIcon::Error)->show();
        }
        glBindFramebuffer(GL_FRAMEBUFFER, oldFbo);
        glViewport(view[0], view[1], view[2], view[3]);
        static const GLfloat pos[] = {-1, -1, 1, -1, -1, 1, 1, 1};
        static const GLfloat uv[] = {0, 0, 1, 0, 0, 1, 1, 1};
        program->use();
        auto id = program->getProgram();
        glUniform1i(glGetUniformLocation(id, "u_image"), 0);
        glUniform2f(glGetUniformLocation(id, "u_texel"), 1.f / w, 1.f / h);
        float strength = on("nitidez") ? num("fuerza") / 100.f : 0.f;
        glUniform1f(glGetUniformLocation(id, "u_sharp"), strength);
        ccGLBindTexture2D(tex);
        ccGLBlendFunc(GL_ONE, GL_ZERO);
        ccGLEnableVertexAttribs(kCCVertexAttribFlag_Position | kCCVertexAttribFlag_TexCoords);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glVertexAttribPointer(kCCVertexAttrib_Position, 2, GL_FLOAT, GL_FALSE, 0, pos);
        glVertexAttribPointer(kCCVertexAttrib_TexCoords, 2, GL_FLOAT, GL_FALSE, 0, uv);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
};

// Nodo invisible que marca dónde empieza y termina el dibujo reducido
class ScaleMark : public CCNode {
public:
    std::shared_ptr<Scaler> scaler;
    bool first = false;

    static ScaleMark* create(std::shared_ptr<Scaler> s, bool first) {
        auto node = new ScaleMark();
        node->init();
        node->autorelease();
        node->scaler = s;
        node->first = first;
        return node;
    }

    void draw() override {
        first ? scaler->begin() : scaler->end();
    }
};

class $modify(BrisaPlay, PlayLayer) {
    struct Fields {
        std::chrono::steady_clock::time_point start;
        int frames = 0;
        int min = 0;
        int windows = 0;
        bool running = false;
    };

    void addObject(GameObject* object) {
        if (quitar("brillo")) object->m_hasNoGlow = true;
        // Layout: oculta lo que solo es decoración
        if (layoutActivo() && (object->m_objectType == GameObjectType::Decoration || object->m_isNoTouch)) {
            object->m_isHide = true;
            object->m_hasNoGlow = true;
        }
        PlayLayer::addObject(object);
    }

    void resetLevel() {
        PlayLayer::resetLevel();
        aplicarFPS();
        m_fields->running = false;
        m_fields->min = 0;
        m_fields->windows = 0;
    }

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        // Layout: sin fondo decorativo
        if (layoutActivo()) {
            if (m_background) m_background->setVisible(false);
            if (m_middleground) m_middleground->setVisible(false);
        }
        if (!m_uiLayer) return;
        if (!this->getChildByID("inicio"_spr)) {
            auto scaler = std::make_shared<Scaler>();
            auto a = ScaleMark::create(scaler, true);
            auto z = ScaleMark::create(scaler, false);
            a->setID("inicio"_spr);
            // la interfaz se dibuja después, en resolución normal
            this->addChild(a, -10000);
            this->addChild(z, m_uiLayer->getZOrder() - 1);
        }
        auto label = static_cast<CCLabelBMFont*>(m_uiLayer->getChildByID("fps"_spr));
        if (!on("fps")) {
            if (label) label->removeFromParent();
            return;
        }
        if (!label) {
            label = CCLabelBMFont::create("FPS: --", "bigFont.fnt");
            label->setID("fps"_spr);
            label->setAnchorPoint({0.f, 0.5f});
            m_uiLayer->addChild(label, 100);
        }
        auto size = CCDirector::get()->getWinSize();
        label->setPosition({size.width * num("fps-x") / 100.f, size.height * num("fps-y") / 100.f});
        label->setScale(0.4f * num("fps-tam") / 100.f);

        auto now = std::chrono::steady_clock::now();
        auto& f = *m_fields.self();
        if (!f.running) {
            f.running = true;
            f.start = now;
            f.frames = 0;
            return;
        }
        f.frames++;
        float seconds = std::chrono::duration<float>(now - f.start).count();
        if (seconds < 0.5f) return;
        // una ventana muy larga viene de una pausa: no se cuenta
        if (seconds < 1.5f) {
            int fps = static_cast<int>(f.frames / seconds + 0.5f);
            // se ignora el primer segundo y medio para el mínimo
            if (++f.windows > 3) f.min = f.min == 0 ? fps : std::min(f.min, fps);
            auto text = "FPS: " + std::to_string(fps);
            if (on("fps-min") && f.min > 0) text += " (min " + std::to_string(f.min) + ")";
            label->setString(text.c_str());
        }
        f.start = now;
        f.frames = 0;
    }
};

// Panel rápido con los interruptores principales
static constexpr char const* kOpciones[][2] = {
    {"maximo", "Máximo rendimiento"},
    {"maximo-layout", "Rendimiento + Layout"},
    {"layout", "Modo layout"},
    {"resolucion", "Resolución baja"},
    {"nitidez", "Filtro de nitidez"},
    {"fps", "Mostrar FPS"},
    {"sin-limite", "Sin límite de FPS"},
};

class BrisaPanel : public geode::Popup {
public:
    static BrisaPanel* create() {
        auto panel = new BrisaPanel();
        if (panel->setup()) {
            panel->autorelease();
            return panel;
        }
        delete panel;
        return nullptr;
    }

private:
    bool setup() {
        if (!Popup::init(280.f, 260.f)) return false;
        this->setTitle("Brisa");
        for (int i = 0; i < 7; i++) {
            float y = 205.f - i * 26.f;
            auto toggle = CCMenuItemToggler::createWithStandardSprites(
                this, menu_selector(BrisaPanel::onToggle), 0.65f);
            toggle->setTag(i);
            toggle->toggle(on(kOpciones[i][0]));
            toggle->setPosition({35.f, y});
            m_buttonMenu->addChild(toggle);

            auto label = CCLabelBMFont::create(kOpciones[i][1], "bigFont.fnt");
            label->setAnchorPoint({0.f, 0.5f});
            label->setScale(0.4f);
            label->setPosition({58.f, y});
            m_mainLayer->addChild(label);
        }
        auto more = CCMenuItemSpriteExtra::create(
            ButtonSprite::create("Más ajustes"), this, menu_selector(BrisaPanel::onMore));
        more->setScale(0.7f);
        more->m_baseScale = 0.7f;
        more->setPosition({140.f, 22.f});
        m_buttonMenu->addChild(more);
        return true;
    }

    void onToggle(CCObject* sender) {
        auto toggle = static_cast<CCMenuItemToggler*>(sender);
        // el estado cambia después de esta función
        Mod::get()->setSettingValue<bool>(kOpciones[toggle->getTag()][0], !toggle->isToggled());
        g_fallo = false;
        aplicarFPS();
    }

    void onMore(CCObject*) {
        openSettingsPopup(Mod::get());
    }
};

// Botón propio en el menú de pausa
class $modify(BrisaPause, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();
        auto size = CCDirector::get()->getWinSize();
        auto menu = CCMenu::create();
        menu->setPosition({0.f, 0.f});
        menu->setID("menu"_spr);
        auto button = CCMenuItemSpriteExtra::create(
            ButtonSprite::create("BR"), this, menu_selector(BrisaPause::onBrisa));
        button->setPosition({30.f, size.height * 0.78f});
        menu->addChild(button);
        this->addChild(menu, 100);
    }

    void onBrisa(CCObject*) {
        if (auto panel = BrisaPanel::create()) panel->show();
    }
};
