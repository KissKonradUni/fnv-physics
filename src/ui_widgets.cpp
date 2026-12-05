#include "src/ui_widgets.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>

namespace phys::ui {
namespace {

// Sizes in units of the current font size (em), so they follow the UI scale.
constexpr float kRowLabelEm = 9.5f;        // width of the label column in rows
constexpr float kTooltipWrapEm = 28.0f;
constexpr float kHeadingScale = 1.35f;     // page titles
constexpr float kSectionScale = 1.0f;      // section titles (heading font, text size)
constexpr float kToggleHeightShare = 0.78f;  // of the frame height
constexpr float kToggleWidthRatio = 1.8f;    // of its height
constexpr float kSegmentPaddingEm = 0.75f;
constexpr float kNavHeightShare = 1.45f;     // of the frame height
constexpr float kNavBarWidthEm = 0.2f;
constexpr float kDotEm = 0.28f;
constexpr float kNavIndentEm = 0.8f, kNavIconEm = 1.6f;  // sidebar text inset, icon column
constexpr float kKnobInset = 2.0f;           // pixels between the toggle's knob and track
constexpr int kMaxSegments = 8;
constexpr double kConfirmSeconds = 3.0;    // an armed confirm button disarms after this
constexpr float kFastRate = 22.0f, kSlowRate = 12.0f;  // animation rates, per second
constexpr float kNavBarMinShare = 0.05f;   // a fading accent bar shorter than this is not drawn

ImFont* g_heading = nullptr;
bool g_icons = false;

float Em() { return ImGui::GetFontSize(); }

}  // namespace

ImVec4 Mix(const ImVec4& a, const ImVec4& b, float t) {
  return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t,
          a.w + (b.w - a.w) * t};
}

ImU32 Colour(const ImVec4& colour, float alpha) {
  return ImGui::GetColorU32(ImVec4(colour.x, colour.y, colour.z, colour.w * alpha));
}

void SetFonts(ImFont* heading, bool icons) {
  g_heading = heading;
  g_icons = icons;
}

bool IconsLoaded() { return g_icons; }

std::string Label(const char* icon, const char* text) {
  if (!g_icons || !icon) return text;
  return std::string(icon) + "  " + text;
}

float Approach(ImGuiID id, float target, float rate) {
  ImGuiStorage* storage = ImGui::GetStateStorage();
  float* value = storage->GetFloatRef(id, target);
  const float dt = ImGui::GetIO().DeltaTime;
  *value += (target - *value) * (1.0f - std::exp(-rate * dt));
  if (std::fabs(target - *value) < 1e-3f) *value = target;
  return *value;
}

// --- Text ------------------------------------------------------------------------------------

void Heading(const char* icon, const char* text) {
  ImGui::PushFont(g_heading, ImGui::GetStyle().FontSizeBase * kHeadingScale);
  if (g_icons && icon) {
    ImGui::TextColored(kAccent, "%s", icon);
    ImGui::SameLine();
  }
  ImGui::TextUnformatted(text);
  ImGui::PopFont();
  ImGui::Spacing();
}

float HeadingLineHeight() {
  ImGui::PushFont(g_heading, ImGui::GetStyle().FontSizeBase * kHeadingScale);
  const float height = ImGui::GetTextLineHeight();
  ImGui::PopFont();
  return height;
}

void Section(const char* text) {
  ImGui::Spacing();
  ImGui::PushFont(g_heading, ImGui::GetStyle().FontSizeBase * kSectionScale);
  ImGui::PushStyleColor(ImGuiCol_Text, kTextDim);
  ImGui::SeparatorText(text);
  ImGui::PopStyleColor();
  ImGui::PopFont();
}

void Hint(const char* text) {
  ImGui::PushStyleColor(ImGuiCol_Text, kTextDim);
  ImGui::TextWrapped("%s", text);
  ImGui::PopStyleColor();
}

void HelpTooltip(const char* text) {
  if (!text || !ImGui::BeginItemTooltip()) return;
  ImGui::PushTextWrapPos(Em() * kTooltipWrapEm);
  ImGui::TextUnformatted(text);
  ImGui::PopTextWrapPos();
  ImGui::EndTooltip();
}

