#include "stdafx.h"
#include <doctest.h>
#include "RmlLayoutFixture.h"
#include "UI/RmlBridge/RmlClassTracker.h"
#include "UI/RmlBridge/RmlMarquee.h"
#include "UI/RmlBridge/RmlNativeTextFit.h"
#include "UI/RmlBridge/RmlTheme.h"

#include <RmlUi/Core/ComputedValues.h>
#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementText.h>
#include <RmlUi/Core/FontEngineInterface.h>
#include <RmlUi/Core/TextShapingContext.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

namespace
{
class TextFitFixture : public UI::Tests::RmlLayoutFixture
{
public:
    TextFitFixture() : m_WorkingDirectory(std::filesystem::current_path()), m_Theme(UI::RmlBridge::GetActiveThemeName())
    {
        std::filesystem::current_path(MU_BIN_DIR);
        Configure({1280, 720}, 100);
    }

    ~TextFitFixture()
    {
        UI::RmlBridge::SetActiveThemeName(m_Theme);
        std::filesystem::current_path(m_WorkingDirectory);
    }

    Rml::ElementDocument* LoadText(const char* theme, const char* className, const char* family, const char* value)
    {
        return LoadTextWith(theme, std::string("class=\"") + className + "\"", "", family, value);
    }

    // The #fit span with `spanAttributes` in a 150px box, under a body with `bodyAttributes`.
    Rml::ElementDocument* LoadTextWith(const char* theme, const std::string& spanAttributes,
                                       const std::string& bodyAttributes, const char* family, const char* value)
    {
        UI::RmlBridge::SetActiveThemeName(theme);
        const std::string markup =
            std::string("<rml><head><link type=\"text/rcss\" href=\"Data/Interface/RmlUi/themes/") + theme +
            "/base.rcss\"/><style>body { margin: 0; } #box { display: block; width: 150px; font-size: 40px; "
            "font-family: '" +
            family +
            "'; } .text-fit, .native-fit { display: block; white-space: nowrap; }</style></head><body " +
            bodyAttributes + "><div id=\"box\"><span id=\"fit\" " + spanAttributes + ">" + value +
            "</span></div></body></rml>";
        auto* document = LoadMarkup(markup);
        REQUIRE(document->GetElementById("box")->GetOffsetWidth() == doctest::Approx(150.f));
        return document;
    }

private:
    std::filesystem::path m_WorkingDirectory;
    std::string m_Theme;
};

float FontSize(Rml::ElementDocument* document)
{
    return document->GetElementById("fit")->GetComputedValues().font_size();
}

const char* const kLongText = "AnExceptionallyLongMapName";
const std::string kLongLabel = "An exceptionally long marquee label";

Rml::String ShownText(Rml::Element* element)
{
    const auto* text = rmlui_dynamic_cast<Rml::ElementText*>(element->GetFirstChild());
    REQUIRE(text != nullptr);
    return text->GetText();
}

bool EndsWithEllipsis(const Rml::String& text)
{
    return text.size() > 2 && text.compare(text.size() - 2, 2, "..") == 0;
}

// Labels 60px wide, away from the pointer at the window's origin.
std::string MarqueeMarkup(const std::string& body)
{
    return "<rml><head><style>body { margin: 0; } .label { display: block; white-space: nowrap; overflow: hidden; "
           "width: 60px; margin: 200px 0 0 200px; font-family: 'Liberation Sans'; font-size: 16px; }</style>"
           "</head><body>" +
           body + "</body></rml>";
}

std::string Label(const char* id, const char* className)
{
    return std::string("<span id=\"") + id + "\" class=\"" + className + "\">" + kLongLabel + "</span>";
}

float TextWidth(Rml::Element* element)
{
    const auto& values = element->GetComputedValues();
    REQUIRE(values.font_face_handle() != 0);
    const auto* text = rmlui_dynamic_cast<Rml::ElementText*>(element->GetFirstChild());
    REQUIRE(text != nullptr);
    const Rml::TextShapingContext shaping{values.language(), values.direction(), values.font_kerning(),
                                          values.letter_spacing()};
    return static_cast<float>(
        Rml::GetFontEngineInterface()->GetStringWidth(values.font_face_handle(), text->GetText(), shaping));
}
} // namespace

