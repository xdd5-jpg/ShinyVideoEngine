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
#include <vector>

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
class CCArray : public CCObject {};
class CCDirector { public: static CCDirector* get() { static CCDirector d; return &d; } CCSize getWinSize() { return {480.f, 320.f}; } };
}  // namespace cocos2d

class ButtonSprite : public cocos2d::CCNode {
public:
    static ButtonSprite* create(const char*) { return new ButtonSprite(); }
    void setString(const char*) {}
};
class GameObject : public cocos2d::CCNode {};
class LevelEditorLayer : public cocos2d::CCNode {
public:
    cocos2d::CCArray* createObjectsFromString(const std::string&, bool, bool) { return nullptr; }
    void removeObject(GameObject*, bool) {}
};
class FLAlertLayer : public cocos2d::CCNode {
public:
    static FLAlertLayer* create(const char*, const char*, const char*) { return new FLAlertLayer(); }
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
    std::filesystem::path getSaveDir() { return "."; }
};
enum class NotificationIcon { Success };
struct Notification {
    static Notification* create(const std::string&, NotificationIcon, float = 1.f) { static Notification n; return &n; }
    void show() {}
};
inline std::string operator""_spr(const char* s, size_t n) { return std::string(s, n); }
inline FLAlertLayer* createQuickPopup(const char*, const std::string&, const char*, const char*, std::function<void(FLAlertLayer*, bool)>, bool = true) { return nullptr; }

class Popup : public FLAlertLayer {
protected:
    cocos2d::CCNode* m_mainLayer = nullptr;
    cocos2d::CCMenu* m_buttonMenu = nullptr;
    bool init(float, float) { m_mainLayer = new cocos2d::CCNode(); m_buttonMenu = new cocos2d::CCMenu(); return true; }
    void setTitle(const char*) {}
};

namespace file {
enum class PickMode { OpenFile };
struct Filter { std::string description; std::set<std::string> files; };
struct FilePickOptions { std::vector<Filter> filters; };
struct Futuro {};
inline Futuro pick(PickMode, FilePickOptions) { return {}; }
}  // namespace file
namespace async {
template <class F> void spawn(file::Futuro, F&&) {}
}  // namespace async
namespace prelude {}
}  // namespace geode
namespace geode::prelude {
using namespace cocos2d;
using namespace geode;
}  // namespace geode::prelude
using namespace geode::prelude;
