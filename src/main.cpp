#include <Geode/Geode.hpp>
#include <Geode/loader/Dirs.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/ui/Notification.hpp>
#include <Geode/ui/Popup.hpp>
#include <Geode/ui/TextInput.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/utils/file.hpp>
#include <gdr/gdr.hpp>
#include <cmath>

#include "Buffer.hpp"

using namespace geode::prelude;

namespace {

struct LoadedReplay {
    double tps = 240.0;
    std::vector<gdr::Input<>> inputs;
};

LoadedReplay g_replay;
mb::Buffer g_buffer;
int64_t g_tick = 0;
bool g_passThrough = false;

float cfg(char const* key, float def) {
    return Mod::get()->getSavedValue<float>(key, def);
}

bool enabled() {
    return Mod::get()->getSavedValue<bool>("enabled", true);
}

void notifyError(std::string const& text) {
    log::error("{}", text);
    Notification::create(text, NotificationIcon::Error)->show();
}

// Переводим кадры макроса в тики игры (240 в секунду) и добавляем поправку
void rebuildMacro() {
    auto offset = static_cast<int64_t>(cfg("offset", 0.f));
    std::vector<mb::Event> events;
    events.reserve(g_replay.inputs.size());
    for (auto const& in : g_replay.inputs) {
        auto tick = std::llround(in.frame * 240.0 / g_replay.tps) + offset;
        events.push_back({tick, static_cast<int>(in.button), in.down, in.player2});
    }
    g_buffer.setMacro(std::move(events));
}

// Путь принимаем шаблоном: Geode v6 отдаёт asp::fs::Path
template <class Path>
bool loadReplay(Path const& path) {
    auto read = file::readBinary(path);
    if (read.isErr()) {
        notifyError("Cannot read file: " + std::string(read.unwrapErr()));
        return false;
    }
    auto bytes = std::move(read).unwrap();

    auto parsed = gdr::Replay<>::importData(bytes);
    if (parsed.isErr()) {
        notifyError("Not a gdr2 replay: " + std::string(parsed.unwrapErr()));
        return false;
    }
    auto& replay = parsed.unwrap();

    g_replay.tps = replay.framerate > 0 ? replay.framerate : 240.0;
    g_replay.inputs = std::move(replay.inputs);
    rebuildMacro();
    log::info("Loaded {} inputs, {} tps", g_replay.inputs.size(), g_replay.tps);
    return true;
}

// Где именно Eclipse хранит реплеи, не подтверждено: проверяем обе папки
std::optional<asp::fs::Path> eclipseDir() {
    for (auto base : {dirs::getModsSaveDir(), dirs::getModConfigDir()}) {
        auto dir = base / "eclipse.eclipse-menu" / "replays";
        if (dir.exists()) return dir;
    }
    return std::nullopt;
}

class MacroPopup : public Popup {
protected:
    CCLabelBMFont* m_status = nullptr;

    bool init() {
        if (!Popup::init(340.f, 230.f)) return false;
        this->setTitle("Macro Buffer");

        m_status = CCLabelBMFont::create(" ", "chatFont.fnt");
        m_mainLayer->addChildAtPosition(m_status, Anchor::Top, {0.f, -48.f});
        this->refresh();

        this->addField("From %", "from", 0.f, {-80.f, 25.f});
        this->addField("To %", "to", 100.f, {80.f, 25.f});
        this->addField("Window (ticks)", "window", 6.f, {-80.f, -30.f});
        this->addField("Offset (ticks)", "offset", 0.f, {80.f, -30.f});

        auto load = CCMenuItemSpriteExtra::create(
            ButtonSprite::create("Load .gdr2"), this, menu_selector(MacroPopup::onPick));
        m_buttonMenu->addChildAtPosition(load, Anchor::Bottom, {-70.f, 30.f});

        auto toggle = CCMenuItemSpriteExtra::create(
            ButtonSprite::create(enabled() ? "Buffer: ON" : "Buffer: OFF"),
            this, menu_selector(MacroPopup::onToggle));
        m_buttonMenu->addChildAtPosition(toggle, Anchor::Bottom, {75.f, 30.f});
        return true;
    }

    void addField(char const* title, char const* key, float def, CCPoint pos) {
        auto label = CCLabelBMFont::create(title, "bigFont.fnt");
        label->setScale(0.4f);
        m_mainLayer->addChildAtPosition(label, Anchor::Center, {pos.x, pos.y + 20.f});

        auto input = TextInput::create(90.f, "0");
        input->setNumericMode(true);
        input->setCommonFilter(CommonFilter::Float);
        if (std::string_view(key) == "offset") input->setCommonFilter(CommonFilter::Int);
        input->setString(fmt::format("{}", cfg(key, def)));
        input->setCallback([key = std::string(key)](auto const& text) {
            if (auto value = numFromString<float>(text)) {
                Mod::get()->setSavedValue<float>(key, value.unwrap());
                if (key == "offset") rebuildMacro();
            }
        });
        m_mainLayer->addChildAtPosition(input, Anchor::Center, pos);
    }

