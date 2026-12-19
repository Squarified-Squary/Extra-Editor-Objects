#include <algorithm>
#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <Geode/modify/EditorPauseLayer.hpp>
#include <Geode/modify/LevelEditorLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/utils/base64.hpp>
#include <unordered_map>
#include <unordered_set>

using namespace geode::prelude;

static std::unordered_set<Ref<GameObject>> g_inverseCorners;
static std::vector<CCPoint> g_savedCoords;
static int g_activeCustomType = 0;
static bool g_levelLoaded = false;

static CCSprite* makeCornerSprite(float targetSize = 30.f) {
    auto spr = CCSprite::create("inverse_rounded_corner.png"_spr);
    if (!spr) spr = CCSprite::createWithSpriteFrameName("GJ_plusBtn_001.png");
    if (!spr) spr = CCSprite::create();
    if (spr && spr->getContentSize().width > 0.f) {
        spr->setScale(targetSize / spr->getContentSize().width);
    }
    return spr;
}

static CCSprite* makeButtonIcon(float targetSize = 24.f) {
    auto spr = CCSprite::create("customobjectsicon.png"_spr);
    if (!spr) return makeCornerSprite(targetSize);
    if (spr->getContentSize().width > 0.f) {
        spr->setScale(targetSize / spr->getContentSize().width);
    }
    return spr;
}

static std::string getLevelSaveKey(GJGameLevel* level) {
    if (!level) return "corners_default";
    std::string name = level->m_levelName;
    if (name.empty()) name = "unnamed";
    return "corners_" + geode::utils::base64::encode(fmt::format("{}_{}", name, level->m_levelID.value()));
}

static bool isNearPos(CCPoint a, CCPoint b, float eps = 1.5f) {
    return std::abs(a.x - b.x) <= eps && std::abs(a.y - b.y) <= eps;
}

static void saveCornersForLevel(GJGameLevel* level) {
    if (!level || !g_levelLoaded) return;
    std::vector<matjson::Value> out;
    for (auto obj : g_inverseCorners) {
        if (!obj) continue;
        auto pos = obj->getPosition();
        out.push_back(matjson::makeObject({
            { "x", static_cast<double>(pos.x) },
            { "y", static_cast<double>(pos.y) }
        }));
    }
    Mod::get()->setSavedValue(getLevelSaveKey(level), out);
    (void)Mod::get()->saveData();
}

static void loadSavedCoords(GJGameLevel* level) {
    g_savedCoords.clear();
    if (!level) return;
    auto saved = Mod::get()->getSavedValue<std::vector<matjson::Value>>(getLevelSaveKey(level));
    for (auto const& entry : saved) {
        if (entry.isObject() && entry.contains("x") && entry.contains("y")) {
            g_savedCoords.push_back({
                static_cast<float>(entry["x"].asDouble().unwrapOr(0.0)),
                static_cast<float>(entry["y"].asDouble().unwrapOr(0.0))
            });
        }
    }
}

class VisualSyncLayer : public CCNode {
public:
    std::unordered_map<Ref<GameObject>, Ref<CCSprite>> m_items;
    unsigned int m_lastUndoCount = 0;
    int m_saveTick = 0;

    static VisualSyncLayer* create() {
        auto ret = new VisualSyncLayer();
        if (ret && ret->init()) {
            ret->autorelease();
            return ret;
        }
        CC_SAFE_DELETE(ret);
        return nullptr;
    }

    bool init() override {
        if (!CCNode::init()) return false;
        this->scheduleUpdate();
        return true;
    }

    void scanForSavedCorners(GJBaseGameLayer* gameLayer) {
        if (g_savedCoords.empty() || !gameLayer) return;
        auto tryMatch = [&](GameObject* obj) {
            if (!obj || obj->m_objectID != 211 || g_inverseCorners.count(obj)) return;
            for (auto const& t : g_savedCoords) {
                if (isNearPos(obj->getPosition(), t)) {
                    g_inverseCorners.insert(obj);
                    obj->m_isHide = true;
                    obj->setVisible(false);
                    break;
                }
            }
        };
        if (gameLayer->m_objects) {
            for (auto node : CCArrayExt<CCObject*>(gameLayer->m_objects)) {
                tryMatch(typeinfo_cast<GameObject*>(node));
            }
        }
        if (gameLayer->m_objectLayer) {
            for (auto child : CCArrayExt<CCNode*>(gameLayer->m_objectLayer->getChildren())) {
                if (auto batch = typeinfo_cast<CCSpriteBatchNode*>(child)) {
                    for (auto node : CCArrayExt<CCNode*>(batch->getChildren())) {
                        tryMatch(typeinfo_cast<GameObject*>(node));
                    }
                }
            }
        }
    }