// --- Rows ------------------------------------------------------------------------------------

void RowLabel(const char* label, const char* help) {
  ImGui::AlignTextToFramePadding();
  // only the visible part of "Label##id"
  const char* end = ImGui::FindRenderedTextEnd(label);
  ImGui::TextUnformatted(label, end);
  HelpTooltip(help);
  ImGui::SameLine(Em() * kRowLabelEm);
  ImGui::SetNextItemWidth(-FLT_MIN);
}

namespace {
// "##label" for the widget: the row draws the visible label itself.
struct HiddenLabel {
  char text[96];
  explicit HiddenLabel(const char* label) { std::snprintf(text, sizeof text, "##%s", label); }
};
}  // namespace

bool SliderRow(const char* label, float* value, float min, float max, const char* format,
               const char* help) {
  RowLabel(label, help);
  const bool changed = ImGui::SliderFloat(HiddenLabel(label).text, value, min, max, format);
  HelpTooltip(help);
  return changed;
}

bool SliderIntRow(const char* label, int* value, int min, int max, const char* help) {
  RowLabel(label, help);
  const bool changed = ImGui::SliderInt(HiddenLabel(label).text, value, min, max);
  HelpTooltip(help);
  return changed;
}

bool Drag3Row(const char* label, float* values, float speed, float min, float max,
              const char* format, const char* help) {
  RowLabel(label, help);
  const bool changed = ImGui::DragFloat3(HiddenLabel(label).text, values, speed, min, max, format);
  HelpTooltip(help);
  return changed;
}

bool ToggleRow(const char* label, bool* value, const char* help) {
  RowLabel(label, help);
  const bool changed = Toggle(HiddenLabel(label).text, value);
  HelpTooltip(help);
  return changed;
}

// --- Controls --------------------------------------------------------------------------------

bool Toggle(const char* label, bool* value) {
  const float height = ImGui::GetFrameHeight() * kToggleHeightShare;
  const float width = height * kToggleWidthRatio;
  const char* labelEnd = ImGui::FindRenderedTextEnd(label);
  const float textWidth = labelEnd > label ? ImGui::CalcTextSize(label, labelEnd).x : 0.0f;
  const ImGuiStyle& style = ImGui::GetStyle();
  const ImVec2 start = ImGui::GetCursorScreenPos();
  const float frame = ImGui::GetFrameHeight();
  const float total = width + (textWidth > 0 ? style.ItemInnerSpacing.x + textWidth : 0.0f);
  const bool pressed = ImGui::InvisibleButton(label, ImVec2(total, frame));
  if (pressed) *value = !*value;
  const ImGuiID id = ImGui::GetItemID();
  const bool hovered = ImGui::IsItemHovered();
  const float on = Approach(id, *value ? 1.0f : 0.0f, kFastRate);

  ImDrawList* list = ImGui::GetWindowDrawList();
  const ImVec2 trackMin(start.x, start.y + (frame - height) * 0.5f);
  const ImVec2 trackMax(trackMin.x + width, trackMin.y + height);
  ImVec4 track = Mix(kFrame, kAccentDim, on);
  if (hovered) track = Mix(track, kAccent, 0.15f);
  list->AddRectFilled(trackMin, trackMax, Colour(track), height * 0.5f);
  const float radius = height * 0.5f - kKnobInset;
  const float knobX = trackMin.x + height * 0.5f + (width - height) * on;
  list->AddCircleFilled(ImVec2(knobX, trackMin.y + height * 0.5f), radius,
                        Colour(Mix(kTextDim, kText, on)));
  if (textWidth > 0)
    list->AddText(ImVec2(trackMax.x + style.ItemInnerSpacing.x,
                         start.y + style.FramePadding.y),
                  Colour(kText), label, labelEnd);
  return pressed;
}