TEST_CASE("text-fit shrinks by font size in both themes and legacy native-fit stays gated [ui][text-fit]")
{
    TextFitFixture fixture;
    for (const char* theme : {"legacy", "modern"})
    {
        CAPTURE(theme);
        auto* document = fixture.LoadText(theme, "text-fit", "Liberation Sans", "AnExceptionallyLongMapName");
        const float originalSize = FontSize(document);
        UI::RmlBridge::FitNativeTextToBoxes(fixture.context);
        const float fittedSize = FontSize(document);
        CHECK(fittedSize < originalSize);
        CHECK(fittedSize > 0.f);
        CHECK(TextWidth(document->GetElementById("fit")) <=
              document->GetElementById("fit")->GetBox().GetSize(Rml::BoxArea::Content).x + 1.f);
        CHECK(document->GetElementById("fit")->GetLocalProperty(Rml::PropertyId::Transform) == nullptr);

        document = fixture.LoadText(theme, "text-fit", "Liberation Sans", "A");
        UI::RmlBridge::FitNativeTextToBoxes(fixture.context);
        CHECK(FontSize(document) == doctest::Approx(40.f));
        CHECK(document->GetElementById("fit")->GetLocalProperty(Rml::PropertyId::FontSize) == nullptr);
    }

    auto* document = fixture.LoadText("modern", "native-fit", "Liberation Sans", "AnExceptionallyLongMapName");
    CHECK_FALSE(UI::RmlBridge::ThemeUsesNativeTextSize());
    const float originalSize = FontSize(document);
    UI::RmlBridge::FitNativeTextToBoxes(fixture.context);
    CHECK(FontSize(document) == doctest::Approx(originalSize));
}

TEST_CASE("text-fit invalidates on typography changes and restores parent size for short text [ui][text-fit]")
{
    TextFitFixture fixture;
    auto* document = fixture.LoadText("modern", "text-fit", "Liberation Sans", "MMMMMMMMMMMMMMMMMMMM");
    auto* fit = document->GetElementById("fit");
    UI::RmlBridge::FitNativeTextToBoxes(fixture.context);
    const float originalFit = FontSize(document);
    REQUIRE(originalFit < 40.f);

    REQUIRE(fit->SetProperty("letter-spacing", "4px"));
    fixture.Refresh();
    UI::RmlBridge::FitNativeTextToBoxes(fixture.context);
    CHECK(FontSize(document) < originalFit);

    REQUIRE(document->GetElementById("box")->SetProperty("font-family", "'DejaVu Sans'"));
    fixture.Refresh();
    UI::RmlBridge::FitNativeTextToBoxes(fixture.context);
    CHECK(FontSize(document) < 40.f);
    CHECK(fit->GetComputedValues().font_family() == "dejavu sans");

    auto* text = rmlui_dynamic_cast<Rml::ElementText*>(fit->GetFirstChild());
    REQUIRE(text != nullptr);
    text->SetText("A");
    fixture.Refresh();
    UI::RmlBridge::FitNativeTextToBoxes(fixture.context);
    CHECK(FontSize(document) == doctest::Approx(40.f));
    CHECK(fit->GetLocalProperty(Rml::PropertyId::FontSize) == nullptr);
}

