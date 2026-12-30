#include <Geode/Geode.hpp>
#include <Geode/modify/CCCircleWave.hpp>
#include <Geode/modify/CCMotionStreak.hpp>
#include <Geode/modify/CCParticleSystemQuad.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/ShaderLayer.hpp>
#include <Geode/ui/GeodeUI.hpp>
#include <algorithm>
#include <chrono>
#include <memory>
#include <string>

using namespace geode::prelude;

static bool on(char const* name) {
    return Mod::get()->getSettingValue<bool>(name);
}

// Un efecto se apaga con su interruptor o con Máximo rendimiento
static bool quitar(char const* name) {
    return on("maximo") || on("maximo-layout") || on(name);
}

static int num(char const* name) {
    return static_cast<int>(Mod::get()->getSettingValue<int64_t>(name));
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

class $modify(ShaderLayer) {
    void visit() {
        if (quitar("shaders")) return CCNode::visit();
        ShaderLayer::visit();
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
                    c = clamp(c + (c * 4.0 - around) * u_sharp, 0.0, 1.0);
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
        if (!on("resolucion") && !sharp) return;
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
    }

    void end() {
        if (!active) return;
        active = false;
        glBindFramebuffer(GL_FRAMEBUFFER, oldFbo);
        glViewport(view[0], view[1], view[2], view[3]);
        static const GLfloat pos[] = {-1, -1, 1, -1, -1, 1, 1, 1};
        static const GLfloat uv[] = {0, 0, 1, 0, 0, 1, 1, 1};
        program->use();
        auto id = program->getProgram();
        glUniform1i(glGetUniformLocation(id, "u_image"), 0);
        glUniform2f(glGetUniformLocation(id, "u_texel"), 1.f / w, 1.f / h);
        float strength = on("nitidez") ? num("fuerza") / 200.f : 0.f;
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
        if ((on("layout") || on("maximo-layout")) && object->m_objectType == GameObjectType::Decoration) {
            object->m_isHide = true;
        }
        PlayLayer::addObject(object);
    }

    void resetLevel() {
        PlayLayer::resetLevel();
        m_fields->running = false;
        m_fields->min = 0;
        m_fields->windows = 0;
    }

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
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

// Botón en la pausa para abrir los ajustes
class $modify(BrisaPause, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();
        auto menu = this->getChildByID("right-button-menu");
        if (!menu) return;
        auto button = CCMenuItemSpriteExtra::create(
            ButtonSprite::create("BR"), this, menu_selector(BrisaPause::onBrisa));
        button->setID("ajustes"_spr);
        menu->addChild(button);
        menu->updateLayout();
    }

    void onBrisa(CCObject*) {
        openSettingsPopup(Mod::get());
    }
};
