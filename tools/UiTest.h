// Shared by the just plug-ins: edit justAudio/shared/tools/UiTest.h, then run python3 shared/sync.py.
#pragma once
#include "Check.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
namespace justtest
{
inline void snapshot (juce::Component& c, const juce::File& f)
{
    auto img = c.createComponentSnapshot (c.getLocalBounds(), true, 2.0f);
    f.getParentDirectory().createDirectory();
    f.deleteFile();
    juce::FileOutputStream out (f);
    check (img.isValid() && out.openedOk() && juce::PNGImageFormat().writeImageToStream (img, out),
           "Screenshot saved: " + f.getFullPathName());
}
inline void pumpMs (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); }
inline bool waitFor (const std::function<bool()>& ready, int timeoutMs = 2000)
{
    const auto end = juce::Time::getMillisecondCounterHiRes() + timeoutMs;
    for (;;)
    {
        if (ready()) return true;
        if (juce::Time::getMillisecondCounterHiRes() >= end) return false;
        pumpMs (20);
    }
}
inline void checkWaitHelpers()
{
    int calls = 0;
    check (waitFor ([&] { return ++calls == 1; }, 0) && calls == 1,
           "Readiness success is returned without evaluating a consuming predicate twice");
    check (!waitFor ([] { return false; }, 0), "Readiness timeout returns false");
}
template <typename T>
T* findChild (juce::Component& parent, const std::function<bool (T&)>& pred = {})
{
    for (auto* c : parent.getChildren())
        if (auto* t = dynamic_cast<T*> (c); t != nullptr && (!pred || pred (*t))) return t;
    return nullptr;
}
inline juce::Button* findButton (juce::Component& parent, const juce::String& name)
{
    return findChild<juce::Button> (parent, [&] (juce::Button& b) { return b.getName() == name; });
}
} // namespace justtest