TEST_CASE("text-fit resolves relative letter spacing at the fitted size without frame feedback [ui][text-fit]")
{
    TextFitFixture fixture;
    for (const char* spacing : {"0.1em", "calc(0.1em + 2px)", "6.5px"})
    {
        CAPTURE(std::string(spacing));
        auto* document = fixture.LoadText("modern", "text-fit", "Liberation Sans", "MMMMMMMMMMMMMMMMMMMM");
        auto* fit = document->GetElementById("fit");
        REQUIRE(fit->SetProperty("letter-spacing", spacing));
        fixture.Refresh();
        UI::RmlBridge::FitNativeTextToBoxes(fixture.context);
        const float fittedSize = FontSize(document);
        REQUIRE(fittedSize < 40.f);
        for (int frame = 0; frame < 8; ++frame)
        {
            CAPTURE(frame);
            fixture.Refresh();
            UI::RmlBridge::FitNativeTextToBoxes(fixture.context);
            CHECK(FontSize(document) == doctest::Approx(fittedSize));
            CHECK(TextWidth(fit) <= fit->GetBox().GetSize(Rml::BoxArea::Content).x + 1.f);
        }
    }
}

TEST_CASE("text-fit measures collapsed spaces and nested inline text as RmlUi lays them out [ui][text-fit]")
{
    TextFitFixture fixture;
    const auto fittedSize = [&fixture](const char* value)
    {
        auto* document = fixture.LoadText("modern", "text-fit", "Liberation Sans", value);
        UI::RmlBridge::FitNativeTextToBoxes(fixture.context);
        return FontSize(document);
    };

    const float plain = fittedSize("MMMMMMMMMM MMMMMMMMMM");
    REQUIRE(plain < 40.f);
    CHECK(fittedSize("  MMMMMMMMMM     MMMMMMMMMM  ") == doctest::Approx(plain));
    CHECK(fittedSize("MMMMMMMMMM <span>MMMMMMMMMM</span>") == doctest::Approx(plain));
}

TEST_CASE("text-fit fits an element created after the first pass [ui][text-fit]")
{
    TextFitFixture fixture;
    auto* document = fixture.LoadText("modern", "text-fit", "Liberation Sans", "A");
    UI::RmlBridge::FitNativeTextToBoxes(fixture.context);

    Rml::ElementPtr added = document->CreateElement("span");
    added->SetId("added");
    added->SetClass("text-fit", true);
    added->AppendChild(document->CreateTextNode("AnExceptionallyLongMapName"));
    Rml::Element* addedElement = document->GetElementById("box")->AppendChild(std::move(added));
    fixture.Refresh();
    UI::RmlBridge::FitNativeTextToBoxes(fixture.context);

    CHECK(addedElement->GetComputedValues().font_size() < 40.f);
    CHECK(TextWidth(addedElement) <= addedElement->GetBox().GetSize(Rml::BoxArea::Content).x + 1.f);
}

TEST_CASE("native-fit fits only followed elements, not every element of the document [ui][text-fit]")
{
    TextFitFixture fixture;
    auto* document = fixture.LoadText("legacy", "native-fit", "Liberation Sans", kLongText);
    REQUIRE(UI::RmlBridge::ThemeUsesNativeTextSize());
    UI::RmlBridge::FitNativeTextToBoxes(fixture.context);
    CHECK(FontSize(document) < 40.f);

    // Seen by the pass without the class, then given it from code: not followed, so not visited.
    Rml::ElementPtr added = document->CreateElement("span");
    added->AppendChild(document->CreateTextNode(kLongText));
    Rml::Element* unfollowed = document->GetElementById("box")->AppendChild(std::move(added));
    fixture.Refresh();
    UI::RmlBridge::FitNativeTextToBoxes(fixture.context);
    unfollowed->SetClass("native-fit", true);
    fixture.Refresh();
    UI::RmlBridge::FitNativeTextToBoxes(fixture.context);
    CHECK(unfollowed->GetComputedValues().font_size() == doctest::Approx(40.f));
    CHECK(unfollowed->GetLocalProperty(Rml::PropertyId::FontSize) == nullptr);
}

