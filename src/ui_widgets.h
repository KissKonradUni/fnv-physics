// The menu's look (DESIGN.md §7): palette, fonts, and the widgets the pages are built from.
// Plain ImGui underneath; animations keep their state in ImGui's per-window storage, so they
// need no bookkeeping of their own.
#pragma once
#include <imgui.h>

#include <string>

namespace phys::ui {

// Palette: dark neutral panels, one warm accent (the amber of the game's HUD).
inline constexpr ImVec4 kAccent{1.00f, 0.71f, 0.26f, 1.00f};
inline constexpr ImVec4 kAccentDim{0.62f, 0.42f, 0.14f, 1.00f};
inline constexpr ImVec4 kOnAccent{0.10f, 0.08f, 0.05f, 1.00f};  // text on the accent
inline constexpr ImVec4 kText{0.92f, 0.90f, 0.86f, 1.00f};
inline constexpr ImVec4 kTextDim{0.58f, 0.56f, 0.52f, 1.00f};
inline constexpr ImVec4 kGood{0.47f, 0.80f, 0.42f, 1.00f};
inline constexpr ImVec4 kBad{0.90f, 0.38f, 0.32f, 1.00f};
inline constexpr ImVec4 kPanel{0.085f, 0.085f, 0.095f, 0.96f};
inline constexpr ImVec4 kSidebar{0.065f, 0.065f, 0.072f, 1.00f};
inline constexpr ImVec4 kCard{0.115f, 0.115f, 0.125f, 1.00f};
inline constexpr ImVec4 kFrame{0.17f, 0.17f, 0.18f, 1.00f};

ImVec4 Mix(const ImVec4& a, const ImVec4& b, float t);
ImU32 Colour(const ImVec4& colour, float alpha = 1.0f);

// Fonts from src/overlay.cpp: the heading font (null: the text font), and whether the icon
// font was merged into the fonts. Without icons, labels drop their icon.
void SetFonts(ImFont* heading, bool icons);
bool IconsLoaded();

// "<icon>  text", or just the text when there are no icons.
std::string Label(const char* icon, const char* text);

// Moves a stored value towards `target` (exponential, `rate` per second) and returns it.
float Approach(ImGuiID id, float target, float rate = 16.0f);

// --- Text ------------------------------------------------------------------------------------

void Heading(const char* icon, const char* text);  // a page title
float HeadingLineHeight();                         // the height of a Heading's line
void Section(const char* text);                    // a titled divider inside a page
void Hint(const char* text);                       // dim wrapped text
void HelpTooltip(const char* text);                // on the last item, wrapped

// --- Rows: label on the left, the widget filling the rest -----------------------------------

void RowLabel(const char* label, const char* help = nullptr);
bool SliderRow(const char* label, float* value, float min, float max, const char* format,
               const char* help = nullptr);
bool SliderIntRow(const char* label, int* value, int min, int max, const char* help = nullptr);
bool Drag3Row(const char* label, float* values, float speed, float min, float max,
              const char* format, const char* help = nullptr);
bool ToggleRow(const char* label, bool* value, const char* help = nullptr);

// --- Controls --------------------------------------------------------------------------------

// An animated on/off switch with its label to the right; true when flipped.
bool Toggle(const char* label, bool* value);

// A row of segments, one selected (animated pill). `icons` and `tooltips` may be null.
bool Segmented(const char* id, int* current, int count, const char* const* labels,
               const char* const* icons = nullptr, const char* const* tooltips = nullptr);

// A square button with only an icon (or `fallback` text when there are no icons); `flat`: no
// frame until hovered (the window's close button).
bool IconButton(const char* icon, const char* fallback, const char* tooltip, bool flat = false);
// A button that asks once more ("Really?") before it returns true; disarms after a while.
bool ConfirmButton(const char* icon, const char* label, const char* tooltip);
// A full-width sidebar entry with an accent bar when selected.
bool NavItem(const char* icon, const char* label, bool selected);
// Dim text at the bottom of the sidebar, on the sidebar entries' icon and text columns.
void SidebarNote(const char* icon, const char* text);
// A small coloured dot with text, for states (saved, unsaved, ok, off).
void StatusDot(const ImVec4& colour, const char* text);

// A rounded panel; EndCard() closes it. Height 0: fit the content; width 0: the rest of the row.
bool BeginCard(const char* id, float height = 0.0f, float width = 0.0f);
void EndCard();

}  // namespace phys::ui
