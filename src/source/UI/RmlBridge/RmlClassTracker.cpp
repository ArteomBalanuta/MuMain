#include "stdafx.h"
#include "UI/RmlBridge/RmlClassTracker.h"

#include <RmlUi/Core/ComputedValues.h>
#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>

#include <algorithm>
#include <utility>

namespace UI::RmlBridge
{
namespace
{
const Rml::String kClassBindingPrefix = "data-class-";

// Whether the element and all its ancestors take part in layout.
bool IsDisplayed(Rml::Element* element)
{
    for (; element != nullptr; element = element->GetParentNode())
    {
        if (element->GetComputedValues().display() == Rml::Style::Display::None)
            return false;
    }
    return true;
}
} // namespace

RmlClassTracker::RmlClassTracker(Rml::String className)
    : m_ClassName(std::move(className)), m_BindingAttribute(kClassBindingPrefix + m_ClassName)
{
}

RmlClassTracker::~RmlClassTracker()
{
    if (m_Following)
        Rml::UnregisterPlugin(this);
}

const std::vector<Rml::Element*>& RmlClassTracker::Elements()
{
    if (!m_Following)
        Follow();
    std::erase(m_Elements, nullptr);
    TakeInCreated();
    return m_Elements;
}

Rml::ElementDocument* RmlClassTracker::ShownDocument(Rml::Element* element, Rml::Context* context) const
{
    if (element == nullptr || element->GetContext() != context || !element->IsClassSet(m_ClassName))
        return nullptr;
    Rml::ElementDocument* document = element->GetOwnerDocument();
    if (document == nullptr || !document->IsVisible() || !IsDisplayed(element))
        return nullptr;
    return document;
}

int RmlClassTracker::GetEventClasses()
{
    return EVT_BASIC | EVT_ELEMENT;
}

void RmlClassTracker::OnElementCreate(Rml::Element* element)
{
    m_Created.push_back(element->GetObserverPtr());
}

void RmlClassTracker::OnElementDestroy(Rml::Element* element)
{
    const auto kept = std::find(m_Elements.begin(), m_Elements.end(), element);
    if (kept != m_Elements.end())
        *kept = nullptr;
}

void RmlClassTracker::OnShutdown()
{
    m_Created.clear();
    m_Elements.clear();
    m_Following = false;
}

bool RmlClassTracker::CanCarryClass(Rml::Element* element) const
{
    return element->IsClassSet(m_ClassName) || element->GetAttribute(m_BindingAttribute) != nullptr;
}

void RmlClassTracker::CollectSubtree(Rml::Element* element)
{
    if (CanCarryClass(element))
        m_Elements.push_back(element);
    for (int i = 0; i < element->GetNumChildren(); ++i)
        CollectSubtree(element->GetChild(i));
}

void RmlClassTracker::Follow()
{
    m_Following = true;
    m_Created.clear();
    m_Elements.clear();
    for (int i = 0; i < Rml::GetNumContexts(); ++i)
    {
        Rml::Context* context = Rml::GetContext(i);
        for (int j = 0; j < context->GetNumDocuments(); ++j)
            CollectSubtree(context->GetDocument(j));
    }
    Rml::RegisterPlugin(this);
}

// RmlUi sets the classes of an element made from code after creating it, so it is checked here.
void RmlClassTracker::TakeInCreated()
{
    for (const auto& created : m_Created)
    {
        if (created && CanCarryClass(created.get()))
            m_Elements.push_back(created.get());
    }
    m_Created.clear();
}
} // namespace UI::RmlBridge
