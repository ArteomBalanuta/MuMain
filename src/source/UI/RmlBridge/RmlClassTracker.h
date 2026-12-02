#pragma once

#include <RmlUi/Core/Plugin.h>
#include <RmlUi/Core/Types.h>

#include <vector>

namespace Rml
{
class Context;
class Element;
class ElementDocument;
} // namespace Rml

namespace UI::RmlBridge
{
// Keeps the elements that can carry one class, so a per-frame pass visits them and not every
// element of every document. An element is kept when it has the class or a `data-class-<name>`
// binding that sets it, so the pass still checks the class. RmlUi reports element creation but not
// class changes: a new element is checked at the next Elements() call, and a class set from code
// later than that is not seen.
class RmlClassTracker final : public Rml::Plugin
{
public:
    explicit RmlClassTracker(Rml::String className);
    ~RmlClassTracker() override;

    RmlClassTracker(const RmlClassTracker&) = delete;
    RmlClassTracker& operator=(const RmlClassTracker&) = delete;

    // The kept elements, without a copy. Call once a frame: it takes in the elements created since
    // the previous call. The first call after Rml::Initialise() walks the existing documents once
    // and starts following element creation. An element destroyed while the caller walks the list
    // leaves a null entry.
    const std::vector<Rml::Element*>& Elements();
    // The document of `element` when it carries the class and is drawn in `context`: its document is
    // visible and neither it nor an ancestor has display: none. Null otherwise, also for a null entry.
    Rml::ElementDocument* ShownDocument(Rml::Element* element, Rml::Context* context) const;

    int GetEventClasses() override;
    void OnElementCreate(Rml::Element* element) override;
    void OnElementDestroy(Rml::Element* element) override;
    void OnShutdown() override;

private:
    bool CanCarryClass(Rml::Element* element) const;
    void CollectSubtree(Rml::Element* element);
    void Follow();
    void TakeInCreated();

    Rml::String m_ClassName;
    Rml::String m_BindingAttribute;
    std::vector<Rml::ObserverPtr<Rml::Element>> m_Created;
    std::vector<Rml::Element*> m_Elements;
    bool m_Following = false;
};
} // namespace UI::RmlBridge
