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

struct SavedCustomEntry {
    CCPoint pos;
    int type = 1;
};

static std::unordered_map<Ref<GameObject>, int> g_customObjects;
static std::vector<SavedCustomEntry> g_savedEntries;
static int g_activeCustomType = 0;
static bool g_levelLoaded = false;

static char const* getCustomSpriteName(int type) {
    switch (type) {
        case 2: return "circle_hole_small.png"_spr;
        case 3: return "circle_hole_medium.png"_spr;
        case 4: return "circle_hole_large.png"_spr;
        default: return "inverse_rounded_corner.png"_spr;
    }
}

static CCSprite* makeCustomSprite(int type, float targetSize = 30.f) {
    auto spr = CCSprite::create(getCustomSpriteName(type));
    if (!spr) spr = CCSprite::createWithSpriteFrameName("GJ_plusBtn_001.png");
    if (!spr) spr = CCSprite::create();
    if (spr && spr->getContentSize().width > 0.f) {
        spr->setScale(targetSize / spr->getContentSize().width);
    }
    return spr;
}

static CCSprite* makeButtonIcon(float targetSize = 24.f) {
    auto spr = CCSprite::create("customobjectsicon.png"_spr);
    if (!spr) return makeCustomSprite(1, targetSize);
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

static void saveCustomObjectsForLevel(GJGameLevel* level) {
    if (!level || !g_levelLoaded) return;
    std::vector<matjson::Value> out;
    for (auto const& [obj, type] : g_customObjects) {
        if (!obj || obj->retainCount() <= 1) continue;
        auto pos = obj->getPosition();
        out.push_back(matjson::makeObject({
            { "x", static_cast<double>(pos.x) },
            { "y", static_cast<double>(pos.y) },
            { "t", type }
        }));
    }
    Mod::get()->setSavedValue(getLevelSaveKey(level), out);
    (void)Mod::get()->saveData();
}

static void loadSavedEntries(GJGameLevel* level) {
    g_savedEntries.clear();
    if (!level) return;
    auto saved = Mod::get()->getSavedValue<std::vector<matjson::Value>>(getLevelSaveKey(level));
    for (auto const& entry : saved) {
        if (entry.isObject() && entry.contains("x") && entry.contains("y")) {
            g_savedEntries.push_back({
                {
                    static_cast<float>(entry["x"].asDouble().unwrapOr(0.0)),
                    static_cast<float>(entry["y"].asDouble().unwrapOr(0.0))
                },
                static_cast<int>(entry.contains("t") ? entry["t"].asInt().unwrapOr(1) : 1)
            });
        }
    }
}
class VisualSyncLayer : public CCNode {
public:
    struct VisualItem { Ref<CCSprite> spr; int type = 0; };
    std::unordered_map<Ref<GameObject>, VisualItem> m_items;
    std::unordered_set<GameObject*> m_seenBaseObjects;
    int m_saveTick = 0;

    static VisualSyncLayer* create() {
        auto ret = new VisualSyncLayer();
        if (ret && ret->init()) { ret->autorelease(); return ret; }
        CC_SAFE_DELETE(ret); return nullptr;
    }

    bool init() override {
        if (!CCNode::init()) return false;
        this->scheduleUpdate();
        return true;
    }

    void scanForSavedObjects(GJBaseGameLayer* gameLayer) {
        if (g_savedEntries.empty() || !gameLayer) return;
        auto tryMatch = [&](GameObject* obj) {
            if (!obj || obj->m_objectID != 211 || g_customObjects.count(obj)) return;
            for (auto const& t : g_savedEntries) {
                if (isNearPos(obj->getPosition(), t.pos)) {
                    g_customObjects[obj] = t.type;
                    obj->m_isHide = true; obj->setVisible(false); break;
                }
            }
        };
        if (gameLayer->m_objects) {
            for (auto node : CCArrayExt<CCObject*>(gameLayer->m_objects)) tryMatch(typeinfo_cast<GameObject*>(node));
        }
        if (gameLayer->m_objectLayer) {
            for (auto child : CCArrayExt<CCNode*>(gameLayer->m_objectLayer->getChildren())) {
                if (auto batch = typeinfo_cast<CCSpriteBatchNode*>(child)) {
                    for (auto node : CCArrayExt<CCNode*>(batch->getChildren())) tryMatch(typeinfo_cast<GameObject*>(node));
                }
            }
        }
    }

    void update(float) override {
        auto gameLayer = GJBaseGameLayer::get();
        if (!gameLayer) return;
        this->scanForSavedObjects(gameLayer);
        g_levelLoaded = true;

        if (auto ed = LevelEditorLayer::get()) {
            if (++m_saveTick >= 30) { m_saveTick = 0; saveCustomObjectsForLevel(ed->m_level); }
        }

        for (auto it = g_customObjects.begin(); it != g_customObjects.end(); ) {
            GameObject* obj = it->first;
            int objType = it->second;
            if (!obj || obj->retainCount() <= 1) { it = g_customObjects.erase(it); continue; }

            auto& item = m_items[obj];
            if (!item.spr || item.type != objType) {
                if (item.spr) item.spr->removeFromParent();
                item.spr = makeCustomSprite(objType, 30.f);
                item.type = objType;
                if (!item.spr) { it = g_customObjects.erase(it); continue; }
                this->addChild(item.spr, 10);
            }

            auto spr = item.spr;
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
                if (auto ed = LevelEditorLayer::get()) {
                    if (ed->m_currentLayer >= 0 && obj->m_editorLayer != ed->m_currentLayer && obj->m_editorLayer2 != ed->m_currentLayer) {
                        alpha = static_cast<GLubyte>(alpha * 0.35f);
                    }
                }
                spr->setColor(col);
                spr->setOpacity(alpha);
            }
            ++it;
        }

        for (auto it = m_items.begin(); it != m_items.end(); ) {
            if (g_customObjects.find(it->first) == g_customObjects.end()) {
                if (it->second.spr) it->second.spr->removeFromParent();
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
        g_levelLoaded = false; g_activeCustomType = 0; g_customObjects.clear();
        loadSavedEntries(level);
        if (!LevelEditorLayer::init(level, noUI)) return false;
        attachVisualLayer(this);
        return true;
    }

    GameObject* createObject(int key, CCPoint position, bool noUndo) {
        auto obj = LevelEditorLayer::createObject(key, position, noUndo);
        if (obj && key == 211 && g_activeCustomType > 0) {
            g_customObjects[obj] = g_activeCustomType;
            obj->m_isHide = true;
            obj->setVisible(false);
        }
        return obj;
    }

    void onExit() override { g_customObjects.clear(); CCLayer::onExit(); }
};

class $modify(ExtraObjectsPlayLayer, PlayLayer) {
    bool init(GJGameLevel* level, bool useReplay) {
        g_levelLoaded = false; g_customObjects.clear();
        loadSavedEntries(level);
        if (!PlayLayer::init(level, useReplay)) return false;
        attachVisualLayer(this);
        return true;
    }
    void onExit() override { g_customObjects.clear(); CCLayer::onExit(); }
};

class $modify(ExtraObjectsPauseLayer, EditorPauseLayer) {
    void onSave(CCObject* s) { if (auto e = LevelEditorLayer::get()) saveCustomObjectsForLevel(e->m_level); EditorPauseLayer::onSave(s); }
    void onSaveAndExit(CCObject* s) { if (auto e = LevelEditorLayer::get()) saveCustomObjectsForLevel(e->m_level); EditorPauseLayer::onSaveAndExit(s); }
    void onSaveAndPlay(CCObject* s) { if (auto e = LevelEditorLayer::get()) saveCustomObjectsForLevel(e->m_level); EditorPauseLayer::onSaveAndPlay(s); }
    void FLAlert_Clicked(FLAlertLayer* a, bool b) { if (b) { if (auto e = LevelEditorLayer::get()) saveCustomObjectsForLevel(e->m_level); } EditorPauseLayer::FLAlert_Clicked(a, b); }
};

class $modify(ExtraObjectsEditorUI, EditorUI) {
    struct Fields {
        CCMenu* m_extraMenu = nullptr;
        std::unordered_map<int, CCMenuItemSpriteExtra*> m_customBtns;
        CreateMenuItem* m_proxyCreateBtn = nullptr;
        bool m_extraOpen = false;
        bool m_proxySelected = false;
    };

    CCSprite* makeSlotVisual(CCSprite* icon, bool selected) {
        auto bg = CCScale9Sprite::create(selected ? "GJ_button_02.png" : "GJ_button_04.png");
        bg->setContentSize({ 40.f, 40.f });
        if (icon) { icon->setPosition(bg->getContentSize() * 0.5f); bg->addChild(icon, 5); }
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
        for (auto const& [type, btn] : m_fields->m_customBtns) {
            if (btn) btn->setNormalImage(this->makeSlotVisual(makeCustomSprite(type, 24.f), g_activeCustomType == type));
        }
    }

    void clearCustomSelection() { g_activeCustomType = 0; m_fields->m_proxySelected = false; this->updateCustomButtonHighlights(); }

    void hideExtraBar() {
        if (m_fields->m_proxyCreateBtn && m_selectedObjectIndex == 211) {
            EditorUI::onCreateButton(m_fields->m_proxyCreateBtn);
        }
        m_fields->m_extraOpen = false;
        this->clearCustomSelection();
        if (m_fields->m_extraMenu) m_fields->m_extraMenu->setVisible(false);
    }

    void setupCreateMenu() {
        EditorUI::setupCreateMenu();
        auto winSize = CCDirector::sharedDirector()->getWinSize();

        auto proxyBtn = this->getCreateBtn(211, 4);
        proxyBtn->setVisible(false);
        m_fields->m_proxyCreateBtn = proxyBtn;
        this->addChild(proxyBtn);

        auto extraMenu = CCMenu::create();
        extraMenu->setPosition({ winSize.width * 0.5f, 45.f });
        extraMenu->setContentSize({ 360.f, 80.f });

        for (int type = 1; type <= 4; ++type) {
            auto btn = CCMenuItemSpriteExtra::create(
                this->makeSlotVisual(makeCustomSprite(type, 24.f), false),
                this,
                menu_selector(ExtraObjectsEditorUI::onSelectCustomObjBtn)
            );
            btn->setTag(type);
            btn->setID(fmt::format("custom-obj-btn-{}", type));
            m_fields->m_customBtns[type] = btn;
            extraMenu->addChild(btn);
        }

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
        if (!m_fields->m_extraOpen) this->clearCustomSelection();
        this->updateBarVisibility();
    }

    void onSelectBuildTab(CCObject* s) { this->hideExtraBar(); EditorUI::onSelectBuildTab(s); }
    void toggleMode(CCObject* s) { this->hideExtraBar(); EditorUI::toggleMode(s); }

    void onSelectCustomObjBtn(CCObject* s) {
        if (m_fields->m_proxyCreateBtn && !m_fields->m_proxySelected) {
            EditorUI::onCreateButton(m_fields->m_proxyCreateBtn);
            m_fields->m_proxySelected = true;
        }
        g_activeCustomType = s ? s->getTag() : 1;
        this->updateCustomButtonHighlights();
        this->updateBarVisibility();
    }

    void onCreateButton(CCObject* s) { this->clearCustomSelection(); EditorUI::onCreateButton(s); }

    void onDuplicate(CCObject* s) {
        int dupType = 0;
        if (auto sel = this->getSelectedObjects()) {
            for (auto node : CCArrayExt<CCObject*>(sel)) {
                if (auto obj = typeinfo_cast<GameObject*>(node)) {
                    auto it = g_customObjects.find(obj);
                    if (it != g_customObjects.end()) { dupType = it->second; break; }
                }
            }
        }
        EditorUI::onDuplicate(s);
        if (dupType > 0) {
            if (auto sel = this->getSelectedObjects()) {
                for (auto node : CCArrayExt<CCObject*>(sel)) {
                    if (auto obj = typeinfo_cast<GameObject*>(node)) {
                        if (obj->m_objectID == 211 && !g_customObjects.count(obj)) {
                            g_customObjects[obj] = dupType;
                            obj->m_isHide = true; obj->setVisible(false);
                        }
                    }
                }
            }
        }
    }

    void onDelete(CCObject* s) {
        if (auto sel = this->getSelectedObjects()) {
            for (auto node : CCArrayExt<CCObject*>(sel)) {
                if (auto obj = typeinfo_cast<GameObject*>(node)) g_customObjects.erase(obj);
            }
        }
        EditorUI::onDelete(s);
    }
};