bool Segmented(const char* id, int* current, int count, const char* const* labels,
               const char* const* icons, const char* const* tooltips) {
  ImGui::PushID(id);
  const ImGuiStyle& style = ImGui::GetStyle();
  const float frame = ImGui::GetFrameHeight();
  const float padding = Em() * kSegmentPaddingEm;
  std::string texts[kMaxSegments];
  const int segments = std::min(count, kMaxSegments);
  float widths[kMaxSegments] = {}, total = 0;
  for (int i = 0; i < segments; ++i) {
    texts[i] = Label(icons ? icons[i] : nullptr, labels[i]);
    widths[i] = ImGui::CalcTextSize(texts[i].c_str()).x + padding * 2;
    total += widths[i];
  }
  const ImVec2 start = ImGui::GetCursorScreenPos();
  ImDrawList* list = ImGui::GetWindowDrawList();
  list->AddRectFilled(start, ImVec2(start.x + total, start.y + frame), Colour(kFrame),
                      style.FrameRounding);
  // the pill slides to the selected segment
  float selectedX = 0;
  for (int i = 0; i < *current && i < segments; ++i) selectedX += widths[i];
  const int selected = std::clamp(*current, 0, segments - 1);
  const float pillX = Approach(ImGui::GetID("pillx"), selectedX, kFastRate);
  const float pillW = Approach(ImGui::GetID("pillw"), widths[selected], kFastRate);
  list->AddRectFilled(ImVec2(start.x + pillX, start.y), ImVec2(start.x + pillX + pillW, start.y + frame),
                      Colour(kAccent), style.FrameRounding);
  bool changed = false;
  float x = start.x;
  for (int i = 0; i < segments; ++i) {
    ImGui::SetCursorScreenPos(ImVec2(x, start.y));
    ImGui::PushID(i);
    if (ImGui::InvisibleButton("segment", ImVec2(widths[i], frame)) && *current != i) {
      *current = i;
      changed = true;
    }
    const bool hovered = ImGui::IsItemHovered();
    if (tooltips && tooltips[i]) HelpTooltip(tooltips[i]);
    ImGui::PopID();
    const ImVec4 text = i == *current ? kOnAccent : hovered ? kText : kTextDim;
    list->AddText(ImVec2(x + padding, start.y + style.FramePadding.y), Colour(text),
                  texts[i].c_str());
    x += widths[i];
  }
  ImGui::SetCursorScreenPos(start);
  ImGui::Dummy(ImVec2(total, frame));
  ImGui::PopID();
  return changed;
}

bool IconButton(const char* icon, const char* fallback, const char* tooltip, bool flat) {
  bool pressed;
  if (g_icons) {
    if (flat) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
    const float side = ImGui::GetFrameHeight();
    char label[48];
    std::snprintf(label, sizeof label, "%s##%s", icon, fallback);
    // The glyph is one em square. With the theme's wider horizontal padding the label area was
    // narrower than the glyph, and ImGui then pins the label left instead of centring it: every
    // icon sat about 5 px right of the button's middle (owner). Square padding fits it exactly.
    const float padding = ImGui::GetStyle().FramePadding.y;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(padding, padding));
    pressed = ImGui::Button(label, ImVec2(side, side));
    ImGui::PopStyleVar();
    if (flat) ImGui::PopStyleColor();
  } else {
    pressed = ImGui::Button(fallback);
  }
  HelpTooltip(tooltip);
  return pressed;
}