    void refresh() {
        auto text = g_replay.inputs.empty()
            ? std::string("No macro loaded")
            : fmt::format("{} inputs, {} tps", g_replay.inputs.size(), g_replay.tps);
        m_status->setString(text.c_str());
    }

    void onToggle(CCObject* sender) {
        bool value = !enabled();
        Mod::get()->setSavedValue<bool>("enabled", value);
        g_buffer.reset();
        auto item = static_cast<CCMenuItemSpriteExtra*>(sender);
        static_cast<ButtonSprite*>(item->getNormalImage())->setString(value ? "Buffer: ON" : "Buffer: OFF");
    }

    void onPick(CCObject*) {
        file::FilePickOptions options;
        options.filters.push_back({"GDR2 replay", {"*.gdr2"}});
        if (auto dir = eclipseDir()) options.defaultPath = *dir;

        async::spawn(
            file::pick(file::PickMode::OpenFile, options),
            [self = Ref<MacroPopup>(this)](auto result) {
                if (result.isErr()) {
                    notifyError("File picker failed");
                    return;
                }
                auto picked = std::move(result).unwrap();
                if (!picked) return; // отмена
                if (loadReplay(*picked)) {
                    Mod::get()->setSavedValue<std::string>("macro-path", std::string(picked->string()));
                    self->refresh();
                }
            });
    }

public:
    static MacroPopup* create() {
        auto ret = new MacroPopup();
        if (ret->init()) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }
};

}

class $modify(MBGameLayer, GJBaseGameLayer) {
    void processCommands(float dt, bool isHalfTick, bool isLastTick) {
        g_tick = m_gameState.m_currentProgress;

        auto play = PlayLayer::get();
        if (play && static_cast<GJBaseGameLayer*>(play) == this) {
            for (auto const& ev : g_buffer.due(g_tick)) {
                g_passThrough = true;
                this->handleButton(ev.down, ev.button, ev.isPlayer1);
                g_passThrough = false;
            }
        }
        GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
    }

    void handleButton(bool down, int button, bool isPlayer1) {
        auto play = PlayLayer::get();
        if (g_passThrough || !enabled() || !play ||
            static_cast<GJBaseGameLayer*>(play) != this || g_buffer.macro.empty()) {
            return GJBaseGameLayer::handleButton(down, button, isPlayer1);
        }

        float percent = play->getCurrentPercent();
        bool inRange = percent >= cfg("from", 0.f) && percent <= cfg("to", 100.f);
        bool p2 = m_levelSettings->m_twoPlayerMode && !isPlayer1;
        int window = static_cast<int>(cfg("window", 6.f));

        log::debug("input tick={} button={} down={} p2={}", g_tick, button, down, p2);
        if (g_buffer.onInput({g_tick, button, down, p2, isPlayer1}, window, inRange)) {
            GJBaseGameLayer::handleButton(down, button, isPlayer1);
        }
    }
};

class $modify(MBPlayLayer, PlayLayer) {
    bool init(GJGameLevel* level, bool useReplay, bool dontCreateObjects) {
        if (!PlayLayer::init(level, useReplay, dontCreateObjects)) return false;
        auto saved = Mod::get()->getSavedValue<std::string>("macro-path", "");
        if (g_replay.inputs.empty() && !saved.empty()) loadReplay(asp::fs::Path(saved));
        return true;
    }

    void resetLevel() {
        g_buffer.reset();
        g_passThrough = true; // служебные отпускания самой игры не буферизуем
        PlayLayer::resetLevel();
        g_passThrough = false;
        g_tick = m_gameState.m_currentProgress;
    }

    void onQuit() {
        g_buffer.reset();
        PlayLayer::onQuit();
    }
};

class $modify(MBPauseLayer, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();
        auto button = CCMenuItemSpriteExtra::create(
            ButtonSprite::create("MB"), this, menu_selector(MBPauseLayer::onMacroBuffer));
        auto menu = CCMenu::create();
        menu->setPosition({35.f, 35.f});
        menu->addChild(button);
        this->addChild(menu, 10);
    }

    void onMacroBuffer(CCObject*) {
        MacroPopup::create()->show();
    }
};
