// Imitacion MINIMA de la parte de Geode y Cocos2d que usa src/main.cpp. Sirve solo para que el compilador revise
// sintaxis, tipos y nombres de MI codigo (el que va despues de #ifndef SC_SIN_GEODE). NO valida las firmas reales
// de Geode: eso solo lo hace la compilacion con el SDK de verdad (job "android64" del workflow).
#pragma once
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <type_traits>
#include <vector>
#include <unordered_set>

namespace cocos2d {
struct CCPoint { float x = 0, y = 0; CCPoint() = default; CCPoint(float a, float b) : x(a), y(b) {} };
struct CCSize { float width = 0, height = 0; CCSize() = default; CCSize(float a, float b) : width(a), height(b) {} };
struct ccColor4B { unsigned char r, g, b, a; };
enum { kCCTexture2DPixelFormat_RGBA8888 = 0 };
enum CCTextAlignment { kCCTextAlignmentLeft, kCCTextAlignmentCenter, kCCTextAlignmentRight };

class CCObject {
public:
    virtual ~CCObject() = default;
    CCObject* autorelease() { return this; }
    void release() {}
    int getTag() const { return tag_; }
    void setTag(int t) { tag_ = t; }
private:
    int tag_ = 0;
};
typedef void (CCObject::*SEL_MenuHandler)(CCObject*);
typedef void (CCObject::*SEL_SCHEDULE)(float);
#define menu_selector(_SELECTOR) (cocos2d::SEL_MenuHandler)(&_SELECTOR)
#define schedule_selector(_SELECTOR) (cocos2d::SEL_SCHEDULE)(&_SELECTOR)

enum class Anchor { Center };

class CCNode : public CCObject {
public:
    static CCNode* create() { return new CCNode(); }
    virtual bool init() { return true; }
    CCNode* getChildByID(const std::string&) { return nullptr; }
    void addChild(CCNode*, int = 0) {}
    void addChildAtPosition(CCNode*, Anchor, CCPoint) {}
    void setID(const std::string&) {}
    void setPosition(CCPoint) {}
    void setPositionY(float) {}
    void setScale(float) {}
    void setAnchorPoint(CCPoint) {}
    void setVisible(bool) {}
    void removeFromParent() {}
    CCSize getContentSize() const { return {}; }
    void schedule(SEL_SCHEDULE, float) {}
    void unschedule(SEL_SCHEDULE) {}
};

class CCMenu : public CCNode { public: static CCMenu* create() { return new CCMenu(); } };
class CCLayerColor : public CCNode {
public:
    static CCLayerColor* create(ccColor4B, float, float) { return new CCLayerColor(); }
    void changeWidth(float) {}
};
class CCLabelBMFont : public CCNode {
public:
    static CCLabelBMFont* create(const char*, const char*) { return new CCLabelBMFont(); }
    void setString(const char*) {}
    void setWidth(float) {}
    void setAlignment(CCTextAlignment) {}
    void limitLabelWidth(float, float, float) {}
};
class CCTexture2D : public CCObject {
public:
    bool initWithData(const void*, int, unsigned, unsigned, CCSize) { return true; }
    void setAliasTexParameters() {}
};
class CCSprite : public CCNode { public: static CCSprite* createWithTexture(CCTexture2D*) { return new CCSprite(); } };
class CCMenuItemSpriteExtra : public CCNode {
public:
    static CCMenuItemSpriteExtra* create(CCNode*, CCObject*, SEL_MenuHandler) { return new CCMenuItemSpriteExtra(); }
    void setEnabled(bool) {}
};
class CCArray : public CCObject { public: unsigned int count() const { return 0; } };
class CCScene : public CCNode {};
class CCDirector { public: static CCDirector* get() { static CCDirector d; return &d; } CCSize getWinSize() { return {480.f, 320.f}; } CCScene* getRunningScene() { static CCScene e; return &e; } };
}  // namespace cocos2d

class ButtonSprite : public cocos2d::CCNode {
public:
    static ButtonSprite* create(const char*) { return new ButtonSprite(); }
    void setString(const char*) {}
};
class GameObject : public cocos2d::CCNode {};
class LevelEditorLayer : public cocos2d::CCNode {
public:
    cocos2d::CCArray* m_objects = nullptr;
    cocos2d::CCArray* createObjectsFromString(const std::string&, bool, bool) { return nullptr; }
    void removeObject(GameObject*, bool) {}
    bool saveLevel() { return true; }
};
class LocalLevelManager {
public:
    static LocalLevelManager* get() { static LocalLevelManager m; return &m; }
    bool save(bool) { return true; }
};
class FLAlertLayer : public cocos2d::CCNode {
public:
    static FLAlertLayer* create(const char*, const std::string&, const char*) { return new FLAlertLayer(); }
    void show() {}
};
class EditorUI : public cocos2d::CCNode {
public:
    virtual bool init(LevelEditorLayer*) { return true; }
    LevelEditorLayer* m_editorLayer = nullptr;
};
class EditorPauseLayer : public cocos2d::CCNode {
public:
    virtual bool init(LevelEditorLayer*) { return true; }
    LevelEditorLayer* m_editorLayer = nullptr;
};
#define $modify(Name, Base) Name : public Base