bool ConfirmButton(const char* icon, const char* label, const char* tooltip) {
  ImGui::PushID(label);
  ImGuiStorage* storage = ImGui::GetStateStorage();
  const ImGuiID armedId = ImGui::GetID("armed");
  const double now = ImGui::GetTime();
  // the time it was armed, as float seconds since start (0: not armed)
  float* armedAt = storage->GetFloatRef(armedId, 0.0f);
  const bool armed = *armedAt > 0 && now - *armedAt < kConfirmSeconds;
  if (!armed) *armedAt = 0;
  bool confirmed = false;
  if (armed) {
    ImGui::PushStyleColor(ImGuiCol_Button, Mix(kFrame, kBad, 0.55f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Mix(kFrame, kBad, 0.75f));
    if (ImGui::Button(Label(icon, "Really?").c_str())) {
      confirmed = true;
      *armedAt = 0;
    }
    ImGui::PopStyleColor(2);
    HelpTooltip("Press again to confirm.");
  } else {
    if (ImGui::Button(Label(icon, label).c_str())) *armedAt = std::max(float(now), FLT_MIN);
    HelpTooltip(tooltip);
  }
  ImGui::PopID();
  return confirmed;
}

bool NavItem(const char* icon, const char* label, bool selected) {
  const float height = ImGui::GetFrameHeight() * kNavHeightShare;
  const ImVec2 start = ImGui::GetCursorScreenPos();
  const float width = ImGui::GetContentRegionAvail().x;
  const bool pressed = ImGui::InvisibleButton(label, ImVec2(width, height));
  const ImGuiID id = ImGui::GetItemID();
  const float hover = Approach(id, ImGui::IsItemHovered() ? 1.0f : 0.0f, kFastRate);
  const float active = Approach(ImHashStr("active", 0, id), selected ? 1.0f : 0.0f, kSlowRate);
  ImDrawList* list = ImGui::GetWindowDrawList();
  const ImVec2 end(start.x + width, start.y + height);
  const float rounding = ImGui::GetStyle().FrameRounding;
  ImVec4 background = Mix(ImVec4(1, 1, 1, 0), ImVec4(1, 1, 1, 0.05f), hover);
  background = Mix(background, ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.16f), active);
  list->AddRectFilled(start, end, Colour(background), rounding);
  if (active > kNavBarMinShare) {
    const float bar = Em() * kNavBarWidthEm;
    const float inset = height * (1.0f - active) * 0.5f;
    list->AddRectFilled(ImVec2(start.x, start.y + inset), ImVec2(start.x + bar, end.y - inset),
                        Colour(kAccent), bar);
  }
  const float textY = start.y + (height - Em()) * 0.5f;
  float x = start.x + Em() * kNavIndentEm;
  if (g_icons && icon) {
    list->AddText(ImVec2(x, textY), Colour(Mix(kTextDim, kAccent, active)), icon);
    x += Em() * kNavIconEm;
  }
  list->AddText(ImVec2(x, textY), Colour(Mix(Mix(kTextDim, kText, hover), kText, active)), label);
  return pressed;
}

void SidebarNote(const char* icon, const char* text) {
  const ImVec2 start = ImGui::GetCursorScreenPos();
  const float height = ImGui::GetFrameHeight();
  ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, height));
  ImDrawList* list = ImGui::GetWindowDrawList();
  const float textY = start.y + (height - Em()) * 0.5f;
  float x = start.x + Em() * kNavIndentEm;
  if (g_icons && icon) {
    list->AddText(ImVec2(x, textY), Colour(kTextDim), icon);
    x += Em() * kNavIconEm;
  }
  list->AddText(ImVec2(x, textY), Colour(kTextDim), text);
}

void StatusDot(const ImVec4& colour, const char* text) {
  const ImVec2 start = ImGui::GetCursorScreenPos();
  const float frame = ImGui::GetFrameHeight();
  const float radius = Em() * kDotEm;
  ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(start.x + radius, start.y + frame * 0.5f),
                                              radius, Colour(colour));
  ImGui::Dummy(ImVec2(radius * 2, frame));
  ImGui::SameLine();
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(Mix(colour, kText, 0.35f), "%s", text);
}

bool BeginCard(const char* id, float height, float width) {
  ImGui::PushStyleColor(ImGuiCol_ChildBg, kCard);
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, ImGui::GetStyle().FrameRounding * 1.4f);
  const ImGuiChildFlags flags =
      ImGuiChildFlags_AlwaysUseWindowPadding | (height <= 0 ? ImGuiChildFlags_AutoResizeY : 0);
  const bool open = ImGui::BeginChild(id, ImVec2(width, height), flags);
  return open;
}

void EndCard() {
  ImGui::EndChild();
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();
}

}  // namespace phys::ui