    void update(float) override {
        auto gameLayer = GJBaseGameLayer::get();
        if (!gameLayer) return;

        this->scanForSavedCorners(gameLayer);
        g_levelLoaded = true;

        if (auto ed = LevelEditorLayer::get()) {
            if (g_activeCustomType == 1) {
                if (auto ui = ed->m_editorUI) {
                    if (auto sel = ui->getSelectedObjects()) {
                        for (auto node : CCArrayExt<CCObject*>(sel)) {
                            if (auto obj = typeinfo_cast<GameObject*>(node)) {
                                if (obj->m_objectID == 211 && !g_inverseCorners.count(obj)) {
                                    g_inverseCorners.insert(obj);
                                    obj->m_isHide = true;
                                    obj->setVisible(false);
                                }
                            }
                        }
                    }
                }
                if (ed->m_undoObjects) {
                    unsigned int cnt = ed->m_undoObjects->count();
                    if (cnt > m_lastUndoCount) {
                        for (unsigned int i = m_lastUndoCount; i < cnt; ++i) {
                            if (auto undo = typeinfo_cast<UndoObject*>(ed->m_undoObjects->objectAtIndex(i))) {
                                if (undo->m_command == UndoCommand::New && undo->m_objects) {
                                    for (auto node : CCArrayExt<CCObject*>(undo->m_objects)) {
                                        if (auto obj = typeinfo_cast<GameObject*>(node)) {
                                            if (obj->m_objectID == 211) {
                                                g_inverseCorners.insert(obj);
                                                obj->m_isHide = true;
                                                obj->setVisible(false);
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
            if (ed->m_undoObjects) m_lastUndoCount = ed->m_undoObjects->count();

            if (++m_saveTick >= 30) {
                m_saveTick = 0;
                saveCornersForLevel(ed->m_level);
            }
        }

        for (auto it = g_inverseCorners.begin(); it != g_inverseCorners.end(); ) {
            GameObject* obj = *it;
            if (!obj || obj->retainCount() <= 1) {
                it = g_inverseCorners.erase(it);
                continue;
            }

            auto& spr = m_items[obj];
            if (!spr) {
                spr = makeCornerSprite(30.f);
                if (!spr) {
                    it = g_inverseCorners.erase(it);
                    continue;
                }
                this->addChild(spr, 10);
            }

            obj->m_isHide = true;
            obj->setVisible(false);
            spr->setVisible(PlayLayer::get() != nullptr || obj->getParent() != nullptr);
            spr->setPosition(obj->getPosition());
            spr->setRotation(obj->getRotation());

            float w = spr->getContentSize().width;
            float baseScale = (w > 0.f) ? (30.f / w) : 1.f;
            spr->setScaleX(baseScale * obj->getScaleX() * (obj->isFlipX() ? -1.f : 1.f));
            spr->setScaleY(baseScale * obj->getScaleY() * (obj->isFlipY() ? -1.f : 1.f));

            if (obj->m_isSelected) {
                spr->setColor({ 0, 255, 0 });
                spr->setOpacity(255);
            } else {
                ccColor3B col = { 255, 255, 255 };
                GLubyte alpha = 255;
                auto colorSpr = obj->m_detailColor ? obj->m_detailColor : obj->m_baseColor;
                if (gameLayer->m_effectManager && colorSpr) {
                    int colID = colorSpr->m_colorID > 0 ? colorSpr->m_colorID : colorSpr->m_defaultColorID;
                    if (colID > 0) {
                        col = gameLayer->m_effectManager->activeColorForIndex(colID);
                        if (auto ca = gameLayer->m_effectManager->getColorAction(colID)) {
                            alpha = static_cast<GLubyte>(std::clamp(ca->m_fromOpacity * 255.f, 0.f, 255.f));
                            spr->setBlendFunc(ca->m_blending ? ccBlendFunc{ GL_SRC_ALPHA, GL_ONE } : ccBlendFunc{ GL_ONE, GL_ONE_MINUS_SRC_ALPHA });
                        }
                    }
                }
                spr->setColor(col);
                spr->setOpacity(alpha);
            }
            ++it;
        }

        for (auto it = m_items.begin(); it != m_items.end(); ) {
            if (g_inverseCorners.find(it->first) == g_inverseCorners.end()) {
                if (it->second) it->second->removeFromParent();
                it = m_items.erase(it);
            } else {
                ++it;
            }
        }
    }
};
static void attachVisualLayer(GJBaseGameLayer* layer) {
    if (!layer || !layer->m_objectLayer) return;
    if (layer->m_objectLayer->getChildByID("extra-objects-visual-layer"_spr)) return;
    auto vLayer = VisualSyncLayer::create();
    vLayer->setID("extra-objects-visual-layer"_spr);
    layer->m_objectLayer->addChild(vLayer, 9999);
}

class $modify(ExtraObjectsEditorLayer, LevelEditorLayer) {
    bool init(GJGameLevel* level, bool noUI) {
        g_levelLoaded = false;
        g_activeCustomType = 0;
        g_inverseCorners.clear();
        loadSavedCoords(level);
        if (!LevelEditorLayer::init(level, noUI)) return false;
        attachVisualLayer(this);
        return true;
    }
    void onExit() override {
        g_inverseCorners.clear();
        CCLayer::onExit();
    }
};

class $modify(ExtraObjectsPlayLayer, PlayLayer) {
    bool init(GJGameLevel* level, bool useReplay) {
        g_levelLoaded = false;
        g_inverseCorners.clear();
        loadSavedCoords(level);
        if (!PlayLayer::init(level, useReplay)) return false;
        attachVisualLayer(this);
        return true;
    }
    void onExit() override {
        g_inverseCorners.clear();
        CCLayer::onExit();
    }
};

class $modify(ExtraObjectsPauseLayer, EditorPauseLayer) {
    void onSave(CCObject* sender) {
        if (auto editor = LevelEditorLayer::get()) saveCornersForLevel(editor->m_level);
        EditorPauseLayer::onSave(sender);
    }

    void onSaveAndExit(CCObject* sender) {
        if (auto editor = LevelEditorLayer::get()) saveCornersForLevel(editor->m_level);
        EditorPauseLayer::onSaveAndExit(sender);
    }

    void onSaveAndPlay(CCObject* sender) {
        if (auto editor = LevelEditorLayer::get()) saveCornersForLevel(editor->m_level);
        EditorPauseLayer::onSaveAndPlay(sender);
    }

    void FLAlert_Clicked(FLAlertLayer* alert, bool btn2) {
        if (btn2) {
            if (auto editor = LevelEditorLayer::get()) saveCornersForLevel(editor->m_level);
        }
        EditorPauseLayer::FLAlert_Clicked(alert, btn2);
    }
};

class $modify(ExtraObjectsEditorUI, EditorUI) {
    struct Fields {
        CCMenu* m_extraMenu = nullptr;
        CCMenuItemSpriteExtra* m_cornerBtn = nullptr;
        CreateMenuItem* m_proxyCreateBtn = nullptr;
        bool m_extraOpen = false;
    };

    CCSprite* makeSlotVisual(CCSprite* icon, bool selected) {
        auto bg = CCScale9Sprite::create(selected ? "GJ_button_02.png" : "GJ_button_04.png");
        bg->setContentSize({ 40.f, 40.f });
        if (icon) {
            icon->setPosition(bg->getContentSize() * 0.5f);
            bg->addChild(icon, 5);
        }
        auto wrap = CCSprite::create();
        wrap->setContentSize(bg->getContentSize());
        bg->setPosition(wrap->getContentSize() * 0.5f);
        wrap->addChild(bg);
        return wrap;
    }

    void updateBarVisibility() {
        if (m_fields->m_extraMenu) m_fields->m_extraMenu->setVisible(m_fields->m_extraOpen);
        if (m_createButtonBars) {
            int count = static_cast<int>(m_createButtonBars->count());
            for (int i = 0; i < count; ++i) {
                if (auto bar = typeinfo_cast<EditButtonBar*>(m_createButtonBars->objectAtIndex(i))) {
                    bar->setVisible(!m_fields->m_extraOpen && i == m_selectedTab);
                }
            }
        }
    }

    void updateCustomButtonHighlights() {
        if (m_fields->m_cornerBtn) {
            m_fields->m_cornerBtn->setNormalImage(
                this->makeSlotVisual(makeCornerSprite(24.f), g_activeCustomType == 1)
            );
        }
    }

    void clearCustomSelection() {
        g_activeCustomType = 0;
        this->updateCustomButtonHighlights();
    }

    void hideExtraBar() {
        m_fields->m_extraOpen = false;
        this->clearCustomSelection();
        if (m_fields->m_extraMenu) m_fields->m_extraMenu->setVisible(false);
    }

    void setupCreateMenu() {
        EditorUI::setupCreateMenu();
        auto winSize = CCDirector::sharedDirector()->getWinSize();

        auto objBtn = CCMenuItemSpriteExtra::create(
            this->makeSlotVisual(makeCornerSprite(24.f), false),
            this,
            menu_selector(ExtraObjectsEditorUI::onSelectInverseCornerBtn)
        );
        objBtn->setID("inverse-corner-btn"_spr);
        m_fields->m_cornerBtn = objBtn;

        auto proxyBtn = this->getCreateBtn(211, 4);
        proxyBtn->setVisible(false);
        m_fields->m_proxyCreateBtn = proxyBtn;
        this->addChild(proxyBtn);

        auto extraMenu = CCMenu::create();
        extraMenu->setPosition({ winSize.width * 0.5f, 45.f });
        extraMenu->setContentSize({ 360.f, 80.f });
        extraMenu->addChild(objBtn);
        extraMenu->setLayout(RowLayout::create()->setGap(6.f)->setAxisAlignment(AxisAlignment::Center));
        extraMenu->setVisible(false);
        this->addChild(extraMenu, 20);
        m_fields->m_extraMenu = extraMenu;

        auto icon = makeButtonIcon(24.f);
        auto tabSpr = CircleButtonSprite::create(icon, CircleBaseColor::Green, CircleBaseSize::Small);
        auto toggleBtn = CCMenuItemSpriteExtra::create(tabSpr, this, menu_selector(ExtraObjectsEditorUI::onToggleExtraBar));
        toggleBtn->setID("extra-objects-toggle"_spr);

        auto sideMenu = CCMenu::create();
        sideMenu->setPosition({ 68.f, winSize.height - 67.f });
        sideMenu->addChild(toggleBtn);
        this->addChild(sideMenu, 20);
    }

    void onToggleExtraBar(CCObject*) {
        if (m_selectedMode != 2) {
            if (auto buildBtn = this->getChildByIDRecursive("build-mode-button")) this->toggleMode(buildBtn);
        }
        m_fields->m_extraOpen = !m_fields->m_extraOpen;
        if (!m_fields->m_extraOpen) {
            this->clearCustomSelection();
        }
        this->updateBarVisibility();
    }

    void onSelectBuildTab(CCObject* sender) { this->hideExtraBar(); EditorUI::onSelectBuildTab(sender); }
    void toggleMode(CCObject* sender) { this->hideExtraBar(); EditorUI::toggleMode(sender); }

    void onSelectInverseCornerBtn(CCObject*) {
        if (m_fields->m_proxyCreateBtn) EditorUI::onCreateButton(m_fields->m_proxyCreateBtn);
        g_activeCustomType = 1;
        this->updateCustomButtonHighlights();
        this->updateBarVisibility();
    }

    void onCreateButton(CCObject* sender) {
        this->clearCustomSelection();
        EditorUI::onCreateButton(sender);
    }

    void onDuplicate(CCObject* sender) {
        bool hadCorner = false;
        if (auto sel = this->getSelectedObjects()) {
            for (auto node : CCArrayExt<CCObject*>(sel)) {
                if (auto obj = typeinfo_cast<GameObject*>(node)) {
                    if (g_inverseCorners.count(obj)) { hadCorner = true; break; }
                }
            }
        }
        EditorUI::onDuplicate(sender);
        if (hadCorner) {
            if (auto sel = this->getSelectedObjects()) {
                for (auto node : CCArrayExt<CCObject*>(sel)) {
                    if (auto obj = typeinfo_cast<GameObject*>(node)) {
                        if (obj->m_objectID == 211) {
                            g_inverseCorners.insert(obj);
                            obj->m_isHide = true;
                            obj->setVisible(false);
                        }
                    }
                }
            }
        }
    }

    void onDelete(CCObject* sender) {
        if (auto sel = this->getSelectedObjects()) {
            for (auto node : CCArrayExt<CCObject*>(sel)) {
                if (auto obj = typeinfo_cast<GameObject*>(node)) {
                    g_inverseCorners.erase(obj);
                }
            }
        }
        EditorUI::onDelete(sender);
    }
};