namespace asp::fs {
// imita solo lo que usa el mod: string(), operator/ y nada de conversion a std::filesystem::path
class Path {
    std::string p_;
public:
    Path() = default;
    Path(const char* s) : p_(s) {}
    Path(const std::string& s) : p_(s) {}
    std::string string() const { return p_; }
    const char* c_str() const { return p_.c_str(); }
    bool empty() const { return p_.empty(); }
    Path operator/(const char* o) const { return Path(p_ + "/" + o); }
};
}  // namespace asp::fs
namespace geode {
template <class T> class Ref {
    T* p_ = nullptr;
public:
    Ref() = default;
    Ref(T* p) : p_(p) {}
    operator T*() const { return p_; }
    T* operator->() const { return p_; }
    explicit operator bool() const { return p_ != nullptr; }
};
template <class T> class WeakRef {
    T* p_;
public:
    explicit WeakRef(T* p) : p_(p) {}
    Ref<T> lock() const { return Ref<T>(p_); }
};
template <class T> class CCArrayExt {
    std::vector<T> v_;
public:
    explicit CCArrayExt(cocos2d::CCArray*) {}
    typename std::vector<T>::iterator begin() { return v_.begin(); }
    typename std::vector<T>::iterator end() { return v_.end(); }
};
class ZStringView {
    const char* s_;
public:
    ZStringView(const char* s = nullptr) : s_(s ? s : "") {}
    ZStringView(const std::string& s) : s_(s.c_str()) {}
    const char* c_str() const { return s_; }
};
template <class T> struct Result {
    T v;
    bool isOk() const { return true; }
    T unwrap() const { return v; }
};
class Mod {
public:
    static Mod* get() { static Mod m; return &m; }
    template <class T> T getSavedValue(const std::string&, T def = T()) { return def; }
    template <class T> void setSavedValue(const std::string&, T) {}
    template <class T> T getSettingValue(const std::string&) { return T(); }
    asp::fs::Path getSaveDir() { return asp::fs::Path("."); }
};
enum class NotificationIcon { Success, Warning, Error };
struct Notification {
    static Notification* create(ZStringView, NotificationIcon, float = 1.8f) { static Notification n; return &n; }
    void show() {}
};
inline std::string operator""_spr(const char* s, size_t n) { return std::string(s, n); }
inline FLAlertLayer* createQuickPopup(ZStringView, std::string, ZStringView, ZStringView = nullptr, std::function<void(FLAlertLayer*, bool)> = nullptr, bool = true, bool = false) { return nullptr; }

class Popup : public FLAlertLayer {
protected:
    cocos2d::CCNode* m_mainLayer = nullptr;
    cocos2d::CCMenu* m_buttonMenu = nullptr;
    bool init(float, float, ZStringView = "GJ_square01.png") { m_mainLayer = new cocos2d::CCNode(); m_buttonMenu = new cocos2d::CCMenu(); return true; }
    void setTitle(std::string) {}
public:
    virtual void onClose(cocos2d::CCObject*) {}
};

namespace file {
enum class PickMode { OpenFile, SaveFile, OpenFolder };
struct FilePickOptions {
    struct Filter { std::string description; std::unordered_set<std::string> files; };
    std::optional<asp::fs::Path> defaultPath;
    std::vector<Filter> filters;
};
using PickResult = Result<std::optional<asp::fs::Path>>;
struct Futuro { using Salida = PickResult; };
inline Futuro pick(PickMode, FilePickOptions) { return {}; }
}  // namespace file
namespace async {
// como en Geode 6, la devolucion de llamada debe aceptar exactamente lo que entrega el futuro
template <class F> requires std::is_invocable_v<F, file::PickResult>
void spawn(file::Futuro, F&&) {}
}  // namespace async
namespace prelude {}
}  // namespace geode
namespace geode::prelude {
using namespace cocos2d;
using namespace geode;
}  // namespace geode::prelude
using namespace geode::prelude;
