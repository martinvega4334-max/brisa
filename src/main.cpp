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
#include <string>

using namespace geode::prelude;

static bool on(char const* name) {
    return Mod::get()->getSettingValue<bool>(name);
}

// Un efecto se apaga con su interruptor o con Máximo rendimiento
static bool quitar(char const* name) {
    return on("maximo") || on(name);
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