TEST_CASE("native-fit follows a data-class binding that sets the class after the first frame [ui][text-fit]")
{
    TextFitFixture fixture;
    bool fitted = false;
    Rml::DataModelConstructor constructor = fixture.context->CreateDataModel("fit_model");
    REQUIRE(constructor);
    REQUIRE(constructor.Bind("fitted", &fitted));
    Rml::DataModelHandle model = constructor.GetModelHandle();

    auto* document = fixture.LoadTextWith("legacy", "data-class-native-fit=\"fitted\"",
                                          "data-model=\"fit_model\"", "Liberation Sans", kLongText);
    UI::RmlBridge::FitNativeTextToBoxes(fixture.context);
    REQUIRE_FALSE(document->GetElementById("fit")->IsClassSet("native-fit"));
    CHECK(FontSize(document) == doctest::Approx(40.f));

    fitted = true;
    model.DirtyVariable("fitted");
    fixture.Refresh();
    REQUIRE(document->GetElementById("fit")->IsClassSet("native-fit"));
    UI::RmlBridge::FitNativeTextToBoxes(fixture.context);
    CHECK(FontSize(document) < 40.f);
}

TEST_CASE("marquees update only followed, shown elements [ui][marquee]")
{
    TextFitFixture fixture;
    auto* document = fixture.LoadMarkup(MarqueeMarkup(Label("shown", "label marquee") +
                                                      Label("unfollowed", "label") + "<div style=\"display: none;\">" +
                                                      Label("undisplayed", "label marquee") + "</div>"));
    auto* hidden = fixture.LoadMarkup(MarqueeMarkup(Label("hidden", "label marquee")));
    hidden->Hide();
    fixture.Refresh();
    UI::RmlBridge::UpdateMarquees(fixture.context);

    CHECK(EndsWithEllipsis(ShownText(document->GetElementById("shown"))));
    CHECK(ShownText(document->GetElementById("undisplayed")) == kLongLabel);
    CHECK(ShownText(hidden->GetElementById("hidden")) == kLongLabel);

    // Seen by the pass without the class, then given it from code: not followed, so not visited.
    Rml::Element* unfollowed = document->GetElementById("unfollowed");
    unfollowed->SetClass("marquee", true);
    fixture.Refresh();
    UI::RmlBridge::UpdateMarquees(fixture.context);
    CHECK(ShownText(unfollowed) == kLongLabel);

    hidden->Show();
    fixture.Refresh();
    UI::RmlBridge::UpdateMarquees(fixture.context);
    CHECK(EndsWithEllipsis(ShownText(hidden->GetElementById("hidden"))));
}

TEST_CASE("class tracker keeps the elements that can carry its class and hands them out without a copy [ui][text-fit]")
{
    TextFitFixture fixture;
    std::string body = "<p id=\"classed\" class=\"probe\">a</p><p id=\"bound\" data-class-probe=\"on\">b</p>"
                       "<p class=\"other\">c</p>";
    constexpr int kPlainElements = 50;
    for (int i = 0; i < kPlainElements; ++i)
        body += "<p>d</p>";
    auto* document = fixture.LoadMarkup("<rml><head></head><body>" + body + "</body></rml>");
    UI::RmlBridge::RmlClassTracker tracker("probe");

    const std::vector<Rml::Element*>& elements = tracker.Elements();
    CHECK(elements.size() == 2);
    CHECK(std::find(elements.begin(), elements.end(), document->GetElementById("classed")) != elements.end());
    CHECK(std::find(elements.begin(), elements.end(), document->GetElementById("bound")) != elements.end());
    const auto* storage = elements.data();
    CHECK(&tracker.Elements() == &elements);
    CHECK(tracker.Elements().data() == storage);

    Rml::Element* classed = document->GetElementById("classed");
    classed->GetParentNode()->RemoveChild(classed);
    CHECK(tracker.Elements().size() == 1);

    Rml::ElementPtr added = document->CreateElement("p");
    added->SetClass("probe", true);
    Rml::Element* addedElement = document->AppendChild(std::move(added));
    CHECK(tracker.Elements().size() == 2);
    CHECK(tracker.Elements().back() == addedElement);
}
